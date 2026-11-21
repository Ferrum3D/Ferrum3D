#pragma once
#include <Shaders/Shadows/ScreenSpaceShadow.h>
#include <Shaders/Shadows/ScreenTrace.hlsli>
#include <Shaders/Shadows/ShadowRays.hlsli>

namespace Shadows
{
    namespace Directional
    {
        //! A position projected into the virtual shadow map of one clip level.
        struct Projection
        {
            uint m_level;
            //! Texel coordinates in the virtual map of the level.
            float2 m_texel;
            float m_depth;
            bool m_isValid;
        };


        float2 ProjectTexel(const DirectionalShadowLevel level, const float3 worldPosition, out float depth)
        {
            const float4 clip = mul(float4(worldPosition, 1.0f), level.m_viewProjection);
            depth = clip.z;
            return (clip.xy * float2(0.5f, -0.5f) + 0.5f) * kShadowVirtualSize;
        }


        float2 ProjectTexel(const ShadowData data, const uint level, const float3 worldPosition, out float depth)
        {
            return ProjectTexel(data.m_levels.LoadElement(level), worldPosition, depth);
        }


        float GetCameraPixelSize(const ShadowData data, const float3 worldPosition)
        {
            return Shadows::GetCameraPixelSize(data.m_cameraPosition, data.m_isOrthographicCamera != 0, worldPosition);
        }


        //! Continuous level of the camera pixel at the position; Project() selects its ceiling.
        float GetPixelLevel(const ShadowData data, const float3 worldPosition)
        {
            return Shadows::GetPixelLevel(GetCameraPixelSize(data, worldPosition), data.m_level0TexelSize, data.m_levelBias);
        }


        // The finest level whose texels are no smaller than the camera pixel at this position and that still covers it with a
        // margin for filtering. Marking and sampling must agree, so both call this function.
        Projection Project(const ShadowData data, const float3 worldPosition, const uint extraBias = 0)
        {
            const float pixelLevel = ceil(GetPixelLevel(data, worldPosition));
            const uint lastLevel = data.m_levelCount > 0 ? data.m_levelCount - 1 : 0;
            const uint levelBias = min((uint)max(pixelLevel, 0.0f) + extraBias, lastLevel);

            Projection result = (Projection)0;
            for (uint level = (uint)levelBias; level < data.m_levelCount; ++level)
            {
                float depth;
                const float2 texel = ProjectTexel(data, level, worldPosition, depth);
                const bool isInsideMap = all(texel >= 2.0f) && all(texel <= kShadowVirtualSize - 2.0f);
                if (isInsideMap && depth > 0.0f && depth < 1.0f)
                {
                    result.m_level = level;
                    result.m_texel = texel;
                    result.m_depth = depth;
                    result.m_isValid = true;
                    return result;
                }
            }

            return result;
        }


        //! Kernel radius of the directional shadow rays in world units, zero for a directional light without size.
        float GetKernelRadius(const ShadowData data)
        {
            return data.m_penumbraPerDistance > 0.0f ? data.m_maxKernelRadius : 0.0f;
        }


        void RequestProjection(RWStructuredBuffer<uint> requests, const ShadowData data, const Projection projection,
                               const uint flags, const bool isFeedback)
        {
            if (!projection.m_isValid)
                return;

            const DirectionalShadowLevel level = data.m_levels.LoadElement(projection.m_level);
            const float kernelTexels = Shadows::GetKernelTexels(GetKernelRadius(data), level.m_texelSize);
            const float radius = kernelTexels + float(kShadowFilterFootprintTexels);
            Shadows::RequestTexels(requests, projection.m_level, level.m_pageOrigin, projection.m_texel, radius,
                                   kShadowVirtualSize, flags, isFeedback);
        }


        //! Request the level that the rays read, and the next coarser level when the receiver blends towards it.
        void RequestLevels(RWStructuredBuffer<uint> requests, const ShadowData data, Projection projection,
                           const float3 worldPosition, const uint flags, const bool isFeedback)
        {
            if (!projection.m_isValid)
                return;

            RequestProjection(requests, data, projection, flags, isFeedback);
            const uint pixelLevel = projection.m_level;
            const Shadows::LevelBlend blend =
                Shadows::GetLevelBlend(GetPixelLevel(data, worldPosition), pixelLevel, data.m_levelCount);
            if (blend.m_coarserWeight <= 0.0f)
                return;

            projection.m_level = pixelLevel + 1;
            projection.m_texel = ProjectTexel(data, projection.m_level, worldPosition, projection.m_depth);
            RequestProjection(requests, data, projection, flags, isFeedback);
        }


        void RequestPages(RWStructuredBuffer<uint> pageTable, const ShadowData data, const float3 worldPosition,
                          const uint extraBias = 0)
        {
            const uint flags = kShadowPageRequested | (extraBias != 0 ? kShadowPageCoarse : 0);
            RequestLevels(pageTable, data, Project(data, worldPosition, extraBias), worldPosition, flags, false);
        }


