#pragma once
#include <Shaders/Base/Base.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics::Tonemap)

    struct Constants final
    {
        Texture2DDescriptor<float4> m_input;
        SamplerDescriptor m_sampler;
        //! Exposure not yet applied to the pre-exposed input.
        float m_exposureScale;
        float m_saturation;

        FE_RTTI_Reflect("7AECC614-7198-414C-9329-8FAA6A2EB80A");
    };

    struct PassDesc final
    {
        Constants m_constants;
        Core::PassColorTarget m_colorTarget;
        Core::PassGraphicsPipeline m_pipeline;

        FE_RTTI_Reflect("7E1CCA56-AF94-47AE-8063-0E39487FBDF6");
    };

FE_HOST_END_NAMESPACE
