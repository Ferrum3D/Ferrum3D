#include <Core/IO/MemoryStream.h>
#include <Core/Serialization/BinarySerialization.h>
#include <DevTools/RecordLog.h>
#include <algorithm>

namespace FE::Commands
{
    void RecordWriter::WriteBytes(const void* data, const uint32_t byteSize)
    {
        const auto* bytes = static_cast<const std::byte*>(data);
        m_bytes.insert(m_bytes.end(), bytes, bytes + byteSize);
    }


    void RecordWriter::WriteString(const festd::string_view value)
    {
        Write(value.size());
        WriteBytes(value.data(), value.size());
    }


    void RecordWriter::WriteName(const Env::Name name)
    {
        WriteString(festd::ascii_view(name));
    }


    bool RecordWriter::WriteValue(const Rtti::Type* type, const void* value)
    {
        if (type == nullptr || value == nullptr)
        {
            Write(Rtti::TypeID::kNull);
            Write(uint32_t{ 0 });
            return true;
        }

        if (!type->m_serialize)
            return false;

        Write(type->m_id);
        const uint32_t sizeOffset = m_bytes.size();
        Write(uint32_t{ 0 });

        IO::WriteOnlyVectorStream stream(m_bytes);
        Serialization::TaggedBinaryFormat format;
        Serialization::SerializationContext context(&stream, format);
        if (context.Store(*type, value) != Serialization::ResultCode::kSuccess)
        {
            m_bytes.resize(sizeOffset - sizeof(Rtti::TypeID));
            return false;
        }

        const uint32_t byteSize = m_bytes.size() - sizeOffset - sizeof(uint32_t);
        memcpy(m_bytes.data() + sizeOffset, &byteSize, sizeof(byteSize));
        return true;
    }


    const std::byte* RecordReader::Consume(const uint32_t byteSize)
    {
        if (!m_isValid || byteSize > m_payload.size() - m_offset)
        {
            m_isValid = false;
            return nullptr;
        }

        const std::byte* result = m_payload.data() + m_offset;
        m_offset += byteSize;
        return result;
    }


    bool RecordReader::ReadBytes(void* data, const uint32_t byteSize)
    {
        const std::byte* source = Consume(byteSize);
        if (source == nullptr)
            return false;

        memcpy(data, source, byteSize);
        return true;
    }


    bool RecordReader::ReadString(festd::string_view& value)
    {
        const uint32_t byteSize = Read<uint32_t>();
        const std::byte* source = Consume(byteSize);
        if (source == nullptr)
            return false;

        value = festd::string_view(reinterpret_cast<const char*>(source), byteSize);
        return true;
    }


    bool RecordReader::ReadName(Env::Name& value)
    {
        festd::string_view text;
        if (!ReadString(text))
            return false;

        value = text.empty() ? Env::Name::kEmpty : Env::Name(std::string_view(text.data(), text.size()));
        return true;
    }


    bool RecordReader::ReadValue(Rtti::Any& value)
    {
        value.Reset();

        const Rtti::TypeID typeID = Read<Rtti::TypeID>();
        const uint32_t byteSize = Read<uint32_t>();
        const std::byte* bytes = Consume(byteSize);
        if (bytes == nullptr)
            return false;

        if (typeID == Rtti::TypeID::kNull)
            return true;

        const Rtti::Type* type = Rtti::TypeRegistry::FindType(typeID);
        if (type == nullptr || !type->m_deserialize || !value.Emplace(*type))
            return m_isValid = false;

        IO::ReadOnlyMemoryStream stream(bytes, byteSize);
        Serialization::TaggedBinaryFormat format;
        Serialization::DeserializationContext context(&stream, format);
        if (context.Load(*type, value.GetValue()) != Serialization::ResultCode::kSuccess)
        {
            value.Reset();
            return m_isValid = false;
        }

        return true;
    }


    bool RecordReader::SkipValue()
    {
        Read<Rtti::TypeID>();
        const uint32_t byteSize = Read<uint32_t>();
        return Consume(byteSize) != nullptr;
    }


    RecordLog::~RecordLog()
    {
        Clear();
        if (m_spare.m_data)
            Memory::DefaultFree(m_spare.m_data);
    }


    LogPosition RecordLog::Append(const Rtti::TypeID op, const RecordFlags flags, const uint32_t transaction,
                                  const festd::span<const std::byte> payload)
    {
        const uint32_t payloadSize = static_cast<uint32_t>(payload.size());
        const uint32_t size = AlignUp(static_cast<uint32_t>(sizeof(RecordHeader)) + payloadSize, kRecordAlignment);

        RecordHeader header;
        header.m_op = op;
        header.m_size = size;
        header.m_previousSize = m_lastSize;
        header.m_transaction = transaction;
        header.m_flags = flags;
        header.m_padding = static_cast<uint16_t>(size - sizeof(RecordHeader) - payloadSize);

        Chunk* chunk = m_chunks.empty() ? nullptr : &m_chunks.back();
        if (chunk == nullptr || chunk->m_capacity - chunk->m_size < size)
            chunk = &AddChunk(size);

        std::byte* record = chunk->m_data + chunk->m_size;
        memcpy(record, &header, sizeof(header));
        if (payloadSize > 0)
            memcpy(record + sizeof(header), payload.data(), payloadSize);

        memset(record + sizeof(header) + payloadSize, 0, header.m_padding);

        const LogPosition position = m_end;
        chunk->m_size += size;
        m_end += size;
        m_lastSize = size;
        return position;
    }


