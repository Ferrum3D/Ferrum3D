#pragma once
#include <Core/Math/Vector4.h>

namespace FE
{
    //! @brief A quaternion that represents a rotation.
    //!
    //! `A * B` applies the rotation `B` first, unlike the matrix product.
    //!
    //! See @guide{programming-guide/core/math,Math}.
    struct Quaternion final
    {
        union
        {
            __m128 m_simdVector;
            float m_values[4];
            struct
            {
                float x, y, z, w;
            };
        };

        FE_RTTI_Reflect("E9A0D3B6-E043-47E6-8607-7B362CED077E");

        //! @brief Write the value to a serialization context.
        static Serialization::ResultCode Serialize(Serialization::SerializationContext& context, const Quaternion& value);

        //! @brief Read the value from a serialization context.
        static Serialization::ResultCode Deserialize(Serialization::DeserializationContext& context, Quaternion& value);

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion() = default;

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion(ForceInitType)
            : m_simdVector(_mm_setzero_ps())
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion(const __m128 vec)
            : m_simdVector(vec)
        {
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion(const Vector3 vec, const float w)
        {
            const __m128 t = _mm_shuffle_ps(_mm_set_ss(w), vec.m_simdVector, _MM_SHUFFLE(3, 2, 1, 0));
            m_simdVector = _mm_shuffle_ps(vec.m_simdVector, t, _MM_SHUFFLE(0, 2, 1, 0));
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion(const float x, const float y, const float z, const float w)
            : m_simdVector(_mm_setr_ps(x, y, z, w))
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

        //! @brief Load the components from memory.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Quaternion FE_VECTORCALL LoadUnaligned(const float* values)
        {
            return Quaternion{ _mm_loadu_ps(values) };
        }

        //! @brief Load the components from aligned memory.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Quaternion FE_VECTORCALL LoadAligned(const float* values)
        {
            FE_AssertDebug((reinterpret_cast<uintptr_t>(values) & 15) == 0);
            return Quaternion{ _mm_load_ps(values) };
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Quaternion FE_VECTORCALL LoadUnaligned(const double* values)
        {
            const __m256d doubles = _mm256_loadu_pd(values);
            return Quaternion{ _mm256_cvtpd_ps(doubles) };
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Quaternion FE_VECTORCALL LoadAligned(const double* values)
        {
            FE_AssertDebug((reinterpret_cast<uintptr_t>(values) & 31) == 0);
            const __m256d doubles = _mm256_load_pd(values);
            return Quaternion{ _mm256_cvtpd_ps(doubles) };
        }

        //! @brief Create a rotation around the X axis. The angle is in radians.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Quaternion FE_VECTORCALL RotationX(const float angle)
        {
            const float sin = Math::Sin(angle * 0.5f);
            const float cos = Math::Cos(angle * 0.5f);
            return Quaternion{ sin, 0.0f, 0.0f, cos };
        }

        //! @brief Create a rotation around the Y axis. The angle is in radians.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Quaternion FE_VECTORCALL RotationY(const float angle)
        {
            const float sin = Math::Sin(angle * 0.5f);
            const float cos = Math::Cos(angle * 0.5f);
            return Quaternion{ 0.0f, sin, 0.0f, cos };
        }

        //! @brief Create a rotation around the Z axis. The angle is in radians.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Quaternion FE_VECTORCALL RotationZ(const float angle)
        {
            const float sin = Math::Sin(angle * 0.5f);
            const float cos = Math::Cos(angle * 0.5f);
            return Quaternion{ 0.0f, 0.0f, sin, cos };
        }

        //! @brief Create a rotation around an axis.
        //!
        //! @param axis  The unit vector to rotate around.
        //! @param angle The angle in radians.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Quaternion FE_VECTORCALL AxisAngle(const Vector3 axis, const float angle)
        {
            const float sin = Math::Sin(angle * 0.5f);
            const float cos = Math::Cos(angle * 0.5f);
            return Quaternion{ axis * sin, cos };
        }

        static const Quaternion kZero;
        static const Quaternion kIdentity;
    };

    inline const Quaternion Quaternion::kZero{ kForceInit };
    inline const Quaternion Quaternion::kIdentity{ 0.0f, 0.0f, 0.0f, 1.0f };


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL operator+(const Quaternion lhs, const Quaternion rhs)
    {
        return Quaternion{ _mm_add_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL operator-(const Quaternion lhs, const Quaternion rhs)
    {
        return Quaternion{ _mm_sub_ps(lhs.m_simdVector, rhs.m_simdVector) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL operator*(const Quaternion lhs, const float rhs)
    {
        return Quaternion{ _mm_mul_ps(lhs.m_simdVector, _mm_set1_ps(rhs)) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL operator/(const Quaternion lhs, const float rhs)
    {
        return Quaternion{ _mm_div_ps(lhs.m_simdVector, _mm_set1_ps(rhs)) };
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL operator*(const Quaternion lhs, const Quaternion rhs)
    {
        return Quaternion{ lhs.w * rhs.x + lhs.x * rhs.w + lhs.y * rhs.z - lhs.z * rhs.y,
                           lhs.w * rhs.y - lhs.x * rhs.z + lhs.y * rhs.w + lhs.z * rhs.x,
                           lhs.w * rhs.z + lhs.x * rhs.y - lhs.y * rhs.x + lhs.z * rhs.w,
                           lhs.w * rhs.w - lhs.x * rhs.x - lhs.y * rhs.y - lhs.z * rhs.z };
    }


    namespace Math
    {
        //! @brief Get the imaginary part of a quaternion.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Im(const Quaternion quat)
        {
            return Vector3{ quat.m_simdVector };
        }


        //! @brief Get the real part of a quaternion.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL Re(const Quaternion quat)
        {
            return quat.w;
        }


        //! @brief Calculate the dot product of two quaternions.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL Dot(const Quaternion lhs, const Quaternion rhs)
        {
            return _mm_cvtss_f32(Simd::DotProduct(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get the squared length of a quaternion.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL LengthSquared(const Quaternion quat)
        {
            return _mm_cvtss_f32(Simd::DotProduct(quat.m_simdVector, quat.m_simdVector));
        }


        //! @brief Get the length of a quaternion. Rotations have the length of 1.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL Length(const Quaternion quat)
        {
            return _mm_cvtss_f32(_mm_sqrt_ss(Simd::DotProduct(quat.m_simdVector, quat.m_simdVector)));
        }


        //! @brief Calculate 1 / length of a quaternion.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL ReciprocalLength(const Quaternion quat)
        {
            const __m128 lengthSq = Simd::DotProduct(quat.m_simdVector, quat.m_simdVector);
            return _mm_cvtss_f32(_mm_div_ss(_mm_set1_ps(1.0f), _mm_sqrt_ss(lengthSq)));
        }


        //! @brief Calculate a fast approximation of 1 / length of a quaternion.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL ReciprocalLengthEstimate(const Quaternion quat)
        {
            const __m128 lengthSq = Simd::DotProduct(quat.m_simdVector, quat.m_simdVector);
            return _mm_cvtss_f32(_mm_rsqrt_ss(lengthSq));
        }


        //! @brief Scale a quaternion to the length of 1.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL Normalize(const Quaternion quat)
        {
            const __m128 lengthSq = Simd::DotProduct(quat.m_simdVector, quat.m_simdVector);
            const __m128 broadcast = _mm_shuffle_ps(lengthSq, lengthSq, _MM_SHUFFLE(0, 0, 0, 0));
            return Quaternion{ _mm_div_ps(quat.m_simdVector, _mm_sqrt_ps(broadcast)) };
        }


        //! @brief Scale a quaternion to the length of 1 using a fast approximation.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL NormalizeEstimate(const Quaternion quat)
        {
            const __m128 lengthSq = Simd::DotProduct(quat.m_simdVector, quat.m_simdVector);
            const __m128 broadcast = _mm_shuffle_ps(lengthSq, lengthSq, _MM_SHUFFLE(0, 0, 0, 0));
            return Quaternion{ _mm_mul_ps(quat.m_simdVector, _mm_rsqrt_ps(broadcast)) };
        }


        //! @brief Negate the imaginary part of a quaternion.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL Conjugate(const Quaternion quat)
        {
            const __m128 vec = _mm_xor_ps(quat.m_simdVector, Simd::SSE::Masks::kSignXYZ);
            return Quaternion{ vec };
        }


        //! @brief Get the inverse of a quaternion of any length.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL Invert(const Quaternion quat)
        {
            return Conjugate(quat) / LengthSquared(quat);
        }


        //! @brief Get the inverse of a unit quaternion. Faster than Invert.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL InvertIdentity(const Quaternion quat)
        {
            return Conjugate(quat);
        }


        //! @brief Rotate a vector by a unit quaternion.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Rotate(const Vector3 vec, const Quaternion quat)
        {
            const Vector3 im = Im(quat);
            const Vector3 qw{ _mm_shuffle_ps(quat.m_simdVector, quat.m_simdVector, _MM_SHUFFLE(3, 3, 3, 3)) };

            const Vector3 t0 = Cross(im, vec);
            const Vector3 t1 = vec * qw;
            const Vector3 t = t0 + t1;

            return Cross(im, t) * 2.0f + vec;
        }


        //! @brief Rotation by Euler angles in radians, applied about Z (roll), then X (pitch), then Y (yaw).
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Quaternion FE_VECTORCALL FromEulerYXZ(const Vector3 angles)
        {
            return Quaternion::RotationY(angles.y) * Quaternion::RotationX(angles.x) * Quaternion::RotationZ(angles.z);
        }


        //! @brief Euler angles in radians of a unit rotation, the inverse of FromEulerYXZ.
        //!
        //! Pitch is in [-pi/2, pi/2]. At a pitch of +-pi/2 yaw and roll rotate about the same axis, and roll is reported as zero.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL ToEulerYXZ(const Quaternion quat)
        {
            const float x = quat.x;
            const float y = quat.y;
            const float z = quat.z;
            const float w = quat.w;

            const float m02 = 2.0f * (x * z + w * y);
            const float m10 = 2.0f * (x * y + w * z);
            const float m11 = 1.0f - 2.0f * (x * x + z * z);
            const float m12 = 2.0f * (y * z - w * x);
            const float m00 = 1.0f - 2.0f * (y * y + z * z);
            const float m20 = 2.0f * (x * z - w * y);
            const float m22 = 1.0f - 2.0f * (x * x + y * y);

            // asin(-m12) loses precision near +-pi/2, where gimbal lock makes yaw and roll sensitive to pitch errors.
            const float pitch = Atan2(-m12, Sqrt(m10 * m10 + m11 * m11));
            if (Abs(m12) > 0.99999f)
                return Vector3{ pitch, Atan2(-m20, m00), 0.0f };

            return Vector3{ pitch, Atan2(m02, m22), Atan2(m10, m11) };
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpEqualMask(const Quaternion lhs, const Quaternion rhs)
        {
            return _mm_movemask_ps(_mm_cmpeq_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is not equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpNotEqualMask(const Quaternion lhs, const Quaternion rhs)
        {
            return _mm_movemask_ps(_mm_cmpneq_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is less than the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpLessMask(const Quaternion lhs, const Quaternion rhs)
        {
            return _mm_movemask_ps(_mm_cmplt_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is greater than the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpGreaterMask(const Quaternion lhs, const Quaternion rhs)
        {
            return _mm_movemask_ps(_mm_cmpgt_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is less than or equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpLessEqualMask(const Quaternion lhs, const Quaternion rhs)
        {
            return _mm_movemask_ps(_mm_cmple_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Get a mask with a bit set for every component of `lhs` that is greater than or equal to the one of `rhs`.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE uint32_t FE_VECTORCALL CmpGreaterEqualMask(const Quaternion lhs,
                                                                                         const Quaternion rhs)
        {
            return _mm_movemask_ps(_mm_cmpge_ps(lhs.m_simdVector, rhs.m_simdVector));
        }


        //! @brief Check if the difference between the components of two values is within an absolute epsilon.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL CmpEqual(const Quaternion lhs, const Quaternion rhs,
                                                                          const float epsilon = Constants::kEpsilon)
        {
            using namespace Simd::SSE;
            const __m128 distance = _mm_and_ps(_mm_sub_ps(lhs.m_simdVector, rhs.m_simdVector), Masks::kSignInverseXYZW);
            const uint32_t mask = _mm_movemask_ps(_mm_cmpgt_ps(distance, _mm_set1_ps(epsilon)));
            return mask == 0;
        }
    } // namespace Math


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL operator==(const Quaternion lhs, const Quaternion rhs)
    {
        return Math::CmpNotEqualMask(lhs, rhs) == 0;
    }


    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL operator!=(const Quaternion lhs, const Quaternion rhs)
    {
        return Math::CmpNotEqualMask(lhs, rhs) != 0;
    }
} // namespace FE
