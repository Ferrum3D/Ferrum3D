#include <Shaders/Passes/Visibility/Coverage.hlsli>

FE_COVERAGE_PIXEL_SHADER
void main(CoverageInput input, out uint2 output : SV_Target0)
{
    output = input.m_visibility;
}
