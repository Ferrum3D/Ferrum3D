#pragma once
#include <Shaders/Lighting/LightClusters.hlsli>
#include <Shaders/Shadows/ScreenTrace.hlsli>
#include <Shaders/Shadows/ShadowRays.hlsli>

namespace Shadows
{
    namespace Local
    {
        //! The camera whose pixels select the mips, taken from ShadowData.
        struct Camera
        {
            //! xyz: position; w: world size of one of its pixels at unit distance.
            float4 m_positionFootprint;
            bool m_isOrthographic;
            bool m_isValid;
        };


        //! A position projected into one mip of a local shadow map.
        struct Projection
        {
            uint m_block;
            uint m_mip;
            //! Texel coordinates in the mip.
            float2 m_texel;
            float m_depth;
            bool m_isValid;
        };


        Camera CreateCamera(const ShadowData data)
        {
            Camera camera;
            camera.m_positionFootprint = data.m_cameraPosition;
            camera.m_isOrthographic = data.m_isOrthographicCamera != 0;
            camera.m_isValid = true;
            return camera;
        }


        Camera LoadCamera(const ShadowBinding binding)
        {
            if (!binding.m_data.IsValid() || !binding.m_localLightMaps.IsValid())
                return (Camera)0;

            return CreateCamera(WaveUniformShadowData(binding.m_data.Load()));
        }


        uint LoadLightMaps(const ShadowBinding binding, const uint lightIndex)
        {
            return binding.m_localLightMaps.IsValid() ? binding.m_localLightMaps.LoadNonUniform(lightIndex) : kLocalShadowNoMap;
        }


        //! The map that shows the position: the only map of a spot light, or the cube face of a point light.
        uint SelectMap(const uint lightMaps, const float3 lightPosition, const float3 worldPosition)
        {
            const uint firstMap = lightMaps & ~kLocalShadowPointFlag;
            if ((lightMaps & kLocalShadowPointFlag) == 0)
                return firstMap;

            // Faces are ordered +X, -X, +Y, -Y, +Z, -Z.
            const float3 delta = worldPosition - lightPosition;
            const float3 magnitude = abs(delta);
            uint axis = 2;
            if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z)
                axis = 0;
            else if (magnitude.y >= magnitude.z)
                axis = 1;

            return firstMap + axis * 2 + (delta[axis] < 0.0f ? 1 : 0);
        }


        //! World size of a texel of the mip at the position.
        float GetTexelSize(const LocalShadowMapData map, const uint mip, const float3 worldPosition)
        {
            const float distance = max(dot(worldPosition - map.m_positionTexelScale.xyz, map.m_forward), 0.0001f);
            return distance * map.m_positionTexelScale.w * float(1u << mip);
        }


        //! Continuous mip of the camera pixel at the position; SelectMip() selects its ceiling.
        float GetPixelMip(const Camera camera, const LocalShadowMapData map, const float3 worldPosition, const float levelBias)
        {
            const float pixelSize =
                Shadows::GetCameraPixelSize(camera.m_positionFootprint, camera.m_isOrthographic, worldPosition);
            return Shadows::GetPixelLevel(pixelSize, GetTexelSize(map, 0, worldPosition), levelBias);
        }


        // The finest mip whose texels are no smaller than the camera pixel at the position. Marking and sampling must agree, so
        // both call this function.
        uint SelectMip(const Camera camera, const LocalShadowMapData map, const float3 worldPosition,
                       const float levelBias = 0.0f)
        {
            return (uint)clamp(ceil(GetPixelMip(camera, map, worldPosition, levelBias)), 0.0f, float(kLocalShadowMipCount - 1));
        }


        Projection ProjectMip(const LocalShadowMapData map, const uint mip, const float3 worldPosition)
        {
            const float4 clip = mul(float4(worldPosition, 1.0f), map.m_viewProjection);
            const float size = float(kShadowVirtualSize >> mip);

            Projection result;
            result.m_block = map.m_firstBlock + mip;
            result.m_mip = mip;
            result.m_texel = (clip.xy / clip.w * float2(0.5f, -0.5f) + 0.5f) * size;
            result.m_depth = clip.z / clip.w;
            const bool isInside = all(result.m_texel >= 0.0f) && all(result.m_texel < size);
            result.m_isValid = clip.w > 0.0f && isInside && result.m_depth > 0.0f && result.m_depth < 1.0f;
            return result;
        }


