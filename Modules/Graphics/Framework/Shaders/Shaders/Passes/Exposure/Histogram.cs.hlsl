#include <Shaders/Passes/Exposure/Exposure.h>
[[vk::push_constant]] Constants GConstants;

groupshared uint GBins[kHistogramBinCount];

FE_NUM_THREADS(16, 16, 1)
void main(uint3 dispatch : SV_DispatchThreadID, uint lane : SV_GroupIndex)
{
    for (uint index = lane; index < kHistogramBinCount; index += 16 * 16)
        GBins[index] = 0;
    GroupMemoryBarrierWithGroupSync();

    if (all(dispatch.xy < GConstants.m_resolution))
    {
        const float3 color = GConstants.m_input.Load(uint3(dispatch.xy, 0)) / GConstants.m_preExposure;
        const float luminance = dot(max(color, 0), float3(0.2126f, 0.7152f, 0.0722f));
        if (isfinite(luminance) && luminance > 0)
        {
            const float ev100 = log2(luminance / (0.18f * 1.2f));
            const float normalized = saturate((ev100 - GConstants.m_minEV100) / (GConstants.m_maxEV100 - GConstants.m_minEV100));
            const uint bin = 1 + min(uint(normalized * (kHistogramBinCount - 1)), kHistogramBinCount - 2);
            InterlockedAdd(GBins[bin], 1);
        }
        else
        {
            InterlockedAdd(GBins[0], 1);
        }
    }

    GroupMemoryBarrierWithGroupSync();
    for (uint index = lane; index < kHistogramBinCount; index += 16 * 16)
        InterlockedAdd(GConstants.m_histogram.Get()[index], GBins[index]);
}
