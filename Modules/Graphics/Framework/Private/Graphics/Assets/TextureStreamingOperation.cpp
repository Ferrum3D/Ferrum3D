#include <Graphics/Assets/TextureStreamingOperation.h>

namespace FE::Graphics
{
    namespace
    {
        constexpr uint32_t kTextureStreamingCommandPageSize = 4096;
    }


    TextureStreamingOperation::TextureStreamingOperation(const AssetStreamingOperationType type, const uint32_t targetMip,
                                                         Core::AsyncCopyQueue* asyncCopyQueue)
        : AssetStreamingOperation(type, targetMip, asyncCopyQueue)
        , m_commandAllocator("TextureStreamingOperationCommands", kTextureStreamingCommandPageSize)
    {
    }


    Core::AsyncCopyCommandListBuilder TextureStreamingOperation::CreateCommandListBuilder()
    {
        return Core::AsyncCopyCommandListBuilder(&m_commandAllocator, kTextureStreamingCommandPageSize);
    }


    void TextureStreamingOperation::FinishCommandList(Core::AsyncCopyCommandListBuilder& builder, const uint64_t copyBytes)
    {
        m_commandList = builder.Build(&m_commandAllocator, m_uploadDone.Get());
        m_copyBytes += copyBytes;
        m_prepareSucceeded = true;
    }


    AssetStreamingOperationStatus TextureStreamingOperation::Tick()
    {
        uint64_t copyBudget = std::numeric_limits<uint64_t>::max();
        uint32_t tileBudget = std::numeric_limits<uint32_t>::max();
        return Tick(copyBudget, tileBudget);
    }


    AssetStreamingOperationStatus TextureStreamingOperation::PollPreparation() const
    {
        if (!m_prepareDone->IsSignaled())
            return AssetStreamingOperationStatus::kPending;

        return m_prepareSucceeded ? AssetStreamingOperationStatus::kSucceeded : AssetStreamingOperationStatus::kFailed;
    }


    AssetStreamingOperationStatus TextureStreamingOperation::TickUpload(uint64_t& copyBudget)
    {
        if (!m_uploadSubmitted)
        {
            // The copy budget spreads large uploads over several ticks before they are submitted at once.
            const uint64_t reserved = Math::Min(m_copyBytes, copyBudget);
            m_copyBytes -= reserved;
            copyBudget -= reserved;
            if (m_copyBytes != 0)
                return AssetStreamingOperationStatus::kPending;

            if (!m_commandList)
            {
                m_uploadFinished = true;
                return AssetStreamingOperationStatus::kSucceeded;
            }

            m_asyncCopyQueue->ExecuteCommandList(m_commandList);
            m_commandList = nullptr;
            m_uploadSubmitted = true;
        }

        if (!m_uploadDone->IsSignaled())
            return AssetStreamingOperationStatus::kPending;

        m_uploadFinished = true;
        return AssetStreamingOperationStatus::kSucceeded;
    }


    void TextureStreamingOperation::Cancel()
    {
        CancelAndWait();
        if (m_uploadSubmitted)
            m_uploadFinished = true;
    }


    Rc<Core::Texture> TextureStreamingOperation::TakeTexture()
    {
        return std::move(m_texture);
    }


    Core::TextureSubresource TextureStreamingOperation::GetUploadedSubresource() const
    {
        return m_uploadFinished ? m_uploadSubresource : Core::TextureSubresource::kInvalid;
    }
} // namespace FE::Graphics