        uint GetPageIndex(const Projection projection, const int2 texel)
        {
            const uint2 clamped = uint2(clamp(texel, 0, int(kShadowVirtualSize >> projection.m_mip) - 1));
            return Shadows::GetPageIndex(projection.m_block, int2(0, 0), clamped);
        }


        //! Kernel radius of the rays of a light in world units, zero for a light without size.
        float GetKernelRadius(const ShadowData data, const LocalShadowMapData map)
        {
            return map.m_lightRadius > 0.0f ? data.m_maxKernelRadius : 0.0f;
        }


        void RequestProjection(RWStructuredBuffer<uint> requests, const LocalShadowMapData map, const Projection projection,
                               const float3 worldPosition, const float kernelRadius, const uint flags, const bool isFeedback)
        {
            if (!projection.m_isValid)
                return;

            const float texelSize = GetTexelSize(map, projection.m_mip, worldPosition);
            const float radius = Shadows::GetKernelTexels(kernelRadius, texelSize) + float(kShadowFilterFootprintTexels);
            Shadows::RequestTexels(requests, projection.m_block, int2(0, 0), projection.m_texel, radius,
                                   kShadowVirtualSize >> projection.m_mip, flags, isFeedback);
        }


        //! Request the mip that the rays read, and the next coarser mip when the receiver blends towards it.
        void RequestMips(RWStructuredBuffer<uint> requests, const ShadowData data, const Camera camera,
                         const LocalShadowMapData map, const uint mip, const float3 worldPosition, const float levelBias,
                         const uint flags, const bool isFeedback)
        {
            const float kernelRadius = GetKernelRadius(data, map);
            RequestProjection(requests, map, ProjectMip(map, mip, worldPosition), worldPosition, kernelRadius, flags, isFeedback);
            const Shadows::LevelBlend blend =
                Shadows::GetLevelBlend(GetPixelMip(camera, map, worldPosition, levelBias), mip, kLocalShadowMipCount);
            if (blend.m_coarserWeight > 0.0f)
            {
                RequestProjection(requests, map, ProjectMip(map, mip + 1, worldPosition), worldPosition, kernelRadius, flags,
                                  isFeedback);
            }
        }


        void RequestLightPages(RWStructuredBuffer<uint> pageTable, const ShadowData data,
                               const StructuredBufferDescriptor<LocalShadowMapData> maps, const Camera camera,
                               const uint lightMaps, const float3 worldPosition, const float levelBias, const uint extraBias)
        {
            const LocalShadowMapData first = maps.Load(lightMaps & ~kLocalShadowPointFlag);
            const LocalShadowMapData map = maps.Load(SelectMap(lightMaps, first.m_positionTexelScale.xyz, worldPosition));
            const uint mip = min(SelectMip(camera, map, worldPosition, levelBias) + extraBias, kLocalShadowMipCount - 1);
            const uint flags = kShadowPageRequested | (extraBias != 0 ? kShadowPageCoarse : 0);
            RequestMips(pageTable, data, camera, map, mip, worldPosition, levelBias, flags, false);
        }


        //! Request the pages of every shadowed light in the light cluster of the position.
        void RequestPages(RWStructuredBuffer<uint> pageTable, const ShadowData data, const LocalLightingBinding lighting,
                          const StructuredBufferDescriptor<LocalShadowMapData> maps,
                          const StructuredBufferDescriptor<uint32_t> lightMaps, const float3 worldPosition, const float2 pixel,
                          const uint extraBias = 0)
        {
            if (!lighting.m_clusters.IsValid() || !lightMaps.IsValid())
                return;

            const Camera camera = CreateCamera(data);
            const LightClusterData clusters = lighting.m_clusters.Load();
            const uint base = GetLightClusterBase(clusters, worldPosition, pixel);
            for (uint word = 0; word < clusters.m_wordCount; ++word)
            {
                const uint mask = lighting.m_masks.Load(base + word);
                // Scalarized like the shading loop, so the map loads stay uniform.
                uint merged = WaveActiveBitOr(mask);
                while (merged != 0)
                {
                    const uint bit = firstbitlow(merged);
                    merged &= ~(1u << bit);
                    const uint lightMap = lightMaps.Load(word * 32 + bit);
                    if (lightMap == kLocalShadowNoMap || (mask & (1u << bit)) == 0)
                        continue;

                    RequestLightPages(pageTable, data, maps, camera, lightMap, worldPosition, data.m_levelBias, extraBias);
                }
            }
        }


