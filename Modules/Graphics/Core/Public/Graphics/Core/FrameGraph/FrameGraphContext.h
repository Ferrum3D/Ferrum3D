#pragma once
#include <Core/Math/Aabb.h>
#include <Core/Math/Colors.h>
#include <Graphics/Core/Buffer.h>
#include <Graphics/Core/Device.h>
#include <Graphics/Core/Texture.h>

namespace FE::Graphics::Core
{
    struct ColorClearValue final
    {
        uint32_t m_words[4]{};

        static ColorClearValue Float(const Color4F color)
        {
            ColorClearValue value;
            memcpy(value.m_words, color.Data(), sizeof(value.m_words));
            return value;
        }

        static ColorClearValue Uint(const uint32_t x, const uint32_t y = 0, const uint32_t z = 0, const uint32_t w = 0)
        {
            return { { x, y, z, w } };
        }

        static ColorClearValue Sint(const int32_t x, const int32_t y = 0, const int32_t z = 0, const int32_t w = 0)
        {
            return { { static_cast<uint32_t>(x), static_cast<uint32_t>(y), static_cast<uint32_t>(z), static_cast<uint32_t>(w) } };
        }
    };


    struct RenderTargetLoadOperations final
    {
        static constexpr uint32_t kMaxRenderTargets = 8;

        uint32_t m_colorClearMask : kMaxRenderTargets = 0;
        uint32_t m_colorDiscardMask : kMaxRenderTargets = 0;
        uint32_t m_depthStencilCleared : 1 = 0;
        uint32_t m_depthStencilDiscarded : 1 = 0;
        uint32_t m_unused : 6 = 0;
        uint32_t m_stencilClearValue : kMaxRenderTargets = 0;
        float m_depthClearValue = 0.0f;
        ColorClearValue m_colorClearValues[kMaxRenderTargets]{};

        RenderTargetLoadOperations& ClearColor(const uint32_t renderTargetIndex, const Color4F color)
        {
            return ClearColor(renderTargetIndex, ColorClearValue::Float(color));
        }

        RenderTargetLoadOperations& ClearColor(const uint32_t renderTargetIndex, const ColorClearValue color)
        {
            FE_AssertDebug(renderTargetIndex < kMaxRenderTargets, "Render target index out of range");
            FE_AssertDebug((m_colorClearMask & (1 << renderTargetIndex)) == 0, "Render target already cleared");
            FE_AssertDebug((m_colorDiscardMask & (1 << renderTargetIndex)) == 0, "Render target already discarded");

            m_colorClearValues[renderTargetIndex] = color;
            m_colorClearMask |= (1 << renderTargetIndex);
            return *this;
        }

        RenderTargetLoadOperations& ClearDepthStencil(const float depth, const uint8_t stencil)
        {
            FE_AssertDebug(m_depthStencilCleared == 0, "Depth stencil already cleared");
            FE_AssertDebug(m_depthStencilDiscarded == 0, "Depth stencil already discarded");

            m_depthClearValue = depth;
            m_stencilClearValue = stencil;
            m_depthStencilCleared = 1;
            return *this;
        }

        RenderTargetLoadOperations& DiscardColor(const uint32_t renderTargetIndex)
        {
            FE_AssertDebug(renderTargetIndex < kMaxRenderTargets, "Render target index out of range");
            FE_AssertDebug((m_colorClearMask & (1 << renderTargetIndex)) == 0, "Render target already cleared");
            FE_AssertDebug((m_colorDiscardMask & (1 << renderTargetIndex)) == 0, "Render target already discarded");

            m_colorDiscardMask |= (1 << renderTargetIndex);
            return *this;
        }

        RenderTargetLoadOperations& DiscardDepthStencil()
        {
            FE_AssertDebug(m_depthStencilCleared == 0, "Depth stencil already cleared");
            FE_AssertDebug(m_depthStencilDiscarded == 0, "Depth stencil already discarded");

            m_depthStencilDiscarded = 1;
            return *this;
        }

        RenderTargetLoadOperations& ClearAll(const Color4F color, const float depth, const uint8_t stencil)
        {
            FE_AssertDebug(m_colorClearMask == 0, "Color already cleared");
            FE_AssertDebug(m_colorDiscardMask == 0, "Color already discarded");
            FE_AssertDebug(m_depthStencilCleared == 0, "Depth stencil already cleared");
            FE_AssertDebug(m_depthStencilDiscarded == 0, "Depth stencil already discarded");

            eastl::fill_n(m_colorClearValues, festd::size(m_colorClearValues), ColorClearValue::Float(color));

            m_depthClearValue = depth;
            m_stencilClearValue = stencil;

            m_colorClearMask = (1 << kMaxRenderTargets) - 1;
            m_depthStencilCleared = 1;
            return *this;
        }

        RenderTargetLoadOperations& DiscardAll()
        {
            FE_AssertDebug(m_colorClearMask == 0, "Color already cleared");
            FE_AssertDebug(m_colorDiscardMask == 0, "Color already discarded");
            FE_AssertDebug(m_depthStencilCleared == 0, "Depth stencil already cleared");
            FE_AssertDebug(m_depthStencilDiscarded == 0, "Depth stencil already discarded");

            m_colorDiscardMask = (1 << kMaxRenderTargets) - 1;
            m_depthStencilDiscarded = 1;
            return *this;
        }

        const static RenderTargetLoadOperations kDefault;
    };

    inline const RenderTargetLoadOperations RenderTargetLoadOperations::kDefault = {};


    struct RenderTargetStoreOperations final
    {
        static constexpr uint32_t kMaxRenderTargets = 8;

