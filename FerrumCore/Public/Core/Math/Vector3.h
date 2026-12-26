#pragma once
#include <Core/Base/BaseMath.h>
#include <Core/Logging/Trace.h>
#include <Core/SIMD/Utils.h>

namespace FE
{
    //! @brief 3-dimensional vector.
    struct Vector3 final
    {
        union
        {
            __m128 m_simdVector;
            float m_values[3];
            struct
            {
                float x, y, z;
            };
        };

        FE_RTTI_Reflect("BF823B0D-6723-41C1-9A90-DA7AEEA6BD6D");

        //! @brief Write the value to a serialization context.
        static Serialization::ResultCode Serialize(Serialization::SerializationContext& context, const Vector3& value);

        //! @brief Read the value from a serialization context.
        static Serialization::ResultCode Deserialize(Serialization::DeserializationContext& context, Vector3& value);

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3() = default;

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3(ForceInitType)
            : m_simdVector(_mm_setzero_ps())
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3(float value)
            : m_simdVector(_mm_set1_ps(value))
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3(__m128 vec)
            : m_simdVector(vec)
        {
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3(float x, float y, float z)
            : m_simdVector(_mm_setr_ps(x, y, z, 0.0f))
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

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float operator[](const uint32_t index) const
        {
            return m_values[index];
        }

        //! @brief Load the components from memory.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL LoadUnaligned(const float* values)
        {
            return Vector3{ _mm_loadu_ps(values) };
        }

        //! @brief Load the components from aligned memory.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL LoadAligned(const float* values)
        {
            FE_AssertDebug((reinterpret_cast<uintptr_t>(values) & 15) == 0);
            return Vector3{ _mm_load_ps(values) };
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL LoadUnaligned(const double* values)
        {
            const __m256d doubles = _mm256_loadu_pd(values);
            return Vector3{ _mm256_cvtpd_ps(doubles) };
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL LoadAligned(const double* values)
        {
            FE_AssertDebug((reinterpret_cast<uintptr_t>(values) & 31) == 0);
            const __m256d doubles = _mm256_load_pd(values);
            return Vector3{ _mm256_cvtpd_ps(doubles) };
        }

        //! @brief Get the unit vector of the X axis.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL AxisX(const float length = 1.0f)
        {
            return Vector3{ _mm_blend_ps(_mm_setzero_ps(), _mm_set_ss(length), 0b111) };
        }

        //! @brief Get the unit vector of the Y axis.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL AxisY(const float length = 1.0f)
        {
            return Vector3{ _mm_insert_ps(_mm_set_ss(length), _mm_set_ss(length), 0x1d) };
        }

        //! @brief Get the unit vector of the Z axis.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL AxisZ(const float length = 1.0f)
        {
            return Vector3{ _mm_insert_ps(_mm_set_ss(length), _mm_set_ss(length), 0x2b) };
        }

        //! @brief Get the forward direction of the world, (0, 0, 1).
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL WorldForward()
        {
            return Vector3{ 0.0f, 0.0f, 1.0f };
        }

        //! @brief Get the up direction of the world, (0, 1, 0).
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL WorldUp()
        {
            return Vector3{ 0.0f, 1.0f, 0.0f };
        }

        //! @brief Get the right direction of the world, (1, 0, 0).
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector3 FE_VECTORCALL WorldRight()
        {
            return Vector3{ 1.0f, 0.0f, 0.0f };
        }

        static const Vector3 kZero;
    };

    inline const Vector3 Vector3::kZero{ kForceInit };


    //! @brief A Vector3 without SIMD padding and alignment, for storage and GPU buffers.
    struct PackedVector3F final
    {
        union
        {
            float m_values[3];
            struct
            {
                float x, y, z;
            };
        };

        FE_RTTI_Reflect("0C3E32A0-EFCC-45DB-8A4B-B4C4EFED2B0D");

        //! @brief Write the value to a serialization context.
        static Serialization::ResultCode Serialize(Serialization::SerializationContext& context, const PackedVector3F& value);

        //! @brief Read the value from a serialization context.
        static Serialization::ResultCode Deserialize(Serialization::DeserializationContext& context, PackedVector3F& value);

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE PackedVector3F() = default;

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE PackedVector3F(const float x, const float y, const float z)
            : x(x)
            , y(y)
            , z(z)
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE PackedVector3F(const Vector3 value)
            : x(value.x)
            , y(value.y)
            , z(value.z)
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE operator Vector3() const
        {
            return { x, y, z };
        }
    };

    static_assert(sizeof(PackedVector3F) == 3 * sizeof(float));


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL operator+(const Vector3 lhs, const Vector3 rhs)
    {
        return Vector3{ _mm_add_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL operator-(const Vector3 lhs, const Vector3 rhs)
    {
        return Vector3{ _mm_sub_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL operator-(const Vector3 vec)
    {
        return Vector3{ _mm_xor_ps(vec.m_simdVector, Simd::SSE::Masks::kSignXYZ) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL operator*(const Vector3 lhs, const Vector3 rhs)
    {
        return Vector3{ _mm_mul_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL operator/(const Vector3 lhs, const Vector3 rhs)
    {
        return Vector3{ _mm_div_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL operator*(const Vector3 lhs, const float rhs)
    {
        return Vector3{ _mm_mul_ps(lhs.m_simdVector, _mm_set1_ps(rhs)) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL operator/(const Vector3 lhs, const float rhs)
    {
        return Vector3{ _mm_div_ps(lhs.m_simdVector, _mm_set1_ps(rhs)) };
    }


    namespace Math
    {
        //! Select rhs components where mask bits are set (bit 0 is x); otherwise select lhs.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Blend(const Vector3 lhs, const Vector3 rhs,
                                                                          const uint32_t mask)
        {
            return Vector3{ Simd::SSE::Blend(lhs.m_simdVector, rhs.m_simdVector, mask) };
        }


        namespace Internal
        {
            FE_FORCE_INLINE FE_NO_SECURITY_COOKIE __m128 FE_VECTORCALL Dot3Impl(const __m128 lhs, const __m128 rhs)
            {
                const __m128 mul = _mm_mul_ps(lhs, rhs);
                const __m128 sum = _mm_add_ps(mul, _mm_shuffle_ps(mul, mul, _MM_SHUFFLE(1, 1, 1, 1)));
                return _mm_add_ps(sum, _mm_shuffle_ps(mul, mul, _MM_SHUFFLE(2, 2, 2, 2)));
            }
        } // namespace Internal


        //! @brief Calculate the dot product of two vectors.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL Dot(const Vector3 lhs, const Vector3 rhs)
        {
            return _mm_cvtss_f32(Internal::Dot3Impl(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Calculate the cross product of two vectors.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Cross(const Vector3 lhs, const Vector3 rhs)
        {
            const __m128 lyzx = _mm_shuffle_ps(lhs.m_simdVector, lhs.m_simdVector, _MM_SHUFFLE(3, 0, 2, 1));
            const __m128 ryzx = _mm_shuffle_ps(rhs.m_simdVector, rhs.m_simdVector, _MM_SHUFFLE(3, 0, 2, 1));
            const __m128 res = _mm_sub_ps(_mm_mul_ps(lhs.m_simdVector, ryzx), _mm_mul_ps(lyzx, rhs.m_simdVector));
            return Vector3{ _mm_shuffle_ps(res, res, _MM_SHUFFLE(3, 0, 2, 1)) };
        }


        //! @brief Get the absolute value of every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Abs(const Vector3 lhs)
        {
            return Vector3{ _mm_and_ps(lhs.m_simdVector, Simd::SSE::Masks::kSignInverseXYZ) };
        }


        //! @brief Get the lesser value of every component.
        template<>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Min<Vector3>(const Vector3 lhs, const Vector3 rhs)
        {
            return Vector3{ _mm_min_ps(lhs.m_simdVector, rhs.m_simdVector) };
        }


        //! @brief Get the greater value of every component.
        template<>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Max<Vector3>(const Vector3 lhs, const Vector3 rhs)
        {
            return Vector3{ _mm_max_ps(lhs.m_simdVector, rhs.m_simdVector) };
        }


        //! @brief Limit every component to the range [min, max].
        template<>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Clamp<Vector3>(const Vector3 vec, const Vector3 min,
                                                                                   const Vector3 max)
        {
            return Vector3{ _mm_max_ps(min.m_simdVector, _mm_min_ps(vec.m_simdVector, max.m_simdVector)) };
        }


        //! @brief Limit every component to the range [0, 1].
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Saturate(const Vector3 vec)
        {
            return Vector3{ _mm_min_ps(_mm_max_ps(vec.m_simdVector, _mm_set1_ps(0.0f)), _mm_set1_ps(1.0f)) };
        }


        //! @brief Round every component down to an integer.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Floor(const Vector3 vec)
        {
            return Vector3{ _mm_floor_ps(vec.m_simdVector) };
        }


        //! @brief Round every component up to an integer.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Ceil(const Vector3 vec)
        {
            return Vector3{ _mm_ceil_ps(vec.m_simdVector) };
        }


        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Round(const Vector3 vec)
        {
            return Vector3{ _mm_floor_ps(_mm_add_ps(vec.m_simdVector, _mm_set_ps1(0.5f))) };
        }


        //! @brief Calculate 1 / x for every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Reciprocal(const Vector3 vec)
        {
            return Vector3{ _mm_div_ps(_mm_set1_ps(1.0f), vec.m_simdVector) };
        }


        //! @brief Calculate a fast approximation of 1 / x for every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL ReciprocalEstimate(const Vector3 vec)
        {
            return Vector3{ _mm_rcp_ps(vec.m_simdVector) };
        }


        //! @brief Calculate the square root of every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Sqrt(const Vector3 vec)
        {
            return Vector3{ _mm_sqrt_ps(vec.m_simdVector) };
        }


        //! @brief Calculate 1 / sqrt(x) for every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL ReciprocalSqrt(const Vector3 vec)
        {
            return Vector3{ _mm_div_ps(_mm_set1_ps(1.0f), _mm_sqrt_ps(vec.m_simdVector)) };
        }


        //! @brief Calculate a fast approximation of 1 / sqrt(x) for every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL ReciprocalSqrtEstimate(const Vector3 vec)
        {
            return Vector3{ _mm_rsqrt_ps(vec.m_simdVector) };
        }


        //! @brief Get the squared length of a vector. Faster than Length, use it to compare lengths.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL LengthSquared(const Vector3 vec)
        {
            return _mm_cvtss_f32(Internal::Dot3Impl(vec.m_simdVector, vec.m_simdVector));
        }


        //! @brief Get the length of a vector.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL Length(const Vector3 vec)
        {
            return _mm_cvtss_f32(_mm_sqrt_ss(Internal::Dot3Impl(vec.m_simdVector, vec.m_simdVector)));
        }


        //! @brief Calculate 1 / length of a vector.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL ReciprocalLength(const Vector3 vec)
        {
            const __m128 lengthSq = Internal::Dot3Impl(vec.m_simdVector, vec.m_simdVector);
            return _mm_cvtss_f32(_mm_div_ss(_mm_set1_ps(1.0f), _mm_sqrt_ss(lengthSq)));
        }


        //! @brief Calculate a fast approximation of 1 / length of a vector.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL ReciprocalLengthEstimate(const Vector3 vec)
        {
            const __m128 lengthSq = Internal::Dot3Impl(vec.m_simdVector, vec.m_simdVector);
            return _mm_cvtss_f32(_mm_rsqrt_ss(lengthSq));
        }


        //! @brief Scale a vector to the length of 1. The vector must not be zero.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Normalize(const Vector3 vec)
        {
            const __m128 lengthSq = Internal::Dot3Impl(vec.m_simdVector, vec.m_simdVector);
            const __m128 broadcast = _mm_shuffle_ps(lengthSq, lengthSq, _MM_SHUFFLE(0, 0, 0, 0));
            return Vector3{ _mm_div_ps(vec.m_simdVector, _mm_sqrt_ps(broadcast)) };
        }


        //! @brief Scale a vector to the length of 1 using a fast approximation. The vector must not be zero.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL NormalizeEstimate(const Vector3 vec)
        {
            const __m128 lengthSq = Internal::Dot3Impl(vec.m_simdVector, vec.m_simdVector);
            const __m128 broadcast = _mm_shuffle_ps(lengthSq, lengthSq, _MM_SHUFFLE(0, 0, 0, 0));
            return Vector3{ _mm_mul_ps(vec.m_simdVector, _mm_rsqrt_ps(broadcast)) };
        }


        //! @brief Get the squared distance between two points.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL DistanceSquared(const Vector3 lhs, const Vector3 rhs)
        {
            return LengthSquared(lhs - rhs);
        }


        //! @brief Get the distance between two points.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL Distance(const Vector3 lhs, const Vector3 rhs)
        {
            return Length(lhs - rhs);
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpEqualMask(const Vector3 lhs, const Vector3 rhs)
        {
            return _mm_movemask_ps(_mm_cmpeq_ps(lhs.m_simdVector, rhs.m_simdVector)) & 0b111;
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is not equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpNotEqualMask(const Vector3 lhs, const Vector3 rhs)
        {
            return _mm_movemask_ps(_mm_cmpneq_ps(lhs.m_simdVector, rhs.m_simdVector)) & 0b111;
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is less than the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpLessMask(const Vector3 lhs, const Vector3 rhs)
        {
            return _mm_movemask_ps(_mm_cmplt_ps(lhs.m_simdVector, rhs.m_simdVector)) & 0b111;
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is greater than the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpGreaterMask(const Vector3 lhs, const Vector3 rhs)
        {
            return _mm_movemask_ps(_mm_cmpgt_ps(lhs.m_simdVector, rhs.m_simdVector)) & 0b111;
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is less than or equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpLessEqualMask(const Vector3 lhs, const Vector3 rhs)
        {
            return _mm_movemask_ps(_mm_cmple_ps(lhs.m_simdVector, rhs.m_simdVector)) & 0b111;
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is greater than or equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpGreaterEqualMask(const Vector3 lhs, const Vector3 rhs)
        {
            return _mm_movemask_ps(_mm_cmpge_ps(lhs.m_simdVector, rhs.m_simdVector)) & 0b111;
        }


        //! @brief Check if the difference between the components of two values is within an absolute epsilon.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL CmpEqual(const Vector3 lhs, const Vector3 rhs,
                                                                          const float epsilon = Constants::kEpsilon)
        {
            const __m128 distance = Abs(lhs - rhs).m_simdVector;
            const uint32_t mask = _mm_movemask_ps(_mm_cmpgt_ps(distance, _mm_set1_ps(epsilon)));
            return (mask & 0b111) == 0;
        }
    } // namespace Math


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL operator==(const Vector3 lhs, const Vector3 rhs)
    {
        return Math::CmpNotEqualMask(lhs, rhs) == 0;
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL operator!=(const Vector3 lhs, const Vector3 rhs)
    {
        return Math::CmpNotEqualMask(lhs, rhs) != 0;
    }
} // namespace FE
