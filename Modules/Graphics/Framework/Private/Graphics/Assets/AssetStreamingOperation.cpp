#include <Core/Utils/Crc32.h>
#include <Graphics/Assets/AssetStreamingOperation.h>
#include <mutex>

namespace FE::Graphics
{
    namespace
    {
        bool ValidateChunks(const IO::ArtifactPayloadRecord& payload, const uint32_t firstChunk, const uint32_t chunkCount,
                            const festd::span<const std::byte> data)
        {
            size_t offset = 0;
            for (uint32_t chunkIndex = firstChunk; chunkIndex < firstChunk + chunkCount; ++chunkIndex)
            {
                const IO::ArtifactChunkRecord& chunk = payload.m_chunks[chunkIndex];
                if (offset + chunk.m_uncompressedSize > data.size())
                    return false;

                if (Crc32::Compute(data.data() + offset, chunk.m_uncompressedSize) != chunk.m_checksum.m_current)
                    return false;

                offset += chunk.m_uncompressedSize;
            }

            return offset == data.size();
        }


        uint32_t GetChunkOffset(const IO::ArtifactPayloadRecord& payload, const uint32_t chunkIndex)
        {
            uint64_t offset = 0;
            for (uint32_t index = 0; index < chunkIndex; ++index)
                offset += payload.m_chunks[index].m_uncompressedSize;

            FE_Assert(offset <= Constants::kMaxU32);
            return static_cast<uint32_t>(offset);
        }
    } // namespace


    AssetStreamingOperation::AssetStreamingOperation(const AssetStreamingOperationType type, const uint32_t targetIndex,
                                                     Core::AsyncCopyQueue* asyncCopyQueue)
        : m_type(type)
        , m_targetIndex(targetIndex)
        , m_asyncCopyQueue(asyncCopyQueue)
        , m_readsDone(WaitGroup::Create(0))
        , m_prepareDone(WaitGroup::Create())
        , m_uploadDone(WaitGroup::Create())
    {
        FE_Assert(asyncCopyQueue);
    }


    bool AssetStreamingOperation::StartReadingPayloads(const IO::ArtifactRecord& artifact, const uint32_t firstPayload,
                                                       const uint32_t payloadCount)
    {
        if (firstPayload > artifact.m_payloads.size() || payloadCount > artifact.m_payloads.size() - firstPayload)
            return false;

        festd::inline_vector<PayloadChunkRange, 16> ranges;
        for (uint32_t payloadIndex = firstPayload; payloadIndex < firstPayload + payloadCount; ++payloadIndex)
            ranges.push_back({ payloadIndex, 0, artifact.m_payloads[payloadIndex].m_chunks.size() });

        return StartReadingChunks(artifact, ranges);
    }


    bool AssetStreamingOperation::StartReadingChunks(const IO::ArtifactRecord& artifact,
                                                     const festd::span<const PayloadChunkRange> ranges)
    {
        if (ranges.empty())
            return !IsCancellationRequested();

        for (const PayloadChunkRange& range : ranges)
        {
            if (range.m_payloadIndex >= artifact.m_payloads.size())
                return false;

            const uint32_t chunkCount = artifact.m_payloads[range.m_payloadIndex].m_chunks.size();
            if (range.m_firstChunk > chunkCount || range.m_chunkCount > chunkCount - range.m_firstChunk)
                return false;
        }

        std::lock_guard lock{ m_readMutex };
        if (IsCancellationRequested())
            return false;

        m_readsDone = WaitGroup::Create(ranges.size());
        m_reads.resize(ranges.size());
        for (uint32_t rangeIndex = 0; rangeIndex < ranges.size(); ++rangeIndex)
        {
            const PayloadChunkRange& range = ranges[rangeIndex];
            const IO::ArtifactPayloadRecord& payload = artifact.m_payloads[range.m_payloadIndex];
            PayloadRead& read = m_reads[rangeIndex];
            read.m_payloadIndex = range.m_payloadIndex;
            read.m_payloadOffset = GetChunkOffset(payload, range.m_firstChunk);
            read.m_firstChunk = range.m_firstChunk;
            read.m_chunkCount = range.m_chunkCount;
            read.m_data.reserve(GetChunkOffset(payload, range.m_firstChunk + range.m_chunkCount) - read.m_payloadOffset);

            IO::Async::Batch batch(payload.m_resolvedDataSource, m_readsDone.Get());
            for (uint32_t chunkIndex = range.m_firstChunk; chunkIndex < range.m_firstChunk + range.m_chunkCount; ++chunkIndex)
            {
                const IO::ArtifactChunkRecord& chunk = payload.m_chunks[chunkIndex];
                batch.ReadAppend(read.m_data,
                                 chunk.m_compressionMethod,
                                 chunk.m_compressedSize,
                                 chunk.m_uncompressedSize,
                                 chunk.m_offsetInPayload);
            }

            read.m_controller = IO::Async::Read(std::move(batch));
        }

        return true;
    }


    bool AssetStreamingOperation::FinishReading(const IO::ArtifactRecord& artifact) const
    {
        FE_AssertDebug(m_readsDone->IsSignaled());
        if (IsCancellationRequested())
            return false;

        for (const PayloadRead& read : m_reads)
        {
            if (read.m_controller->GetStatus() != IO::Async::Status::kSucceeded)
                return false;

            const IO::ArtifactPayloadRecord& payload = artifact.m_payloads[read.m_payloadIndex];
            if (!ValidateChunks(payload, read.m_firstChunk, read.m_chunkCount, read.m_data))
                return false;
        }

        return true;
    }


    AssetStreamingOperation::PayloadBytes AssetStreamingOperation::FindPayloadBytes(const uint32_t payloadIndex,
                                                                                    const uint32_t offset,
                                                                                    const uint32_t size) const
    {
        for (const PayloadRead& read : m_reads)
        {
            if (read.m_payloadIndex != payloadIndex || offset < read.m_payloadOffset)
                continue;

            const uint32_t localOffset = offset - read.m_payloadOffset;
            if (localOffset <= read.m_data.size() && size <= read.m_data.size() - localOffset)
                return { read.m_data.data(), localOffset };
        }

        return {};
    }


    void AssetStreamingOperation::CancelAndWait()
    {
        m_cancelRequested.store(true, std::memory_order_release);
        {
            std::lock_guard lock{ m_readMutex };
            for (PayloadRead& read : m_reads)
            {
                if (read.m_controller && !IO::Async::IsFinalStatus(read.m_controller->GetStatus()))
                    read.m_controller->Cancel();
            }
        }

        if (!m_prepareDone->IsSignaled())
            m_prepareDone->Wait();

        // Prepared commands are still owned here until Tick submits them to the copy queue.
        if (m_commandList)
        {
            m_commandList->m_buffer.Free();
            Memory::Delete(m_commandList->m_allocator, m_commandList);
            m_commandList = nullptr;
        }

        if (m_uploadSubmitted && !m_uploadDone->IsSignaled())
            m_asyncCopyQueue->Drain();
    }


    bool AssetStreamingOperation::IsCancellationRequested() const
    {
        return m_cancelRequested.load(std::memory_order_acquire);
    }
} // namespace FE::Graphics
