#include <Shaders/Passes/Exposure/Exposure.h>
[[vk::push_constant]] Constants GConstants;

FE_NUM_THREADS(kHistogramBinCount, 1, 1)
void main(uint index : SV_GroupIndex)
{
    GConstants.m_histogram.Store(index, 0);
}