        //! The level that the lookups of a position read.
        struct LevelSelection
        {
            uint m_index;
            //! Continuous level of the camera pixel at the position.
            float m_pixelLevel;
            bool m_isBacked;
        };


        //! The level that Project() selects for the position, or the next coarser one whose page under the position is backed.
        //! Pages are requested for this position, so the selection must not use one that is offset from it.
        LevelSelection SelectBackedLevel(const ShadowBinding binding, const ShadowData data, const float3 worldPosition)
        {
            LevelSelection result = (LevelSelection)0;
            Projection center = Project(data, worldPosition);
            if (!center.m_isValid)
                return result;

            if (binding.m_feedback.IsValid())
                RequestLevels(binding.m_feedback.Get(), data, center, worldPosition, kShadowPageRequested, true);

            result.m_pixelLevel = GetPixelLevel(data, worldPosition);
            const uint firstLevel = center.m_level;
            for (uint index = firstLevel; index < data.m_levelCount && !result.m_isBacked; ++index)
            {
                const DirectionalShadowLevel level = data.m_levels.LoadElement(index);
                result.m_index = index;
                if (index != firstLevel)
                    center.m_texel = ProjectTexel(level, worldPosition, center.m_depth);

                const bool isInside = all(center.m_texel >= 2.0f) && all(center.m_texel <= kShadowVirtualSize - 2.0f);
                if (!isInside)
                    continue;

                const uint entryIndex = Shadows::GetPageIndex(index, level.m_pageOrigin, uint2(center.m_texel));
                result.m_isBacked = Shadows::IsBacked(binding.m_pageTable.Load(entryIndex));
            }

            return result;
        }


        //! Shadow rays from one receiver in one clip level for Shadows::Trace(). Levels are orthographic, so rays move
        //! laterally in proportion to their distance t along the light, which is their parameter.
        struct DirectionalRays
        {
            ShadowBinding m_binding;
            //! Start of the rays in texels of the level, and the world texel of the first texel of the level.
            float2 m_texel;
            int2 m_worldTexelBase;
            float m_depth;
            float m_depthPerUnit;
            float m_texelSize;
            uint m_level;
            //! Lateral offset in texels per unit of distance of a ray towards the edge of the directional light, and of the
            //! current ray.
            float m_coneTexels;
            float2 m_lateral;

            void BeginRay(const float2 diskOffset)
            {
                m_lateral = diskOffset * m_coneTexels;
            }


            float GetParameter(const float samplePosition)
            {
                return samplePosition;
            }


            //! Height above the ray start of the surface under the ray at distance t, negative outside the level.
            float LoadSurfaceHeight(const float t)
            {
                const float2 texel = m_texel + m_lateral * t;
                const bool isOutside = any(texel < 0.0f) || any(texel >= float(kShadowVirtualSize));
                const int2 worldTexel = int2(floor(texel)) + m_worldTexelBase;
                const uint entry = m_binding.m_pageTable.LoadNonUniform(Shadows::GetEntryIndex(m_level, worldTexel >> 7));
                const uint2 pageTexel = uint2(worldTexel & int(kShadowPageSize - 1));
                const float depth = asfloat(Shadows::LoadTexelBits(m_binding, entry, pageTexel));

                // Reverse Z: the surface is closer to the light when its depth is larger.
                return isOutside ? -1.0f : (depth - m_depth) / m_depthPerUnit;
            }


            Shadows::SurfaceTest Test(const float t)
            {
                const float height = LoadSurfaceHeight(t);
                Shadows::SurfaceTest test;
                test.m_gap = height - t;
                test.m_tolerance = m_texelSize;
                test.m_crossing = height;
                return test;
            }
        };


        //! Fraction of the directional light visible from the receiver; see Shadows::Trace(). The receiver may be offset along
        //! the light from the position that selected the level, which keeps its level.
        float TraceLevels(const ShadowBinding binding, const ShadowData data, const LevelSelection selection,
                          const float3 receiverPosition, const float3 normal, const float2 noise)
        {
            const uint levelIndex =
                Shadows::SelectBlendedLevel(selection.m_pixelLevel, selection.m_index, data.m_levelCount, noise.x);

            // Offset along the normal and the light by a few texels of the level to avoid self-shadowing.
            const DirectionalShadowLevel level = data.m_levels.LoadElement(levelIndex);
            const float texelSize = level.m_texelSize;
            const float tangent = data.m_penumbraPerDistance;

            DirectionalRays rays;
            rays.m_binding = binding;
            rays.m_texel = ProjectTexel(level, receiverPosition + normal * (2.0f * texelSize), rays.m_depth);
            rays.m_depth += texelSize * data.m_depthPerUnit;
            rays.m_depthPerUnit = data.m_depthPerUnit;
            rays.m_worldTexelBase = int2(level.m_pageOrigin.x, -level.m_pageOrigin.y) * int(kShadowPageSize);
            rays.m_texelSize = texelSize;
            rays.m_level = levelIndex;
            rays.m_coneTexels = tangent / texelSize;
            rays.m_lateral = 0.0f;

            // Rays end where their cone reaches the kernel radius.
            const float kernelRadius = Shadows::GetTraceKernelRadius(
                GetKernelRadius(data), data.m_level0TexelSize, selection.m_pixelLevel, selection.m_index);
            const float lastDistance = tangent > 0.0f ? kernelRadius / tangent : 0.0f;
            const Shadows::Schedule schedule = Shadows::CreateSchedule(data, lastDistance, texelSize, lastDistance);
            return Shadows::Trace(rays, schedule, noise);
        }


