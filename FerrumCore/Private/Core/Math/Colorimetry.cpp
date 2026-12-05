#include <Core/Math/Colorimetry.h>
#include <cmath>

namespace FE::Math
{
    namespace
    {
        // Mireds (1e6 / K) space perceptible color differences about evenly, so linear interpolation of a small table
        // stays within 0.4% of the integrated spectrum across the supported range.
        constexpr uint32_t kBlackbodySampleCount = 32;
        constexpr float kMinMired = 1e6f / kMaxBlackbodyTemperature;
        constexpr float kMaxMired = 1e6f / kMinBlackbodyTemperature;


        struct BlackbodyTable final
        {
            Vector3 m_colors[kBlackbodySampleCount];
        };


        float CieLobe(const float wavelength, const float center, const float leftScale, const float rightScale)
        {
            const float t = (wavelength - center) * (wavelength < center ? leftScale : rightScale);
            return std::exp(-0.5f * t * t);
        }


        //! Planck's law sampled every 5 nm over the visible range, scaled to a luminance of one.
        Vector3 IntegrateBlackbody(const float kelvin)
        {
            // The second radiation constant in micrometer-kelvins; micrometers keep every term well inside float range.
            constexpr float kSecondRadiationConstant = 14387.77f;

            Vector3 xyz = Vector3::kZero;
            for (uint32_t wavelength = 360; wavelength <= 830; wavelength += 5)
            {
                const float micrometers = static_cast<float>(wavelength) * 1e-3f;
                const float micrometers2 = micrometers * micrometers;
                const float exitance = std::expm1(kSecondRadiationConstant / (micrometers * kelvin));
                const float spectrum = 1.0f / (micrometers2 * micrometers2 * micrometers * exitance);
                xyz = xyz + CieMatchingFunctions(static_cast<float>(wavelength)) * spectrum;
            }

            const Vector3 rgb = XyzToLinearRgb(xyz);
            return rgb / (0.2126f * rgb.x + 0.7152f * rgb.y + 0.0722f * rgb.z);
        }


        const BlackbodyTable& GetBlackbodyTable()
        {
            static const BlackbodyTable table = [] {
                BlackbodyTable result;
                for (uint32_t index = 0; index < kBlackbodySampleCount; ++index)
                {
                    const float mired =
                        kMinMired + (kMaxMired - kMinMired) * static_cast<float>(index) / (kBlackbodySampleCount - 1);
                    result.m_colors[index] = IntegrateBlackbody(1e6f / mired);
                }

                return result;
            }();

            return table;
        }
    } // namespace


    Vector3 CieMatchingFunctions(const float wavelength)
    {
        // Wyman, Sloan and Shirley (2013), equation 4 and table 1:
        // https://jcgt.org/published/0002/02/01/paper.pdf
        const float x = 0.362f * CieLobe(wavelength, 442.0f, 0.0624f, 0.0374f)
            + 1.056f * CieLobe(wavelength, 599.8f, 0.0264f, 0.0323f) - 0.065f * CieLobe(wavelength, 501.1f, 0.0490f, 0.0382f);
        const float y =
            0.821f * CieLobe(wavelength, 568.8f, 0.0213f, 0.0247f) + 0.286f * CieLobe(wavelength, 530.9f, 0.0613f, 0.0322f);
        const float z =
            1.217f * CieLobe(wavelength, 437.0f, 0.0845f, 0.0278f) + 0.681f * CieLobe(wavelength, 459.0f, 0.0385f, 0.0725f);
        return Vector3(x, y, z);
    }


    Vector3 XyzToLinearRgb(const Vector3 xyz)
    {
        return Max(Vector3(3.2406f * xyz.x - 1.5372f * xyz.y - 0.4986f * xyz.z,
                           -0.9689f * xyz.x + 1.8758f * xyz.y + 0.0415f * xyz.z,
                           0.0557f * xyz.x - 0.2040f * xyz.y + 1.0570f * xyz.z),
                   Vector3(0));
    }


    Vector3 BlackbodyLinearColor(const float kelvin)
    {
        const BlackbodyTable& table = GetBlackbodyTable();
        const float mired = 1e6f / Clamp(kelvin, kMinBlackbodyTemperature, kMaxBlackbodyTemperature);
        const float position = (mired - kMinMired) / (kMaxMired - kMinMired) * (kBlackbodySampleCount - 1);
        const uint32_t index = Min(static_cast<uint32_t>(position), kBlackbodySampleCount - 2);

        // Both neighbors have a luminance of one, and luminance is linear, so the blend keeps it.
        const Vector3 left = table.m_colors[index];
        return left + (table.m_colors[index + 1] - left) * (position - static_cast<float>(index));
    }


    float LinearToSrgb(const float value)
    {
        if (value <= 0.0031308f)
            return value * 12.92f;

        return 1.055f * std::pow(value, 1.0f / 2.4f) - 0.055f;
    }
} // namespace FE::Math
