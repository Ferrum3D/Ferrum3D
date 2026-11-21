#include <Shaders/Shadows/ShadowDepth.hlsli>

void main(const ShadowVertex input)
{
    ShadowDepth::Write(input.m_position, input.m_viewIndex);
}
