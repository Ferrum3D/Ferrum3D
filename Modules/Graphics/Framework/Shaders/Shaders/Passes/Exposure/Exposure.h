#pragma once
#include <Shaders/Base/Base.h>

FE_HOST_BEGIN_NAMESPACE(FE::Graphics::Exposure)
    FE_CONSTEXPR uint32_t kHistogramBinCount = 64;


    struct Constants final
    {
        Texture2DDescriptor<float3> m_input;
        RWStructuredBufferDescriptor<uint32_t> m_histogram;
        uint2 m_resolution;
        float m_preExposure;
        float m_minEV100;
        float m_maxEV100;
        float m_lowPercentile;
        float m_highPercentile;
        float m_minExposureEV100;
        float m_maxExposureEV100;
        float m_compensation;
        FE_RTTI_Reflect("14F943A1-4ABF-4903-BA6C-DD90315EA45F");
    };
FE_HOST_END_NAMESPACE
