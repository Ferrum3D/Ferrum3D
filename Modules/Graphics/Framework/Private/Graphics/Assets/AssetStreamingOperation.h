#pragma once
#include <Core/IO/Artifact.h>
#include <Core/IO/Async.h>
#include <Core/Jobs/Jobs.h>
#include <Core/Threading/Mutex.h>
#include <Graphics/Core/AsyncCopyQueue.h>
#include <atomic>
#include <festd/span.h>
#include <festd/vector.h>

namespace FE::Graphics
{
    enum class AssetStreamingOperationType : uint8_t
    {
        kCreateResource,
        kStreamIn,
        kStreamOut,
    };


    enum class AssetStreamingOperationStatus : uint8_t
    {
        kPending,
        kSucceeded,
        kFailed,
    };


    struct AssetStreamingOperation
    {
        virtual ~AssetStreamingOperation() = default;

        [[nodiscard]] AssetStreamingOperationType GetType() const
        {
            return m_type;
        }

        [[nodiscard]] uint32_t GetTargetIndex() const
        {
            return m_targetIndex;
        }

        virtual AssetStreamingOperationStatus Tick() = 0;
        virtual void Cancel() = 0;
        virtual void Destroy() = 0;

    protected:
        //! Consecutive compression chunks of a payload, read into one contiguous buffer.
        struct PayloadChunkRange final
        {
            uint32_t m_payloadIndex = 0;
            uint32_t m_firstChunk = 0;
            uint32_t m_chunkCount = 0;
        };

        struct PayloadRead final
        {
            uint32_t m_payloadIndex = 0;
            //! Uncompressed payload offset of the first byte in m_data.
            uint32_t m_payloadOffset = 0;
            uint32_t m_firstChunk = 0;
            uint32_t m_chunkCount = 0;
            festd::pmr::vector<std::byte> m_data;
            Rc<IO::Async::IController> m_controller;
        };

        AssetStreamingOperation(AssetStreamingOperationType type, uint32_t targetIndex, Core::AsyncCopyQueue* asyncCopyQueue);

        //! Runs the functors in background jobs: startReads, which returns false if the preparation failed, then finish once the
        //! reads are complete. Then signals m_prepareDone.
        //!
        //! No job waits for the reads, because decompression needs jobs too and could not start if waiting ones occupied every
        //! fiber.
        template<class TStartReads, class TFinish>
        void StartPreparation(TStartReads startReads, TFinish finish)
        {
            Jobs::DispatchBackground([this, startReads = std::move(startReads), finish = std::move(finish)]() mutable {
                const Rc<WaitGroup> prepareDone = m_prepareDone;
                if (startReads())
                    Jobs::DispatchBackground({ m_readsDone }, std::move(finish), prepareDone.Get());
                else
                    prepareDone->Signal();
            });
        }

        bool StartReadingPayloads(const IO::ArtifactRecord& artifact, uint32_t firstPayload, uint32_t payloadCount);

        //! Starts to read the chunks of each range in parallel; m_reads receives one entry per range in order.
        bool StartReadingChunks(const IO::ArtifactRecord& artifact, festd::span<const PayloadChunkRange> ranges);

        //! Validates the complete reads. Returns false if any of them failed or the operation was canceled.
        [[nodiscard]] bool FinishReading(const IO::ArtifactRecord& artifact) const;

        //! The buffer of a read and the offset in it, since copy commands reference the start of an allocation.
        struct PayloadBytes final
        {
            const std::byte* m_data = nullptr;
            uint32_t m_offset = 0;
        };

        //! Finds the read bytes at an uncompressed payload offset; m_data is null when no read contains the byte range.
        [[nodiscard]] PayloadBytes FindPayloadBytes(uint32_t payloadIndex, uint32_t offset, uint32_t size) const;
        void CancelAndWait();
        [[nodiscard]] bool IsCancellationRequested() const;

        AssetStreamingOperationType m_type;
        uint32_t m_targetIndex = 0;
        Core::AsyncCopyQueue* m_asyncCopyQueue = nullptr;
        festd::vector<PayloadRead> m_reads;
        Rc<WaitGroup> m_readsDone;
        Rc<WaitGroup> m_prepareDone;
        Rc<WaitGroup> m_uploadDone;
        Core::AsyncCopyCommandList* m_commandList = nullptr;
        std::atomic_bool m_cancelRequested = false;
        Threading::Mutex m_readMutex;
        bool m_prepareSucceeded = false;
        bool m_uploadSubmitted = false;
    };
} // namespace FE::Graphics