        uint32_t m_colorDiscardMask : kMaxRenderTargets = 0;
        uint32_t m_depthStencilDiscarded : 1 = 0;
        uint32_t m_unused : 23 = 0;

        RenderTargetStoreOperations& DiscardColor(const uint32_t renderTargetIndex)
        {
            FE_AssertDebug(renderTargetIndex < kMaxRenderTargets, "Render target index out of range");
            FE_AssertDebug((m_colorDiscardMask & (1 << renderTargetIndex)) == 0, "Render target already discarded");

            m_colorDiscardMask |= (1 << renderTargetIndex);
            return *this;
        }

        RenderTargetStoreOperations& DiscardDepthStencil()
        {
            FE_AssertDebug(m_depthStencilDiscarded == 0, "Depth stencil already discarded");

            m_depthStencilDiscarded = 1;
            return *this;
        }

        RenderTargetStoreOperations& DiscardAll()
        {
            FE_AssertDebug(m_colorDiscardMask == 0, "Color already discarded");
            FE_AssertDebug(m_depthStencilDiscarded == 0, "Depth stencil already discarded");

            m_colorDiscardMask = (1 << kMaxRenderTargets) - 1;
            m_depthStencilDiscarded = 1;
            return *this;
        }

        const static RenderTargetStoreOperations kDefault;
    };

    inline const RenderTargetStoreOperations RenderTargetStoreOperations::kDefault = {};


    struct ComputeWorkGroupCount final
    {
        ComputeWorkGroupCount() = default;

        ComputeWorkGroupCount(const uint32_t x)
            : m_workGroupCount(x, 1, 1)
        {
        }

        ComputeWorkGroupCount(const Vector2UInt xy)
            : m_workGroupCount(xy.x, xy.y, 1)
        {
        }

        ComputeWorkGroupCount(const Vector3UInt xyz)
            : m_workGroupCount(xyz)
        {
        }

        Vector3UInt m_workGroupCount;
    };


    struct FrameGraphContext : public Memory::RefCountedObjectBase
    {
        FE_RTTI("261C8B48-9A5F-481A-B31C-AA7D48BC0E33");

        virtual void EnqueueFenceToWait(const FenceSyncPoint& fence) = 0;

        virtual void EnqueueFenceToSignal(const FenceSyncPoint& fence) = 0;

        virtual void PushConstants(const void* data, uint32_t size) = 0;

        template<class T>
        void PushConstants(const T& data)
        {
            PushConstants(&data, sizeof(T));
        }

        virtual void SetRenderTargetLoadOperations(const RenderTargetLoadOperations& operations) = 0;
        virtual void SetRenderTargetStoreOperations(const RenderTargetStoreOperations& operations) = 0;

        void ClearColorTarget(const uint32_t renderTargetIndex, const Color4F color)
        {
            ClearColorTarget(renderTargetIndex, ColorClearValue::Float(color));
        }

        virtual void ClearColorTarget(uint32_t renderTargetIndex, ColorClearValue color) = 0;
        virtual void ClearDepthStencilTarget(float depth, uint8_t stencil) = 0;
        virtual void ClearRenderTargets() = 0;
        virtual void BeginRenderPass() = 0;
        virtual void EndRenderPass() = 0;
        virtual void DiscardColorTarget(uint32_t renderTargetIndex) = 0;
        virtual void DiscardDepthStencilTarget() = 0;

        virtual void SetRenderTargets(festd::span<const TextureView> renderTargets, TextureView depthStencil) = 0;

        void SetRenderTarget(const TextureView renderTarget, const TextureView depthStencilTarget = TextureView::kInvalid)
        {
            SetRenderTargets({ &renderTarget, 1 }, depthStencilTarget);
        }

        virtual void SetViewport(RectF viewport) = 0;
        virtual void SetScissor(RectInt scissor) = 0;

        void SetViewport(const Vector2UInt size)
        {
            const RectF viewport = RectF::FromPosAndSize({ 0.0f, 0.0f }, Vector2(size));
            SetViewport(viewport);
        }

        virtual void SetPipeline(const GraphicsPipeline* pipeline) = 0;
        virtual void SetPipeline(const ComputePipeline* pipeline) = 0;
        virtual void SetIndirectArgs(BufferView arguments) = 0;

        virtual void SetStencilRef(uint8_t stencilRef) = 0;

        virtual void SetStreamBuffers(festd::span<const BufferView> bufferViews) = 0;
        virtual void SetIndexBuffer(BufferView bufferView, IndexType indexType) = 0;

        virtual void Draw(uint32_t vertexCount, uint32_t instanceCount, uint32_t vertexOffset, uint32_t instanceOffset) = 0;
        virtual void DrawIndexed(uint32_t indexCount, uint32_t instanceCount, uint32_t indexOffset, uint32_t vertexOffset,
                                 uint32_t instanceOffset) = 0;
        virtual void DispatchMesh(ComputeWorkGroupCount workGroupCount) = 0;
        virtual void DispatchMeshIndirect(uint32_t byteOffset = 0) = 0;
        virtual void Dispatch(ComputeWorkGroupCount workGroupCount) = 0;
        virtual void DispatchIndirect(uint32_t byteOffset = 0) = 0;

        virtual void Copy(BufferView destination, BufferView source) = 0;
        virtual void Copy(BufferView destination, TextureView source) = 0;

        virtual bool IsCleanState() const = 0;

    protected:
        Device* m_device = nullptr;
        FrameGraph* m_frameGraph = nullptr;
    };
} // namespace FE::Graphics::Core