        //! The map and mip that the lookups of a position read. The map is loaded again where it is used: its matrix would
        //! otherwise stay in registers throughout the shadow lookup.
        struct MipSelection
        {
            uint m_mapIndex;
            uint m_mip;
            //! Continuous mip of the camera pixel at the position.
            float m_pixelMip;
            bool m_isBacked;
        };


        //! The map of the light that shows the position, with the mip that SelectMip() selects or the next coarser one whose page
        //! under the position is backed. Pages are requested for this position, so the selection must not use one that is offset
        //! from it.
        MipSelection SelectBackedMip(const ShadowBinding binding, const Camera camera, const uint lightMaps,
                                     const float3 worldPosition, const float levelBias)
        {
            MipSelection result = (MipSelection)0;
            const LocalShadowMapData first = binding.m_localMaps.LoadNonUniform(lightMaps & ~kLocalShadowPointFlag);
            const float3 lightPosition = first.m_positionTexelScale.xyz;
            result.m_mapIndex = SelectMap(lightMaps, lightPosition, worldPosition);
            const LocalShadowMapData map = binding.m_localMaps.LoadNonUniform(result.m_mapIndex);

            result.m_pixelMip = GetPixelMip(camera, map, worldPosition, levelBias);
            const uint selectedMip = (uint)clamp(ceil(result.m_pixelMip), 0.0f, float(kLocalShadowMipCount - 1));
            if (binding.m_feedback.IsValid())
            {
                RequestMips(binding.m_feedback.Get(),
                            WaveUniformShadowData(binding.m_data.Load()),
                            camera,
                            map,
                            selectedMip,
                            worldPosition,
                            levelBias,
                            kShadowPageRequested,
                            true);
            }

            // Positions that requested no pages, e.g. transparent surfaces behind others, fall back to coarser mips.
            for (uint mip = selectedMip; mip < kLocalShadowMipCount && !result.m_isBacked; ++mip)
            {
                const Projection center = ProjectMip(map, mip, worldPosition);
                if (!center.m_isValid)
                    return result;

                result.m_mip = mip;
                const uint entryIndex = GetPageIndex(center, int2(floor(center.m_texel)));
                result.m_isBacked = Shadows::IsBacked(binding.m_pageTable.LoadNonUniform(entryIndex));
            }

            return result;
        }


        //! Shadow rays from one receiver towards the light sphere in one mip for Shadows::Trace(), as clip x, y and w, which
        //! are linear along a ray. The light centre is at clip zero, so the end of a ray is its offset. The parameter of a ray
        //! is the fraction s of the way from the receiver to its end.
        struct LocalRays
        {
            ShadowBinding m_binding;
            float3 m_clipStart;
            //! Clip offsets of the light sphere along two axes across the direction from the receiver to the light.
            float3 m_clipTangent;
            float3 m_clipBitangent;
            //! Distance along the axis of the depth d is x / (d + y).
            float2 m_depthToDistance;
            //! World size of a texel of the mip per unit of distance along the axis.
            float m_texelScale;
            uint m_block;
            uint m_size;
            //! End of the current ray, and the scale from a distance along the axis to its fraction.
            float3 m_clipEnd;
            float m_fractionScale;

            void BeginRay(const float2 diskOffset)
            {
                m_clipEnd = diskOffset.x * m_clipTangent + diskOffset.y * m_clipBitangent;
                m_fractionScale = 1.0f / max(m_clipStart.z - m_clipEnd.z, 1e-6f * m_clipStart.z);
            }