        //! Fraction of the directional light visible from the position; 1 without shadow data or outside the clip levels. pixel
        //! seeds the noise of the rays.
        float SampleVisibility(const ShadowBinding binding, const float3 worldPosition, const float3 normal, const float2 pixel)
        {
            if (!binding.m_data.IsValid())
                return 1.0f;

            const ShadowData data = WaveUniformShadowData(binding.m_data.Load());
            const LevelSelection selection = SelectBackedLevel(binding, data, worldPosition);
            if (!selection.m_isBacked)
                return 1.0f;

            return TraceLevels(binding, data, selection, worldPosition, normal, Shadows::GetNoise(pixel, data.m_frameIndex, 0));
        }


        //! SampleVisibility for a surface in the camera depth. Shadow casters are drawn at LODs selected for the resolution of
        //! their shadow pages, so close to a surface they differ from the triangles the camera sees. A short ray through the
        //! camera depth finds the occluders within a few shadow texels of the surface, and the shadow rays start where it
        //! ends. The ray length follows the continuous level of the surface, so it does not jump between levels.
        float SampleVisibility(const ShadowBinding binding, const ScreenTrace::Context trace, const float3 worldPosition,
                               const float3 normal, const float3 directionToLight, const float2 pixel)
        {
            if (!binding.m_data.IsValid())
                return 1.0f;

            const ShadowData data = WaveUniformShadowData(binding.m_data.Load());
            const LevelSelection selection = SelectBackedLevel(binding, data, worldPosition);
            if (!selection.m_isBacked)
                return 1.0f;

            float3 lookupPosition = worldPosition;
            const bool isEnabled = trace.m_isValid && data.m_screenTraceTexels > 0.0f && data.m_isOrthographicCamera == 0;
            if (isEnabled && dot(normal, directionToLight) > 0.0f)
            {
                const float pixelSize = GetCameraPixelSize(data, worldPosition);
                const float texelSize =
                    Shadows::GetContinuousTexelSize(data.m_level0TexelSize, selection.m_pixelLevel, selection.m_index);
                const float rayLength = texelSize * data.m_screenTraceTexels;
                if (ScreenTrace::IsOccluded(trace, worldPosition + normal * pixelSize, directionToLight, rayLength, pixelSize, 8))
                    return 0.0f;

                lookupPosition += directionToLight * rayLength;
            }

            const float2 noise = Shadows::GetNoise(pixel, data.m_frameIndex, 0);
            return TraceLevels(binding, data, selection, lookupPosition, normal, noise);
        }


        //! SampleVisibility for a surface in the camera depth of a view with a screen space shadow, which replaces the ray:
        //! screenVisibility is its value at the pixel of the surface. The pass sees the occluders within a fixed number of
        //! pixels towards the light, so the shadow rays start no farther from the surface than those pixels reach.
        float SampleVisibility(const ShadowBinding binding, const float screenVisibility, const float3 worldPosition,
                               const float3 normal, const float3 directionToLight, const float2 pixel)
        {
            if (!binding.m_data.IsValid())
                return 1.0f;

            const ShadowData data = WaveUniformShadowData(binding.m_data.Load());
            const LevelSelection selection = SelectBackedLevel(binding, data, worldPosition);
            if (!selection.m_isBacked)
                return screenVisibility;

            float3 lookupPosition = worldPosition;
            if (dot(normal, directionToLight) > 0.0f)
            {
                // A pixel step towards the light spans at least the world size of a pixel at the surface.
                const float pixelSize = GetCameraPixelSize(data, worldPosition);
                const float coveredLength = pixelSize * float(kScreenShadowSampleCount - kScreenShadowFadeSamples);
                const float texelSize =
                    Shadows::GetContinuousTexelSize(data.m_level0TexelSize, selection.m_pixelLevel, selection.m_index);
                lookupPosition += directionToLight * min(texelSize * data.m_screenTraceTexels, coveredLength);
            }

            const float2 noise = Shadows::GetNoise(pixel, data.m_frameIndex, 0);
            return min(screenVisibility, TraceLevels(binding, data, selection, lookupPosition, normal, noise));
        }
    } // namespace Directional
} // namespace Shadows
