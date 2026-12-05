#include <Shaders/Passes/DebugDraw/Mesh.hlsli>

void main(const in PixelAttributes attributes, out float4 color : SV_Target0)
{
    const MeshDraw draw = GConstants.m_meshDraws.LoadElement(attributes.m_drawIndex);
    const PassData pass = GConstants.m_pass.Load();

    // Shading only separates the faces of the shape; the color stays recognizable from every direction.
    const float3 viewDirection = normalize(pass.m_cameraPosition.xyz - attributes.m_worldPosition);
    const float facing = abs(dot(normalize(attributes.m_normal), viewDirection));
    const float4 baseColor = UnpackColor(draw.m_color);
    const float visibility = GetSceneVisibility(attributes.m_position, draw.m_occludedOpacity);
    color = float4(baseColor.rgb * (0.55f + 0.45f * facing), baseColor.a * visibility);
}