    RecordHeader RecordLog::GetHeader(const LogPosition position) const
    {
        RecordHeader header;
        memcpy(&header, GetRecord(position), sizeof(header));
        return header;
    }


    festd::span<const std::byte> RecordLog::GetPayload(const LogPosition position) const
    {
        const RecordHeader header = GetHeader(position);
        const uint32_t payloadSize = header.m_size - static_cast<uint32_t>(sizeof(RecordHeader)) - header.m_padding;
        return { GetRecord(position) + sizeof(RecordHeader), payloadSize };
    }


    LogPosition RecordLog::GetPrevious(const LogPosition position) const
    {
        const uint32_t previousSize = position == m_end ? m_lastSize : GetHeader(position).m_previousSize;
        if (previousSize == 0 || position - m_begin < previousSize)
            return kInvalidLogPosition;

        return position - previousSize;
    }


    LogPosition RecordLog::GetNext(const LogPosition position) const
    {
        return position + GetHeader(position).m_size;
    }


    void RecordLog::Truncate(const LogPosition position)
    {
        if (position >= m_end)
            return;

        FE_AssertDebug(position >= m_begin);
        m_lastSize = GetHeader(position).m_previousSize;

        const uint32_t index = FindChunk(position);
        Chunk& chunk = m_chunks[index];
        chunk.m_size = static_cast<uint32_t>(position - chunk.m_begin);

        // An emptied chunk is released too, unless it is the only one.
        const uint32_t firstReleased = chunk.m_size == 0 && index > 0 ? index : index + 1;
        for (uint32_t released = firstReleased; released < m_chunks.size(); ++released)
            ReleaseChunk(m_chunks[released]);

        m_chunks.erase(m_chunks.begin() + firstReleased, m_chunks.end());
        m_end = position;
    }


    void RecordLog::EvictBefore(const LogPosition position)
    {
        if (position <= m_begin)
            return;

        FE_AssertDebug(position <= m_end);
        m_begin = position;

        // Chunks that end at or before the new beginning hold only evicted records.
        uint32_t evicted = 0;
        while (evicted < m_chunks.size() && m_chunks[evicted].m_begin + m_chunks[evicted].m_size <= position)
            ReleaseChunk(m_chunks[evicted++]);

        m_chunks.erase(m_chunks.begin(), m_chunks.begin() + evicted);
    }


    void RecordLog::Clear()
    {
        for (Chunk& chunk : m_chunks)
            ReleaseChunk(chunk);

        m_chunks.clear();
        m_begin = m_end;
        m_lastSize = 0;
    }


    uint32_t RecordLog::FindChunk(const LogPosition position) const
    {
        FE_AssertDebug(position >= m_begin && position < m_end && !m_chunks.empty());

        // The last chunk that begins at or before the position contains it.
        const auto next =
            std::upper_bound(m_chunks.begin(), m_chunks.end(), position, [](const LogPosition value, const Chunk& chunk) {
                return value < chunk.m_begin;
            });

        return static_cast<uint32_t>(next - m_chunks.begin()) - 1;
    }


    const std::byte* RecordLog::GetRecord(const LogPosition position) const
    {
        const Chunk& chunk = m_chunks[FindChunk(position)];
        return chunk.m_data + (position - chunk.m_begin);
    }


    RecordLog::Chunk& RecordLog::AddChunk(const uint32_t recordSize)
    {
        Chunk chunk;
        if (m_spare.m_data && m_spare.m_capacity >= recordSize)
            chunk = std::exchange(m_spare, {});

        if (chunk.m_data == nullptr)
        {
            chunk.m_capacity = Math::Max(kChunkByteSize, recordSize);
            chunk.m_data = static_cast<std::byte*>(Memory::DefaultAllocate(chunk.m_capacity, alignof(RecordHeader)));
        }

        chunk.m_begin = m_end;
        chunk.m_size = 0;
        return m_chunks.emplace_back(chunk);
    }


    void RecordLog::ReleaseChunk(Chunk& chunk)
    {
        // Keep one standard-sized chunk for reuse; oversized chunks of large records are freed.
        if (m_spare.m_data == nullptr && chunk.m_capacity == kChunkByteSize)
            m_spare = chunk;
        else
            Memory::DefaultFree(chunk.m_data);

        chunk = {};
    }
} // namespace FE::Commands
