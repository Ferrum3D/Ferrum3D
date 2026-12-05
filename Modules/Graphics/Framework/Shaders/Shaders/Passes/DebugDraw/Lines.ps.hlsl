#include <Shaders/Passes/DebugDraw/Lines.hlsli>

void main(const in PixelAttributes attributes, out float4 color : SV_Target0)
{
    const float coverage = saturate(attributes.m_halfWidth + 0.5f - abs(attributes.m_edgeDistance));
    const float visibility = GetSceneVisibility(attributes.m_position, attributes.m_occludedOpacity);
    color = float4(attributes.m_color.rgb, attributes.m_color.a * coverage * visibility);
    if (color.a <= 0.0f)
        discard;
}
