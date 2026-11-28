#pragma once
#include <Core/Env/Environment.h>
#include <Core/RTTI/Any.h>
#include <festd/string.h>
#include <festd/vector.h>

namespace FE::Commands
{
    enum class RecordFlags : uint16_t
    {
        kNone = 0,
        //! Does not change documents, e.g. a selection change; does not make documents dirty.
        kSoft = 1 << 0,
        //! Opens a transaction; its payload holds the source and the label.
        kTransaction = 1 << 1,
    };

    FE_ENUM_OPERATORS(RecordFlags);


    //! @brief Fixed prefix of every record; the payload follows, padded to kRecordAlignment.
    struct RecordHeader final
    {
        //! Op type that decodes the payload; also identifies records read back from a journal.
        Rtti::TypeID m_op;
        //! Bytes from this header to the next one, including padding.
        uint32_t m_size = 0;
        //! Size of the previous record, zero for the first one; undo walks backwards with it.
        uint32_t m_previousSize = 0;
        uint32_t m_transaction = 0;
        RecordFlags m_flags = RecordFlags::kNone;
        //! Bytes after the payload that align the next record.
        uint16_t m_padding = 0;
    };

    static_assert(sizeof(RecordHeader) == 32);

    inline constexpr uint32_t kRecordAlignment = 8;


    //! @brief Absolute byte offset in a record log; stays valid while the record is retained.
    using LogPosition = uint64_t;

    inline constexpr LogPosition kInvalidLogPosition = Constants::kMaxU64;


    //! @brief Builds a record payload; values are stored as size-prefixed binary documents of their reflected type.
    struct RecordWriter final
    {
        template<class T>
            requires std::is_trivially_copyable_v<T>
        void Write(const T& value)
        {
            WriteBytes(&value, sizeof(T));
        }

        void WriteBytes(const void* data, uint32_t byteSize);
        void WriteString(festd::string_view value);

        //! @brief Append the text of a name; names are interned per process, so records store their text.
        void WriteName(Env::Name name);

        //! @brief Append a value; a null type stores an absent value. Fails when the type cannot be serialized.
        bool WriteValue(const Rtti::Type* type, const void* value);

        bool WriteValue(const Rtti::Any& value)
        {
            return WriteValue(value.GetType(), value.GetValue());
        }

        void Clear()
        {
            m_bytes.clear();
        }

        [[nodiscard]] festd::span<const std::byte> GetBytes() const
        {
            return { m_bytes.data(), m_bytes.size() };
        }

    private:
        festd::pmr::vector<std::byte> m_bytes;
    };


    //! @brief Reads a payload written by RecordWriter; reading past the end invalidates the reader.
    struct RecordReader final
    {
        explicit RecordReader(const festd::span<const std::byte> payload)
            : m_payload(payload)
        {
        }

        template<class T>
            requires std::is_trivially_copyable_v<T>
        T Read()
        {
            T value{};
            ReadBytes(&value, sizeof(T));
            return value;
        }

        bool ReadBytes(void* data, uint32_t byteSize);

        //! @brief Read a string written by WriteString; the view points into the payload.
        bool ReadString(festd::string_view& value);
        bool ReadName(Env::Name& value);

        //! @brief Deserialize the next value; an absent value leaves the result empty.
        bool ReadValue(Rtti::Any& value);
        bool SkipValue();

        //! @brief Bytes from the start of the payload to the read position.
        [[nodiscard]] uint32_t GetOffset() const
        {
            return m_offset;
        }

        [[nodiscard]] bool IsValid() const
        {
            return m_isValid;
        }

        [[nodiscard]] festd::span<const std::byte> GetPayload() const
        {
            return m_payload;
        }

    private:
        const std::byte* Consume(uint32_t byteSize);

        festd::span<const std::byte> m_payload;
        uint32_t m_offset = 0;
        bool m_isValid = true;
    };


    //! @brief Append-only log of records addressed by absolute positions.
    //!
    //! Records are stored in chunks and never cross one, so a payload is contiguous and appending never moves existing
    //! records. Positions continue across chunks: the unused tail of a full chunk is not part of the position range.
    //! Records contain no pointers or objects that need destruction, so truncating and evicting release memory without
    //! visiting them.
    struct RecordLog final
    {
        //! A record larger than this gets a chunk of its own size.
        static constexpr uint32_t kChunkByteSize = 1024 * 1024;

        RecordLog() = default;
        ~RecordLog();

        RecordLog(const RecordLog&) = delete;
        RecordLog& operator=(const RecordLog&) = delete;

        [[nodiscard]] LogPosition GetBegin() const
        {
            return m_begin;
        }

        [[nodiscard]] LogPosition GetEnd() const
        {
            return m_end;
        }

        //! @brief Bytes of the retained records.
        [[nodiscard]] uint64_t GetByteSize() const
        {
            return m_end - m_begin;
        }

        LogPosition Append(Rtti::TypeID op, RecordFlags flags, uint32_t transaction, festd::span<const std::byte> payload);

        [[nodiscard]] RecordHeader GetHeader(LogPosition position) const;
        [[nodiscard]] festd::span<const std::byte> GetPayload(LogPosition position) const;

        //! @brief Position of the record before the given one, or kInvalidLogPosition.
        [[nodiscard]] LogPosition GetPrevious(LogPosition position) const;
        //! @brief Position of the record after the given one; equals GetEnd for the last record.
        [[nodiscard]] LogPosition GetNext(LogPosition position) const;

        //! @brief Drop the records at and after a record position.
        void Truncate(LogPosition position);
        //! @brief Drop the records before a record position.
        void EvictBefore(LogPosition position);
        void Clear();

    private:
        struct Chunk final
        {
            //! Position of the first byte of the chunk.
            LogPosition m_begin = 0;
            uint32_t m_size = 0;
            uint32_t m_capacity = 0;
            std::byte* m_data = nullptr;
        };

        [[nodiscard]] uint32_t FindChunk(LogPosition position) const;
        [[nodiscard]] const std::byte* GetRecord(LogPosition position) const;
        Chunk& AddChunk(uint32_t recordSize);
        void ReleaseChunk(Chunk& chunk);

        festd::vector<Chunk> m_chunks;
        //! A released chunk kept for the next append, so undo followed by new edits does not reallocate.
        Chunk m_spare;
        LogPosition m_begin = 0;
        LogPosition m_end = 0;
        uint32_t m_lastSize = 0;
    };
} // namespace FE::Commands
