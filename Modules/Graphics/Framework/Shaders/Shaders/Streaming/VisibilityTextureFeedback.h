#pragma once
#include <Shaders/Passes/MeshPass/GpuWork.h>
#include <Shaders/Streaming/TextureFeedback.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics)
#if FE_HOST
    using MeshPass::MeshSceneData;
#endif

    // Every visibility producer can register triangle geometry and material tables for its encoded object type.
    struct TextureFeedbackSource final
    {
        ConstantsPtr<MeshSceneData> m_geometry;
        FE_RTTI_Reflect("C3B4F542-9046-4459-BDBD-9F79FCC10E32");
    };


    struct VisibilityTextureFeedbackConstants final
    {
        Texture2DDescriptor<uint2> m_visibility;
        RWStructuredBufferDescriptor<uint32_t> m_output;
        ConstantsPtr<TextureFeedbackSource> m_sources;
        ConstantsPtr<ViewData> m_view;
        uint2 m_resolution;
        //! Selects the pixel of every 4x4 block that records feedback; see TextureFeedback::GetPhaseOffset.
        uint32_t m_phase;
        FE_RTTI_Reflect("11623828-2426-4719-A29F-930B0CDE57C6");
    };
FE_HOST_END_NAMESPACE
