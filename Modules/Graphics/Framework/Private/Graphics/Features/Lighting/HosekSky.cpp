#include <Graphics/Features/Lighting/HosekSky.h>

#include <ArHosekSkyModel.h>
#include <Core/Math/Colorimetry.h>
#include <cmath>

namespace FE::Graphics
{
    namespace
    {
        constexpr double kPi = 3.141592653589793;
        constexpr float kPhotometricScale = 683.0f / 120000.0f;

        Vector3 ComputeSunIlluminance(ArHosekSkyModelState* state, const Vector3 sunDirection)
        {
            const Vector3 reference = sunDirection.y < 0.99f ? Vector3(0, 1, 0) : Vector3(0, 0, 1);
            const Vector3 tangent = Math::Normalize(Math::Cross(sunDirection, reference));
            const Vector3 bitangent = Math::Cross(sunDirection, tangent);
            const double cosineRadius = std::cos(state->solar_radius);
            Vector3 matchingFunctions[73];
            for (uint32_t sample = 0; sample <= 72; ++sample)
                matchingFunctions[sample] = Math::CieMatchingFunctions(static_cast<float>(360 + 5 * sample));

            auto xyz = Vector3::kZero;

            // Integrate the physical solar disc, independently of the authored display radius.
            for (uint32_t ring = 0; ring < 8; ++ring)
            {
                const double cosine = 1 - (1 - cosineRadius) * (ring + 0.5) / 8;
                const double sine = std::sqrt(1 - cosine * cosine);
                const double gamma = std::acos(cosine);
                for (uint32_t sector = 0; sector < 8; ++sector)
                {
                    const double phi = 2 * kPi * (sector + 0.5) / 8;
                    const Vector3 direction = sunDirection * static_cast<float>(cosine)
                        + tangent * static_cast<float>(sine * std::cos(phi))
                        + bitangent * static_cast<float>(sine * std::sin(phi));
                    if (direction.y <= 0)
                        continue;

                    const double theta = std::acos(Math::Clamp(static_cast<double>(direction.y), 0.0, 1.0));
                    for (uint32_t sample = 0; sample <= 72; ++sample)
                    {
                        const double wavelength = 360 + 5 * sample;
                        // The public solar function includes sky radiance; remove it to avoid double counting.
                        const double solar = arhosekskymodel_solar_radiance(state, theta, gamma, wavelength)
                            - arhosekskymodel_radiance(state, theta, gamma, wavelength);
                        const double weight = sample == 0 || sample == 72 ? 2.5 : 5.0;
                        xyz = xyz + matchingFunctions[sample] * static_cast<float>(Math::Max(solar, 0.0) * weight * cosine);
                    }
                }
            }

            const float solidAnglePerSample = static_cast<float>(2 * kPi * (1 - cosineRadius) / 64);
            return Math::XyzToLinearRgb(xyz * (solidAnglePerSample * kPhotometricScale));
        }


        Vector3 ComputeGroundRadiance(ArHosekSkyModelState* const* states, const Vector3 sunDirection,
                                      const Vector3 sunIlluminance, const Vector3 albedo)
        {
            Vector3 irradiance(0);
            for (uint32_t ring = 0; ring < 16; ++ring)
            {
                const double cosine = (ring + 0.5) / 16;
                const double sine = std::sqrt(1 - cosine * cosine);
                const double theta = std::acos(cosine);
                for (uint32_t sector = 0; sector < 32; ++sector)
                {
                    const double phi = 2 * kPi * (sector + 0.5) / 32;
                    const Vector3 direction(static_cast<float>(sine * std::cos(phi)),
                                            static_cast<float>(cosine),
                                            static_cast<float>(sine * std::sin(phi)));
                    const double gamma =
                        std::acos(Math::Clamp(static_cast<double>(Math::Dot(direction, sunDirection)), -1.0, 1.0));
                    for (uint32_t channel = 0; channel < 3; ++channel)
                    {
                        const double radiance = arhosek_tristim_skymodel_radiance(states[channel], theta, gamma, channel);
                        irradiance.m_values[channel] += static_cast<float>(Math::Max(radiance, 0.0) * cosine);
                    }
                }
            }

            irradiance = irradiance * (static_cast<float>(2 * kPi / (16 * 32)) * kPhotometricScale);
            irradiance = irradiance + sunIlluminance * sunDirection.y;
            return irradiance * albedo / static_cast<float>(kPi);
        }
    } // namespace


    void PrecomputeHosekSky(const SkyAtmosphereParameters& parameters, const Vector3 sunDirection, GlobalLightingData& data)
    {
        if (sunDirection.y < 0)
            return;

        const double elevation = std::asin(Math::Clamp(static_cast<double>(sunDirection.y), 0.0, 1.0));
        ArHosekSkyModelState* states[3]{};
        for (uint32_t channel = 0; channel < 3; ++channel)
        {
            states[channel] = arhosek_rgb_skymodelstate_alloc_init(parameters.m_turbidity,
                                                                   parameters.m_groundAlbedo.m_values[channel],
                                                                   elevation);
            data.m_skyRadiance.m_values[channel] = static_cast<float>(states[channel]->radiances[channel]) * kPhotometricScale;
            for (uint32_t coefficient = 0; coefficient < 9; ++coefficient)
            {
                data.m_skyCoefficients[coefficient].m_values[channel] =
                    static_cast<float>(states[channel]->configs[channel][coefficient]);
            }
        }

        ArHosekSkyModelState* solar = arhosekskymodelstate_alloc_init(elevation, parameters.m_turbidity, 0);
        const Vector3 sunIlluminance = ComputeSunIlluminance(solar, sunDirection);
        data.m_directionalIlluminance = PackedVector4F(Vector4(sunIlluminance, 0));
        data.m_groundRadiance = PackedVector4F(
            Vector4(ComputeGroundRadiance(states, sunDirection, sunIlluminance, Vector3(parameters.m_groundAlbedo)), 0));
        arhosekskymodelstate_free(solar);
        for (ArHosekSkyModelState* state : states)
            arhosekskymodelstate_free(state);
    }
} // namespace FE::Graphics