            //! At fraction s a ray reads texels u = s * radius / (1 - s) away from the receiver, in receiver texel units, which
            //! is the sample position.
            float GetParameter(const float u)
            {
                return u / (1.0f + u);
            }


            //! Distances along the map axis of the surface under the ray at fraction s, and of the ray point itself.
            float2 LoadSurfaceDistance(const float s)
            {
                const float3 clip = lerp(m_clipStart, m_clipEnd, s);
                const float2 uv = clip.xy / clip.z * float2(0.5f, -0.5f) + 0.5f;

                // Rays that leave a cube face read its edge instead; counting them as unoccluded leaves a lit seam.
                const uint2 texel = min(uint2(saturate(uv) * float(m_size)), m_size - 1);
                const uint entry = m_binding.m_pageTable.LoadNonUniform(Shadows::GetPageIndex(m_block, int2(0, 0), texel));
                const float depth = asfloat(Shadows::LoadTexelBits(m_binding, entry, texel));
                const float surfaceDistance = m_depthToDistance.x / (depth + m_depthToDistance.y);
                return float2(clip.z > 0.0f ? surfaceDistance : 1e30f, clip.z);
            }


            Shadows::SurfaceTest Test(const float s)
            {
                const float2 distances = LoadSurfaceDistance(s);
                Shadows::SurfaceTest test;
                test.m_gap = distances.y - distances.x;
                test.m_tolerance = distances.y * m_texelScale;
                test.m_crossing = (m_clipStart.z - distances.x) * m_fractionScale;
                return test;
            }
        };


        //! Two unit vectors across the direction, after Duff et al., "Building an Orthonormal Basis, Revisited".
        void GetTangentBasis(const float3 direction, out float3 tangent, out float3 bitangent)
        {
            const float sign = direction.z >= 0.0f ? 1.0f : -1.0f;
            const float a = -1.0f / (sign + direction.z);
            const float b = direction.x * direction.y * a;
            tangent = float3(1.0f + sign * direction.x * direction.x * a, sign * b, -sign * direction.x);
            bitangent = float3(b, sign + direction.y * direction.y * a, -direction.y);
        }


        //! Fraction of the light visible from the receiver; see Shadows::Trace(). The receiver may be offset towards the
        //! light from the position that selected the mip, which keeps its mip.
        float TraceMips(const ShadowBinding binding, const MipSelection selection, const float3 receiverPosition,
                        const float3 normal, const float2 noise)
        {
            const LocalShadowMapData map = binding.m_localMaps.LoadNonUniform(selection.m_mapIndex);
            const ShadowData data = WaveUniformShadowData(binding.m_data.Load());
            const float3 lightPosition = map.m_positionTexelScale.xyz;
            const uint mip = Shadows::SelectBlendedLevel(selection.m_pixelMip, selection.m_mip, kLocalShadowMipCount, noise.x);

            // Offset along the normal and towards the light by a few texels of the mip to avoid self-shadowing.
            const float texelSize = GetTexelSize(map, mip, receiverPosition);
            const float3 toLight = lightPosition - receiverPosition;
            const float lightDistance = length(toLight);
            const float3 direction = toLight / max(lightDistance, 1e-6f);
            const float3 start = receiverPosition + (normal * 2.0f + direction) * texelSize;

            float3 tangent;
            float3 bitangent;
            GetTangentBasis(direction, tangent, bitangent);

            LocalRays rays;
            rays.m_binding = binding;
            rays.m_clipStart = mul(float4(start, 1.0f), map.m_viewProjection).xyw;
            rays.m_clipTangent = mul(float4(tangent * map.m_lightRadius, 0.0f), map.m_viewProjection).xyw;
            rays.m_clipBitangent = mul(float4(bitangent * map.m_lightRadius, 0.0f), map.m_viewProjection).xyw;
            rays.m_depthToDistance = map.m_depthToDistance;
            rays.m_texelScale = map.m_positionTexelScale.w * float(1u << mip);
            rays.m_block = map.m_firstBlock + mip;
            rays.m_size = kShadowVirtualSize >> mip;
            rays.m_clipEnd = 0.0f;
            rays.m_fractionScale = 0.0f;

            // Rays end where u reaches the kernel radius, and short of the light, where the map ends.
            const float kernelRadius = Shadows::GetTraceKernelRadius(
                GetKernelRadius(data, map), GetTexelSize(map, 0, receiverPosition), selection.m_pixelMip, selection.m_mip);
            const float lastOffset = map.m_lightRadius > 0.0f ? min(kernelRadius / map.m_lightRadius, 9.0f) : 0.0f;
            const float lastFraction = lastOffset / (1.0f + lastOffset);
            const float firstFraction = texelSize / max(lightDistance, 1e-6f);
            const Shadows::Schedule schedule = Shadows::CreateSchedule(data, lastOffset, firstFraction, lastFraction);
            return Shadows::Trace(rays, schedule, noise);
        }


