#define FE_TEXTURE_FEEDBACK_GROUP_SIZE 64
#include <Shaders/Materials/TextureMapping.hlsli>
#include <Shaders/Passes/Visibility/Reconstruction.hlsli>
#include <Shaders/Streaming/TextureFeedback.hlsli>
#include <Shaders/Streaming/VisibilityTextureFeedback.h>

[[vk::push_constant]] VisibilityTextureFeedbackConstants GConstants;

//! Interpolated attributes of the visible surface and their screen-space derivatives, before material transforms.
struct FeedbackSurface
{
    float2 m_uv;
    float2 m_uvDx;
    float2 m_uvDy;
    float3 m_position;
    float3 m_positionDx;
    float3 m_positionDy;
};


bool ReconstructFeedbackSurface(const MeshDrawData draw, const float4x4 projection, const uint primitive, const float2 ndc,
                                const float2 ndcPerPixel, out FeedbackSurface surface)
{
    surface = (FeedbackSurface)0;
    uint3 indices;
    if (!LoadVisibilityTriangle(draw, primitive, indices))
        return false;

    float4 clip[3];
    float3 positions[3];
    float2 texcoords[3];
    [unroll] for (uint i = 0; i < 3; ++i)
    {
        const uint offset = indices[i] * sizeof(VertexInput);
        const float4 position = mul(float4(draw.m_geometry.ReadNonUniform<float3>(offset), 1), draw.m_worldTransform);
        positions[i] = position.xyz;
        clip[i] = mul(position, projection);
        texcoords[i] = Math::Pack::RG16FloatToRG32Float(draw.m_geometry.ReadNonUniform<uint>(offset + 12));
    }

    PerspectiveWeights weights;
    if (!ComputePerspectiveWeights(clip[0], clip[1], clip[2], ndc, ndcPerPixel, weights))
        return false;

    const float3x2 uvs = float3x2(texcoords[0], texcoords[1], texcoords[2]);
    surface.m_uv = mul(weights.m_value, uvs);
    surface.m_uvDx = mul(weights.m_ddx, uvs);
    surface.m_uvDy = mul(weights.m_ddy, uvs);

    const float3x3 worldPositions = float3x3(positions[0], positions[1], positions[2]);
    surface.m_position = mul(weights.m_value, worldPositions);
    surface.m_positionDx = mul(weights.m_ddx, worldPositions);
    surface.m_positionDy = mul(weights.m_ddy, worldPositions);
    return all(isfinite(surface.m_uv));
}


float4 LoadUvTransform(const uint mapping, const MaterialInstanceTable::Row material, const MeshDrawData draw)
{
    if ((mapping & kTextureMappingTransformFlag) == 0)
        return float4(1, 1, 0, 0);

    const uint offset = mapping >> kTextureMappingTransformByteOffsetShift;
    BufferPointer parameters = material.m_materialParameters.Get();
    if ((mapping & kTextureMappingInstanceTransformFlag) != 0)
        parameters = draw.m_instance.m_instanceData.Get();

    if ((mapping & kTextureMappingTransformOffsetFlag) != 0)
        return parameters.ReadNonUniform<float4>(offset);

    return float4(parameters.ReadNonUniform<float2>(offset), 0, 0);
}


