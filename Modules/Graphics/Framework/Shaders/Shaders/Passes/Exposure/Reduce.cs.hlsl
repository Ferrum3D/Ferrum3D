#include <Shaders/Passes/Exposure/Exposure.h>
[[vk::push_constant]] Constants GConstants;

FE_NUM_THREADS(1, 1, 1)
void main()
{
    uint count = 0;
    for (uint index = 1; index < kHistogramBinCount; ++index)
        count += GConstants.m_histogram.Load(index);

    const float low = count * GConstants.m_lowPercentile;
    const float high = count * GConstants.m_highPercentile;
    float prefix = 0;
    float weighted = 0;
    float samples = 0;
    for (uint index = 1; index < kHistogramBinCount; ++index)
    {
        const float binCount = GConstants.m_histogram.Load(index);
        const float accepted = max(0, min(prefix + binCount, high) - max(prefix, low));
        const float ev100 = lerp(GConstants.m_minEV100, GConstants.m_maxEV100, (float(index) - 0.5f) / (kHistogramBinCount - 1));
        weighted += accepted * ev100;
        samples += accepted;
        prefix += binCount;
    }

    const float metered = samples > 0 ? weighted / samples : GConstants.m_minExposureEV100;
    const float target = clamp(metered, GConstants.m_minExposureEV100, GConstants.m_maxExposureEV100);
    GConstants.m_histogram.Store(kHistogramBinCount, asuint(metered));
    GConstants.m_histogram.Store(kHistogramBinCount + 1, asuint(target));
    GConstants.m_histogram.Store(kHistogramBinCount + 2, asuint(exp2(clamp(GConstants.m_compensation - target, -32.0f, 24.0f)) / 1.2f));
    GConstants.m_histogram.Store(kHistogramBinCount + 3, count);
}
