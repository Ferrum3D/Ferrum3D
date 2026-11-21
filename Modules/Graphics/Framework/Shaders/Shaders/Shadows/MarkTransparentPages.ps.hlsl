#include <Shaders/Passes/MeshPass/Common.hlsli>
#include <Shaders/Shadows/LocalShadows.hlsli>
#include <Shaders/Shadows/DirectionalShadows.hlsli>

// The depth test must run before the requests, so that surfaces behind opaque geometry request nothing.
[earlydepthstencil]
void main(float4 position : SV_Position, float3 worldPosition : POSITION)
{
    const ShadowMarkRasterData data = GPass.m_passData.As<ShadowMarkRasterData>().Load();
    const ShadowData shadowData = data.m_data.Load();
    RWStructuredBuffer<uint> pageTable = data.m_pageTable.Get();
    Shadows::Directional::RequestPages(pageTable, shadowData, worldPosition);
    Shadows::Local::RequestPages(
        pageTable, shadowData, data.m_localLighting, data.m_localMaps, data.m_localLightMaps, worldPosition, position.xy);
}
