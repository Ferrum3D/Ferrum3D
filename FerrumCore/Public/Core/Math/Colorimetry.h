#pragma once
#include <Core/Math/Vector3.h>

namespace FE::Math
{
    inline constexpr float kMinBlackbodyTemperature = 1000.0f;
    inline constexpr float kMaxBlackbodyTemperature = 40000.0f;


    //! @brief CIE 1931 2-degree color matching functions at a wavelength in nanometers.
    [[nodiscard]] Vector3 CieMatchingFunctions(float wavelength);

    //! @brief Convert CIE XYZ to linear Rec. 709 RGB with a D65 white point; colors outside the gamut lose negative channels.
    [[nodiscard]] Vector3 XyzToLinearRgb(Vector3 xyz);

    //! @brief Linear Rec. 709 color of a black body at a temperature in kelvin, scaled to a luminance of one.
    //!
    //! Interpolates a table of Planck's law integrated over the visible spectrum, built on first use, so it is cheap enough
    //! to call every frame. Temperatures are clamped to [kMinBlackbodyTemperature, kMaxBlackbodyTemperature].
    [[nodiscard]] Vector3 BlackbodyLinearColor(float kelvin);

    //! @brief Encode a linear color channel in [0, 1] with the sRGB transfer function.
    [[nodiscard]] float LinearToSrgb(float value);
} // namespace FE::Math
