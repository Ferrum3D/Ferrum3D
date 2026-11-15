#include <GameFramework/Editor/Selection.h>
#include <Graphics/Core/GraphicsQueue.h>
#include <Graphics/Core/PipelineVariantSet.h>
#include <Graphics/Core/ResourcePool.h>
#include <Graphics/Passes/VisibilityPass.h>
#include <Graphics/Renderer.h>
#include <Graphics/Scene/RenderViewData.h>
#include <Shaders/Editor/Selection.h>

namespace FE::Editor
{
    namespace
    {
        struct SelectionPipeline final : public Graphics::Core::ComputePipelineVariantSet
        {
            FE_DECLARE_PIPELINE_SET(SelectionPipeline);

        private:
            [[nodiscard]] Env::DomainFlags GetDomain() const override
            {
                return Env::DomainFlags::kEditor;
            }

            void SetupRequest(uint32_t, Graphics::Core::ComputePipelineRequest& request) override
            {
                request.m_desc.SetComputeShader("Shaders/Editor/Selection.cs.hlsl");
            }
        };
        FE_IMPLEMENT_PIPELINE_SET(SelectionPipeline);
    } // namespace


    SelectionViewModule::SelectionViewModule(Graphics::PostProcessViewModule* parent)
        : PostProcessModule(parent)
    {
    }


    void SelectionViewModule::Update(Graphics::Core::FrameGraphBlackboard&) {}


    SelectionViewModule* SelectionViewModule::TryFind(const Graphics::View* view)
    {
        if (view == nullptr)
            return nullptr;

        const auto* stack = view->GetModules().TryFind<Graphics::PostProcessViewModule>();
        return stack ? stack->TryFind<SelectionViewModule>() : nullptr;
    }


    void SelectionViewModule::SetSelection(const festd::span<const uint32_t> objects)
    {
        m_selected.assign(objects.begin(), objects.end());
    }


    void SelectionViewModule::RequestPick(const Vector2UInt pixel)
    {
        if (m_pickPending)
            return;

        m_pickPosition = pixel;
        m_pickRequested = true;
    }


    bool SelectionViewModule::ConsumePick(uint32_t& object)
    {
        if (!m_pickPending || !m_pickFence.IsReady())
            return false;

        const auto* mapped = static_cast<const uint32_t*>(m_readback->Map());
        m_readback->InvalidateMappedRange(0, sizeof(uint32_t));
        object = *mapped;
        m_readback->Unmap();
        m_pickPending = false;
        return true;
    }


    void SelectionViewModule::AddPreUpscalePasses(Graphics::Core::FrameGraph& graph,
                                                  Graphics::Core::FrameGraphBlackboard& blackboard)
    {
        using namespace Graphics;

        Core::ComputePipeline* pipeline = SelectionPipeline::GetPipeline();
        if (pipeline == nullptr || !pipeline->IsReady())
            return;

        const auto* visibility = blackboard.TryGet<Visibility::Output>();
        if (!visibility || (m_selected.empty() && !m_pickRequested))
            return;

        const auto& view = blackboard.Get<RendererViewData>();
        const Vector2UInt resolution = view.m_mainColorTarget->GetDesc().GetSize2D();
        auto selected =
            Core::Buffer::CreateStructured<uint32_t>(graph.GetDevice(), "EditorSelection", Math::Max(1u, m_selected.size()));
        if (!m_selected.empty())
        {
            FE_Verify(
                view.m_renderQueueUploader
                    ->UploadGenerated(graph, selected.Get(), m_selected.size() * sizeof(uint32_t), [this](void* destination) {
                        memcpy(destination, m_selected.data(), m_selected.size() * sizeof(uint32_t));
                    }));
        }
        else
        {
            FE_Verify(view.m_renderQueueUploader->Upload(graph, selected.Get(), uint32_t{ 0 }));
        }

        auto result = Core::Buffer::CreateStructured<uint32_t>(graph.GetDevice(), "EditorPick", 1);
        SelectionConstants pass{};
        pass.m_visibility = graph.GetSRV(visibility->m_target.Get());
        pass.m_color = graph.GetUAV(view.m_mainColorTarget);
        pass.m_selected = graph.GetSRV(selected.Get());
        pass.m_pickResult = graph.GetUAV(result.Get());
        pass.m_resolution = resolution;
        pass.m_selectedCount = m_selected.size();
        const Vector2UInt outputResolution = view.m_outputResolution.x > 0 ? view.m_outputResolution : resolution;
        const Vector2UInt pickPosition(m_pickPosition.x * resolution.x / outputResolution.x,
                                       m_pickPosition.y * resolution.y / outputResolution.y);
        pass.m_pickPosition = Math::Min(pickPosition, resolution - Vector2UInt(1, 1));
        pass.m_pick = m_pickRequested ? 1 : 0;
        graph.AddDispatch("EditorSelectionOutlineAndPick", pipeline, pass, Math::CeilDivide(resolution, 8u));

        if (!m_pickRequested)
            return;

        auto& renderer = Renderer::Get();
        if (!m_readback)
        {
            m_readback = Core::Buffer::CreateByteAddress(graph.GetDevice(), "EditorPickReadback", sizeof(uint32_t));
            Core::ResourceCommitParams commit;
            commit.m_memory = Core::ResourceMemory::kHostRandomAccess;
            commit.m_bindFlags = Core::BarrierAccessFlags::kCopyDest;
            renderer.GetResourcePool()->CommitBufferMemory(m_readback.Get(), commit);
        }

        graph.AddCopyPass(Core::BufferView(m_readback.Get()), Core::BufferView(result.Get()));
        m_pickFence = renderer.GetGraphicsQueue()->GetCurrentFence();
        m_pickRequested = false;
        m_pickPending = true;
    }


    void SelectionViewModule::DoRelease()
    {
        Memory::DefaultDelete(this);
    }
} // namespace FE::Editor
