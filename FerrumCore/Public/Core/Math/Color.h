#pragma once
#include <Core/Math/Vector4.h>

namespace FE
{
    //! @brief A linear RGBA color with floating-point components.
    struct Color4F final
    {
        union
        {
            __m128 m_simdVector;
            float m_values[4];
            struct
            {
                float r, g, b, a;
            };
        };

        FE_RTTI_Reflect("2C29543C-5DBB-4BE8-AFAA-1850CC9101BD");

        //! @brief Write the value to a serialization context.
        static Serialization::ResultCode Serialize(Serialization::SerializationContext& context, const Color4F& value);

        //! @brief Read the value from a serialization context.
        static Serialization::ResultCode Deserialize(Serialization::DeserializationContext& context, Color4F& value);

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F() = default;

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F(ForceInitType)
            : m_simdVector(_mm_setzero_ps())
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F(const float value)
            : m_simdVector(_mm_set1_ps(value))
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F(const __m128 vec)
            : m_simdVector(vec)
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F(const Vector4 vec)
            : m_simdVector(vec.m_simdVector)
        {
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F(const float r, const float g, const float b, const float a)
            : m_simdVector(_mm_setr_ps(r, g, b, a))
        {
        }

        //! @brief Get the pointer to the components.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float* FE_VECTORCALL Data()
        {
            return m_values;
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE const float* FE_VECTORCALL Data() const
        {
            return m_values;
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE explicit operator Vector4() const
        {
            return Vector4{ m_simdVector };
        }

        //! @brief Load the components from memory.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Color4F FE_VECTORCALL LoadUnaligned(const float* values)
        {
            return Color4F{ _mm_loadu_ps(values) };
        }

        //! @brief Load the components from memory aligned by 16 bytes.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Color4F FE_VECTORCALL LoadAligned(const float* values)
        {
            FE_AssertDebug((reinterpret_cast<uintptr_t>(values) & 15) == 0);
            return Color4F{ _mm_load_ps(values) };
        }

        //! @brief Create a color from components in the range from 0 to 255.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Color4F FE_VECTORCALL FromBytes(const uint8_t r, const uint8_t g,
                                                                                     const uint8_t b, const uint8_t a)
        {
            const __m128i intVector = _mm_setr_epi32(r, g, b, a);
            const __m128 floatVector = _mm_cvtepi32_ps(intVector);
            return Color4F{ _mm_mul_ps(floatVector, _mm_set1_ps(1.0f / 255.0f)) };
        }

        //! @brief The inverse of FromBytes: channels clamped to [0, 1], rounded to bytes and packed with red in the lowest byte.
        [[nodiscard]] FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL ToBytes() const
        {
            const __m128 clamped = _mm_min_ps(_mm_max_ps(m_simdVector, _mm_setzero_ps()), _mm_set1_ps(1.0f));
            const __m128i bytes = _mm_cvtps_epi32(_mm_mul_ps(clamped, _mm_set1_ps(255.0f)));
            const __m128i words = _mm_packus_epi32(bytes, bytes);
            return static_cast<uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(words, words)));
        }

        static const Color4F kZero;
    };

    inline const Color4F Color4F::kZero{ kForceInit };


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F FE_VECTORCALL operator+(const Color4F lhs, const Color4F rhs)
    {
        return Color4F{ _mm_add_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F FE_VECTORCALL operator-(const Color4F lhs, const Color4F rhs)
    {
        return Color4F{ _mm_sub_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F FE_VECTORCALL operator*(const Color4F lhs, const Color4F rhs)
    {
        return Color4F{ _mm_mul_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F FE_VECTORCALL operator/(const Color4F lhs, const Color4F rhs)
    {
        return Color4F{ _mm_div_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F FE_VECTORCALL operator*(const Color4F lhs, const float rhs)
    {
        return Color4F{ _mm_mul_ps(lhs.m_simdVector, _mm_set1_ps(rhs)) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F FE_VECTORCALL operator/(const Color4F lhs, const float rhs)
    {
        return Color4F{ _mm_div_ps(lhs.m_simdVector, _mm_set1_ps(rhs)) };
    }


    namespace Math
    {
        //! @brief Limit every component to the range [min, max].
        template<>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F FE_VECTORCALL Clamp<Color4F>(const Color4F vec, const Color4F min,
                                                                                   const Color4F max)
        {
            return Color4F{ _mm_max_ps(min.m_simdVector, _mm_min_ps(vec.m_simdVector, max.m_simdVector)) };
        }


        //! @brief Limit every component to the range [0, 1].
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Color4F FE_VECTORCALL Saturate(const Color4F vec)
        {
            return Color4F{ _mm_max_ps(_mm_setzero_ps(), _mm_min_ps(vec.m_simdVector, _mm_set1_ps(1.0f))) };
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpEqualMask(const Color4F lhs, const Color4F rhs)
        {
            return _mm_movemask_ps(_mm_cmpeq_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is not equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpNotEqualMask(const Color4F lhs, const Color4F rhs)
        {
            return _mm_movemask_ps(_mm_cmpneq_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is less than the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpLessMask(const Color4F lhs, const Color4F rhs)
        {
            return _mm_movemask_ps(_mm_cmplt_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is greater than the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpGreaterMask(const Color4F lhs, const Color4F rhs)
        {
            return _mm_movemask_ps(_mm_cmpgt_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is less than or equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpLessEqualMask(const Color4F lhs, const Color4F rhs)
        {
            return _mm_movemask_ps(_mm_cmple_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is greater than or equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpGreaterEqualMask(const Color4F lhs, const Color4F rhs)
        {
            return _mm_movemask_ps(_mm_cmpge_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Check if the difference between the components of two values is within an absolute epsilon.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL CmpEqual(const Color4F lhs, const Color4F rhs,
                                                                          const float epsilon = Constants::kEpsilon)
        {
            using namespace Simd::SSE;
            const __m128 distance = _mm_and_ps(_mm_sub_ps(lhs.m_simdVector, rhs.m_simdVector), Masks::kSignInverseXYZW);
            const uint32_t mask = _mm_movemask_ps(_mm_cmpgt_ps(distance, _mm_set1_ps(epsilon)));
            return mask == 0;
        }
    } // namespace Math


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL operator==(const Color4F lhs, const Color4F rhs)
    {
        return Math::CmpNotEqualMask(lhs, rhs) == 0;
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL operator!=(const Color4F lhs, const Color4F rhs)
    {
        return Math::CmpNotEqualMask(lhs, rhs) != 0;
    }
} // namespace FE
