#pragma once
#include <Core/Containers/ConcurrentQueue.h>
#include <Core/Jobs/WaitGroup.h>
#include <Core/Memory/SegmentedBuffer.h>
#include <Core/Time/BaseTime.h>
#include <Graphics/Core/Buffer.h>
#include <Graphics/Core/Texture.h>

namespace FE::Graphics::Core
{
    namespace InternalAsyncCopyCommands
    {
        enum class AsyncCopyCommandType : uint32_t
        {
            kInvalid,
            kInvokeFunctor,
            kCopyBuffer,
            kCopyBufferContinuation,
            kUploadBuffer,
            kUploadTexture,
            kUploadTextureRegion,
            kCopyTexture,
        };


        struct AsyncInvokeFunctorCommand final
        {
            AsyncCopyCommandType m_type;
            uint32_t m_functorSize;
            uint32_t m_functorAlignment;
            void (*m_functor)(void* context);
            void* m_context;
        };


        struct AsyncCopyBufferCommand final
        {
            AsyncCopyCommandType m_type;
            uint32_t m_sourceOffset;
            uint32_t m_destinationOffset;
            uint32_t m_size;
            const Buffer* m_source;
            const Buffer* m_destination;
        };


        struct AsyncCopyBufferContinuationCommand final
        {
            AsyncCopyCommandType m_type;
            uint32_t m_sourceOffset;
            uint32_t m_destinationOffset;
            uint32_t m_size;
        };


        struct AsyncUploadBufferCommand final
        {
            AsyncCopyCommandType m_type;
            uint32_t m_sourceOffset;
            uint32_t m_destinationOffset;
            uint32_t m_size;
            const Buffer* m_buffer;
            const void* m_data;
        };


        struct AsyncUploadTextureCommand final
        {
            AsyncCopyCommandType m_type;
            uint32_t m_sourceOffset;
            TextureSubresource m_subresource;
            const Texture* m_texture;
            const void* m_data;
        };


        //! Uploads a texel rectangle of one mip. The source holds the rows of the whole mip, m_sourceRowPitch bytes apart.
        struct AsyncUploadTextureRegionCommand final
        {
            AsyncCopyCommandType m_type;
            uint32_t m_sourceOffset;
            uint32_t m_sourceRowPitch;
            TextureSubresource m_subresource;
            Vector2UInt m_offset;
            Vector2UInt m_extent;
            const Texture* m_texture;
            const void* m_data;
        };


        struct AsyncCopyTextureCommand final
        {
            AsyncCopyCommandType m_type;
            TextureSubresource m_sourceSubresource;
            TextureSubresource m_destinationSubresource;
            const Texture* m_source;
            const Texture* m_destination;
        };
    } // namespace InternalAsyncCopyCommands


    struct AsyncCopyCommandList final : public ConcurrentOnceConsumedQueue::Node
    {
        Memory::SegmentedBuffer m_buffer;
        WaitGroup* m_signalWaitGroup;
        std::pmr::memory_resource* m_allocator;
    };


    struct AsyncCopyCommandListBuilder final
    {
        AsyncCopyCommandListBuilder(std::pmr::memory_resource* allocator, const uint32_t pageSize)
            : m_bufferBuilder(allocator, pageSize)
        {
        }

        template<class TFunctor>
        void Invoke(TFunctor&& functor)
        {
            using namespace InternalAsyncCopyCommands;

            AsyncInvokeFunctorCommand command;
            command.m_type = AsyncCopyCommandType::kInvokeFunctor;
            command.m_functorSize = sizeof(TFunctor);
            command.m_functorAlignment = alignof(TFunctor);
            command.m_functor = [](void* context) {
#if FE_DEVELOPMENT
                HighResolutionTimer timer;
                timer.Start();
#endif

                (*static_cast<TFunctor*>(context))();
                static_cast<TFunctor*>(context)->~TFunctor();

#if FE_DEVELOPMENT
                timer.Stop();

                if (const double ms = timer.GetElapsedMilliseconds(); ms > 1.0)
                {
                    const auto message =
                        Fmt::FixedFormat("AsyncCopyCommandListBuilder::Invoke functor took too long to execute ({} ms)", ms);
                    Trace::AssertionReport(SourceLocation::Current(), message.data(), message.size());
                }
#endif
            };

            void* commandPtr = m_bufferBuilder.WriteBytes(&command, sizeof(command));
            void* functorPtr = m_bufferBuilder.Allocate(sizeof(TFunctor), alignof(TFunctor));
            new (functorPtr) TFunctor(std::forward<TFunctor>(functor));

            static_cast<AsyncInvokeFunctorCommand*>(commandPtr)->m_context = functorPtr;
            m_prev.m_type = AsyncCopyCommandType::kInvokeFunctor;
        }

        void CopyBuffer(const Buffer* source, const Buffer* destination);
        void CopyBuffer(const Buffer* source, const Buffer* destination, uint32_t sourceOffset, uint32_t destinationOffset,
                        uint32_t size);

        void UploadBuffer(const Buffer* buffer, const void* data);
        void UploadBuffer(const Buffer* buffer, const void* data, uint32_t sourceOffset, uint32_t destinationOffset,
                          uint32_t size);

        void UploadTexture(const Texture* texture, const void* data, uint32_t sourceOffset, TextureSubresource subresource);

        //! @param sourceOffset The offset of the first block of the rectangle in the data.
        //! @param sourceRowPitch The byte distance between block rows in the data.
        void UploadTextureRegion(const Texture* texture, const void* data, uint32_t sourceOffset, uint32_t sourceRowPitch,
                                 TextureSubresource subresource, Vector2UInt offset, Vector2UInt extent);

        //! Copies mips between textures of the same format; the subresources must match in size. Other queues may sample
        //! the source during the copy, so it must be shared with the copy queue (ResourceCommitParams::m_sharedQueues),
        //! and they must not write it.
        void CopyTexture(const Texture* source, TextureSubresource sourceSubresource, const Texture* destination,
                         TextureSubresource destinationSubresource);

        AsyncCopyCommandList Build(WaitGroup* signalWaitGroup = nullptr);

        AsyncCopyCommandList* Build(std::pmr::memory_resource* allocator, WaitGroup* signalWaitGroup = nullptr)
        {
            AsyncCopyCommandList commandList = Build(signalWaitGroup);
            commandList.m_allocator = allocator;
            return Memory::New<AsyncCopyCommandList>(allocator, commandList);
        }

    private:
        struct CommandState final
        {
            struct CopyBuffer final
            {
                const Buffer* m_source;
                const Buffer* m_destination;
            };

            InternalAsyncCopyCommands::AsyncCopyCommandType m_type = InternalAsyncCopyCommands::AsyncCopyCommandType::kInvalid;
            union
            {
                CopyBuffer m_copyBuffer;
            };
        };

        CommandState m_prev = {};
        Memory::SegmentedBufferBuilder m_bufferBuilder;
    };


    struct AsyncCopyQueue : public Memory::RefCountedObjectBase
    {
        FE_RTTI("2C1855F0-034B-47B7-869A-F9512903212F");

        virtual FenceSyncPoint GetCurrentFence() const = 0;

        virtual void ExecuteCommandList(AsyncCopyCommandList* commandList) = 0;
        virtual void Drain() = 0;

    protected:
        Device* m_device = nullptr;
    };
} // namespace FE::Graphics::Core