//! Records the coordinates a material computes for the texture with its declared mapping. Material samplers are wrapping,
//! isotropic and unbiased static samplers, so the LOD that Record computes from the gradients matches the hardware.
void RecordTexture(const MaterialTextureTable::Row texture, const MaterialInstanceTable::Row material,
                   const MeshDrawData draw, const FeedbackSurface surface, const float lodScale)
{
    const uint mapping = texture.m_mapping.Get();
    const uint projection = mapping & kTextureMappingProjectionMask;
    if (projection == kTextureMappingUnsupported)
        return;

    const float4 transform = LoadUvTransform(mapping, material, draw);
    if (projection == kTextureMappingTexcoord)
    {
        TextureFeedback::Record(GConstants.m_output,
                                texture,
                                TextureMapping::Transform(surface.m_uv, transform),
                                TextureMapping::TransformGradient(surface.m_uvDx, transform) * lodScale,
                                TextureMapping::TransformGradient(surface.m_uvDy, transform) * lodScale);
        return;
    }

    // Every plane is recorded, since the blend weights depend on shading normals that feedback does not reconstruct.
    // A plane perpendicular to the surface projects it onto a line, so its waste is a single row or column of tiles.
    for (uint plane = 0; plane < 3; ++plane)
    {
        const float2 uv = TextureMapping::GetTriplanarCoordinates(surface.m_position, plane);
        const float2 uvDx = TextureMapping::GetTriplanarCoordinates(surface.m_positionDx, plane);
        const float2 uvDy = TextureMapping::GetTriplanarCoordinates(surface.m_positionDy, plane);
        TextureFeedback::Record(GConstants.m_output,
                                texture,
                                TextureMapping::Transform(uv, transform),
                                TextureMapping::TransformGradient(uvDx, transform) * lodScale,
                                TextureMapping::TransformGradient(uvDy, transform) * lodScale);
    }
}


void ProcessPixel(const uint2 pixel)
{
    if (any(pixel >= GConstants.m_resolution))
        return;

    const uint2 id = GConstants.m_visibility.Load(uint3(pixel, 0));
    if (id.x == 0)
        return;

    const uint type = id.x >> kObjectTypeShift;
    const uint sourceIndex = WaveActiveAllEqual(type) ? WaveReadLaneFirst(type) : type;
    const TextureFeedbackSource source = GConstants.m_sources.LoadElement(sourceIndex);
    if (!source.m_geometry.IsValid())
        return;

    MeshViewData view = (MeshViewData)0;
    view.m_view = WaveUniformView(GConstants.m_view.Load());
    view.m_scene = source.m_geometry;
    // Lanes of different object types read the scenes of different sources.
    const MeshSceneData scene = source.m_geometry.m_ptr.ReadNonUniform<MeshSceneData>(0);
    const uint instance = (id.x & kObjectIndexMask) - 1;
    const MeshDrawData draw = ResolveMeshDrawData(view, instance, DecodeLod(id.y));
    const MaterialInstanceTable::Row material = scene.m_materials.ReadRow(draw.m_group.m_materialInstance.Get());
    const DB::Slice<MaterialTextureTable> textures = material.m_textures.Get();
    if (textures.m_count == 0)
        return;

    const float2 ndcPerPixel = float2(2, -2) / GConstants.m_resolution;
    const float2 ndc = (float2(pixel) + 0.5f) * ndcPerPixel + float2(-1, 1);
    FeedbackSurface surface;
    if (!ReconstructFeedbackSurface(draw, view.m_view.m_viewProjection, id.y, ndc, ndcPerPixel, surface))
        return;

    const float lodScale = exp2(view.m_view.m_jitterAndLodBias.z);
    for (uint i = 0; i < textures.m_count; ++i)
        RecordTexture(scene.m_materialTextures.ReadRow(textures.At(i)), material, draw, surface, lodScale);
}


//! Every thread visits one pixel of a 4x4 block, a different one each frame, which covers the screen every 16 frames.
//! Feedback tiles span hundreds of texels, so the subsampling rarely misses a tile within the streamer's keep window.
FE_NUM_THREADS(8, 8, 1)
void main(uint3 block : SV_DispatchThreadID, uint lane : SV_GroupIndex)
{
    TextureFeedback::GFeedbackKeys[lane] = kInvalidIndex;
    TextureFeedback::GFeedbackBits[lane] = 0;
    GroupMemoryBarrierWithGroupSync();
    ProcessPixel(block.xy * kTextureFeedbackBlockSize + TextureFeedback::GetPhaseOffset(GConstants.m_phase));
    GroupMemoryBarrierWithGroupSync();

    const uint key = TextureFeedback::GFeedbackKeys[lane];
    if (key != kInvalidIndex)
        InterlockedOr(GConstants.m_output.Get()[key], TextureFeedback::GFeedbackBits[lane]);
}