        //! Noise of the rays of a light at a pixel; the first map of the light decorrelates the lights of the pixel.
        float2 GetRayNoise(const ShadowData data, const uint lightMaps, const float2 pixel)
        {
            return Shadows::GetNoise(pixel, data.m_frameIndex, (lightMaps & ~kLocalShadowPointFlag) + 1);
        }


        //! Fraction of a local light visible from the position; 1 for lights without a shadow map. pixel seeds the noise of the
        //! rays.
        float SampleVisibility(const ShadowBinding binding, const Camera camera, const uint lightMaps, const float3 worldPosition,
                               const float3 normal, const float2 pixel)
        {
            if (!camera.m_isValid || lightMaps == kLocalShadowNoMap)
                return 1.0f;

            const ShadowData data = WaveUniformShadowData(binding.m_data.Load());
            const MipSelection selection = SelectBackedMip(binding, camera, lightMaps, worldPosition, data.m_levelBias);
            if (!selection.m_isBacked)
                return 1.0f;

            return TraceMips(binding, selection, worldPosition, normal, GetRayNoise(data, lightMaps, pixel));
        }


        //! SampleVisibility for a surface in the camera depth, with the short ray of Directional::SampleVisibility towards
        //! the light. The ray passes through the light, so the shadow rays from its end read the same texels as at the surface,
        //! which selects the map and the mip.
        float SampleVisibility(const ShadowBinding binding, const Camera camera, const uint lightMaps,
                               const ScreenTrace::Context trace, const float3 worldPosition, const float3 normal,
                               const float3 directionToLight, const float2 pixel)
        {
            if (!camera.m_isValid || lightMaps == kLocalShadowNoMap)
                return 1.0f;

            const ShadowData data = WaveUniformShadowData(binding.m_data.Load());
            const MipSelection selection = SelectBackedMip(binding, camera, lightMaps, worldPosition, data.m_levelBias);
            if (!selection.m_isBacked)
                return 1.0f;

            float3 lookupPosition = worldPosition;
            const bool isEnabled = trace.m_isValid && data.m_screenTraceTexels > 0.0f && !camera.m_isOrthographic;
            if (isEnabled && dot(normal, directionToLight) > 0.0f)
            {
                // The ray follows the continuous mip of the surface, and stays well short of the light.
                const LocalShadowMapData map = binding.m_localMaps.LoadNonUniform(selection.m_mapIndex);
                const float lightDistance = length(map.m_positionTexelScale.xyz - worldPosition);
                const float texelSize =
                    Shadows::GetContinuousTexelSize(GetTexelSize(map, 0, worldPosition), selection.m_pixelMip, selection.m_mip);
                const float rayLength = min(texelSize * data.m_screenTraceTexels, lightDistance * 0.5f);
                const float pixelSize = Shadows::GetCameraPixelSize(camera.m_positionFootprint, false, worldPosition);
                if (ScreenTrace::IsOccluded(trace, worldPosition + normal * pixelSize, directionToLight, rayLength, pixelSize, 4))
                    return 0.0f;

                lookupPosition += directionToLight * rayLength;
            }

            return TraceMips(binding, selection, lookupPosition, normal, GetRayNoise(data, lightMaps, pixel));
        }
    } // namespace Local
} // namespace Shadows
