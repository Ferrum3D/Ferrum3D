#pragma once
#include <Core/Base/StackTrace.h>
#include <Core/Compression/Compression.h>
#include <Core/IO/BaseIO.h>
#include <Core/IO/Path.h>
#include <Core/Jobs/WaitGroup.h>
#include <Core/Memory/SegmentedBuffer.h>
#include <Core/Time/BaseTime.h>

namespace FE::IO::Async
{
    //! @brief A set of reads from a single file that complete together.
    //!
    //! Set the source, add the reads and pass the batch to IO::Async::Read. The destination memory must stay alive until the
    //! batch completes. An invalid read makes the whole batch fail with ResultCode::kInvalidArgument.
    struct Batch final
    {
        explicit Batch(WaitGroup* completionWaitGroup = nullptr)
        {
            m_callStack = Trace::CallStack::Capture();

            if (completionWaitGroup)
                SetCompletionWaitGroup(completionWaitGroup);
        }

        explicit Batch(const ResolvedDataSource& resolvedDataSource, WaitGroup* completionWaitGroup = nullptr)
            : Batch(completionWaitGroup)
        {
            SetSource(resolvedDataSource);
        }

        //! @brief Set the file to read, optionally a range of it. Must be called once before adding reads.
        void SetSource(const ResolvedDataSource& resolvedDataSource);

        //! @brief Set the file to read. Must be called once before adding reads.
        //!
        //! @param filePath The path of the file.
        //! @param fileSize The size of the file or zero if it is unknown.
        void SetSource(festd::string_view filePath, size_t fileSize = 0);

        //! @brief Read a range of the source.
        //!
        //! @param destination     The memory to write the data to.
        //! @param destinationSize The number of bytes to read.
        //! @param sourceOffset    The offset from the beginning of the source.
        void Read(void* destination, size_t destinationSize, size_t sourceOffset = 0);

        //! @brief Read and decompress a range of the source.
        //!
        //! @param destination       The memory to write the decompressed data to.
        //! @param destinationSize   The size of the decompressed data.
        //! @param compressedSize    The number of bytes to read from the source.
        //! @param compressionMethod The algorithm the data was compressed with.
        //! @param sourceOffset      The offset from the beginning of the source.
        void Read(void* destination, size_t destinationSize, size_t compressedSize, Compression::Method compressionMethod,
                  size_t sourceOffset = 0);

        //! @brief Read a range of the source that fills the span.
        void Read(festd::span<std::byte> destination, size_t sourceOffset = 0);

        //! @brief Read and decompress a range of the source. The span must have the size of the decompressed data.
        void Read(festd::span<std::byte> destination, size_t compressedSize, Compression::Method compressionMethod,
                  size_t sourceOffset = 0);

        //! @brief Read a range of the source and append it to the destination.
        //!
        //! The destination must remain alive and must not be modified until the batch completes.
        //!
        //! @param destination  The vector to append the data to.
        //! @param bytesToRead  The number of bytes to read. A zero-byte read appends nothing.
        //! @param sourceOffset The offset relative to ResolvedDataSource::m_byteOffset. The range is bounded by
        //!                     ResolvedDataSource::m_byteSize when it is known.
        void ReadAppend(festd::pmr::vector<std::byte>& destination, size_t bytesToRead, size_t sourceOffset = 0);

        //! @brief Append all bytes from sourceOffset to the end of the resolved source range to the destination.
        //!
        //! If the source range size is unknown, the physical file size and ResolvedDataSource::m_byteOffset determine its end.
        //! The destination must remain alive and must not be modified until the batch completes.
        void ReadAppendToEnd(festd::pmr::vector<std::byte>& destination, size_t sourceOffset = 0);

        //! @brief Read a compressed range of the source and append the decompressed data to the destination.
        void ReadAppend(festd::pmr::vector<std::byte>& destination, Compression::Method compressionMethod, size_t compressedSize,
                        size_t uncompressedSize, size_t sourceOffset = 0);

        //! @brief Set the wait group to signal when the batch completes, fails or is canceled.
        void SetCompletionWaitGroup(WaitGroup* waitGroup);

        //! @brief Set the function to call when the batch completes, fails or is canceled.
        //!
        //! The functor can take a pointer to IController to check the result. It runs on the I/O thread before the wait group is
        //! signaled and must be short: dispatch a job to do more work. Can be set only once.
        template<class TFunctor>
            requires(sizeof(TFunctor) <= 48)
        void InvokeOnCompletion(TFunctor&& functor)
        {
            FE_Assert(!m_completionCallback);

            if constexpr (std::is_invocable_v<TFunctor, IController*>)
            {
                m_completionCallback = std::forward<TFunctor>(functor);
            }
            else
            {
                m_completionCallback = [functor = std::forward<TFunctor>(functor)](IController*) {
                    functor();
                };
            }
        }

    private:
        friend struct SchedulerImpl;

        struct Command final
        {
            union
            {
                std::byte* m_byteBuffer;
                festd::pmr::vector<std::byte>* m_vector;
            } m_destination = {};

            size_t m_sourceOffset = 0;
            size_t m_compressedSize = 0;
            size_t m_uncompressedSize = 0;
            Compression::Method m_compressionMethod = Compression::Method::kNone;
            bool m_vectorDestination = false;
            bool m_readToEnd = false;
            size_t m_destinationOffset = 0;
        };

        [[nodiscard]] bool ValidateRead(size_t offset, size_t byteSize);

        Trace::CallStack m_callStack;
        ResolvedDataSource m_resolvedDataSource;
        festd::inline_vector<Command, 1> m_commands;
        festd::fixed_function<48, void(IController* controller)> m_completionCallback;
        Rc<WaitGroup> m_completionWaitGroup;
        ResultCode m_validationResult = ResultCode::kSuccess;
    };


    //! @brief Controls a scheduled batch.
    struct IController : public Memory::RefCountedObjectBase
    {
        FE_RTTI("2427B1D9-F1A5-4A1B-A804-EB9ACA502C28");

        ~IController() override = default;

        //! @brief Request cancellation. The batch may still complete if it is already being processed.
        virtual void Cancel() = 0;

        //! @brief Get the current state of the batch.
        virtual Status GetStatus() const = 0;

        //! @brief Get the first error or ResultCode::kSuccess if there were no errors.
        virtual ResultCode GetLastOperationResult() const = 0;
    };


    //! @brief Schedule a batch of reads.
    //!
    //! @param batch    The batch to execute.
    //! @param priority The priority of the batch.
    //!
    //! @return The object that can be used to check the result or to cancel the reads.
    Rc<IController> Read(Batch&& batch, Priority priority = Priority::kNormal);
    Rc<IController> Read(const Batch& batch, Priority priority = Priority::kNormal);
} // namespace FE::IO::Async
