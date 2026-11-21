#pragma once
#include <Shaders/Shadows/ShadowPages.hlsli>

namespace Shadows
{
    //! Kernel radius of the shadow rays in texels; see Settings::m_maxKernelRadius.
    float GetKernelTexels(const float kernelRadius, const float texelSize)
    {
        return min(kernelRadius / texelSize, float(kShadowMaxKernelTexels));
    }


    //! Kernel radius in world units, capped at kShadowMaxKernelTexels texels of the continuous pixel level rather than of
    //! the level that is read, so that it does not jump where receivers switch levels.
    float GetTraceKernelRadius(const float kernelRadius, const float firstTexelSize, const float pixelLevel, const uint level)
    {
        const float texelSize = firstTexelSize * exp2(clamp(pixelLevel, 0.0f, float(level)));
        return min(kernelRadius, float(kShadowMaxKernelTexels) * texelSize);
    }


    //! Per pixel noise in [0, 1) that changes every frame, so that temporal filtering averages the rays: interleaved
    //! gradient noise, from Jimenez, "Next Generation Post Processing in Call of Duty: Advanced Warfare". The seed
    //! decorrelates the lights of a pixel.
    float2 GetNoise(const float2 pixel, const uint frameIndex, const uint seed)
    {
        const float2 position = floor(pixel) + float((frameIndex + seed * 7) % 64) * 5.588238f;
        const float2 magic = float2(0.06711056f, 0.00583715f);
        const float first = frac(52.9829189f * frac(dot(position, magic)));
        const float second = frac(52.9829189f * frac(dot(position.yx + 17.0f, magic)));
        return float2(first, second);
    }


    //! Point of the unit disk towards which a ray leaves the receiver: stratified in area, and rotated by the noise.
    float2 GetDiskOffset(const uint ray, const uint rayCount, const float2 noise)
    {
        const float radius = sqrt((float(ray) + noise.y) / float(rayCount));
        const float angle = (float(ray) * 0.618034f + noise.x) * 6.2831853f;
        float sine;
        float cosine;
        sincos(angle, sine, cosine);
        return float2(cosine, sine) * radius;
    }


    //! The rays of one receiver. Rays are parametrized by p, which the rays map from a sample position that is linear in
    //! the texels that they cross.
    struct Schedule
    {
        uint m_rayCount;
        uint m_sampleCount;
        //! Sample position of the end of the rays.
        float m_lastSample;
        //! Parameters of one texel from the receiver and of the end of the rays.
        float m_firstParameter;
        float m_lastParameter;
        //! Without a cone every ray is the same, and one sample at the receiver tests the surface towards the light.
        bool m_hasCone;
    };


    Schedule CreateSchedule(const ShadowData data, const float lastSample, const float firstParameter,
                            const float lastParameter)
    {
        Schedule schedule;
        schedule.m_hasCone = lastParameter > firstParameter;
        schedule.m_rayCount = schedule.m_hasCone ? data.m_rayCount : 1;
        schedule.m_sampleCount = schedule.m_hasCone ? data.m_raySampleCount : 1;
        schedule.m_lastSample = lastSample;
        schedule.m_firstParameter = firstParameter;
        schedule.m_lastParameter = lastParameter;
        return schedule;
    }


    //! The shadow map along a ray at one parameter.
    struct SurfaceTest
    {
        //! How far the ray is behind the surface; the ray is blocked when this is at least -m_tolerance.
        float m_gap;
        float m_tolerance;
        //! Parameter at which the ray reaches the depth of the surface.
        float m_crossing;
    };


    //! Fraction of the rays that reach the light. TRays provides:
    //! - void BeginRay(float2 diskOffset): selects the ray towards a point of the light disk;
    //! - float GetParameter(float samplePosition): maps a sample position to the parameter of the ray;
    //! - SurfaceTest Test(float parameter): tests the shadow map at the parameter of the ray.
    template<typename TRays>
    float Trace(TRays rays, const Schedule schedule, const float2 noise)
    {
        const float firstParameter = schedule.m_firstParameter;
        uint visibleRays = 0;
        [loop] for (uint ray = 0; ray < schedule.m_rayCount; ++ray)
        {
            rays.BeginRay(GetDiskOffset(ray, schedule.m_rayCount, noise));
            const float jitter = frac(noise.x + noise.y + float(ray) * 0.7548777f);
            bool isOccluded = false;
            float previousSample = firstParameter;
            [loop] for (uint sampleIndex = 0; sampleIndex < schedule.m_sampleCount && !isOccluded; ++sampleIndex)
            {
                // Samples are spaced quadratically: dense near the receiver, and at most two even steps apart at the end.
                const float position = (float(sampleIndex) + jitter) / float(schedule.m_sampleCount);
                const float samplePosition = schedule.m_lastSample * position * position;
                const float parameter = schedule.m_hasCone ? rays.GetParameter(samplePosition) : 0.0f;

                // Find where the ray reaches the surface: start at the depth of the surface under the sample, then refine
                // with secant steps. Surfaces before the previous sample were already tested there.
                const SurfaceTest start = rays.Test(parameter);
                float previous = parameter;
                float previousGap = start.m_gap;
                float crossing = min(start.m_crossing, schedule.m_lastParameter);
                const uint stepCount = start.m_crossing > previousSample ? kShadowCrossingSteps : 0;
                previousSample = max(parameter, firstParameter);
                [loop] for (uint step = 0; step < stepCount && (step == 0 || crossing > firstParameter) && !isOccluded; ++step)
                {
                    const SurfaceTest test = rays.Test(crossing);
                    isOccluded = test.m_gap >= -test.m_tolerance;

                    const float delta = crossing - previous;
                    const bool hasSecant = delta != 0.0f && test.m_gap != previousGap;
                    const float next = hasSecant ? crossing - test.m_gap * delta / (test.m_gap - previousGap) : test.m_crossing;
                    previous = crossing;
                    previousGap = test.m_gap;
                    crossing = min(next, schedule.m_lastParameter);
                }
            }

            visibleRays += isOccluded ? 0 : 1;
        }

        return float(visibleRays) / float(schedule.m_rayCount);
    }
} // namespace Shadows
