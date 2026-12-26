#pragma once
#include <emmintrin.h>
#include <smmintrin.h>
#include <xmmintrin.h>

namespace FE::Simd
{
    //! @brief Calculate the dot product of two four-component vectors. The result is in the first lane.
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE __m128 FE_VECTORCALL DotProduct(const __m128 lhs, const __m128 rhs)
    {
        const __m128 mul = _mm_mul_ps(lhs, rhs);
        const __m128 t0 = _mm_shuffle_ps(mul, mul, _MM_SHUFFLE(0, 0, 3, 2));
        const __m128 t1 = _mm_add_ps(mul, t0);
        const __m128 t2 = _mm_shuffle_ps(t1, t1, _MM_SHUFFLE(0, 0, 0, 1));
        return _mm_add_ps(t1, t2);
    }


    namespace AVX
    {
        inline constexpr uint32_t kByteSize = sizeof(__m256);
        inline constexpr uint32_t kLaneCount = kByteSize / sizeof(float);


        namespace Constants
        {
            inline const __m256 kAllOnes = _mm256_set1_ps(1.0f);
            inline const __m256 kAllZeros = _mm256_setzero_ps();

            inline const __m256i kLaneIndices = _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7);
        } // namespace Constants


        //! @brief Replace a lane of a vector.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE __m256 FE_VECTORCALL InsertLane(const __m256 vector, const float value,
                                                                              const int32_t index)
        {
            const __m256i cmpMask = _mm256_cmpeq_epi32(Constants::kLaneIndices, _mm256_set1_epi32(index));
            const __m256 valueBroadcast = _mm256_set1_ps(value);
            return _mm256_blendv_ps(vector, valueBroadcast, _mm256_castsi256_ps(cmpMask));
        }


        //! @brief Get the value of a lane.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL ExtractLane(const __m256 vector, const int32_t index)
        {
            const __m256 shuffled = _mm256_permutevar8x32_ps(vector, _mm256_set1_epi32(index));
            return _mm256_cvtss_f32(shuffled);
        }
    } // namespace AVX


    namespace SSE
    {
        inline constexpr uint32_t kByteSize = sizeof(__m128);
        inline constexpr uint32_t kLaneCount = kByteSize / sizeof(float);


        namespace Masks
        {
            inline const __m128 kFloatX = _mm_castsi128_ps(_mm_setr_epi32(UINT32_MAX, 0, 0, 0));
            inline const __m128 kFloatY = _mm_castsi128_ps(_mm_setr_epi32(0, UINT32_MAX, 0, 0));
            inline const __m128 kFloatZ = _mm_castsi128_ps(_mm_setr_epi32(0, 0, UINT32_MAX, 0));
            inline const __m128 kFloatW = _mm_castsi128_ps(_mm_setr_epi32(0, 0, 0, UINT32_MAX));

            inline const __m128 kFloatXYZ = _mm_castsi128_ps(_mm_setr_epi32(UINT32_MAX, UINT32_MAX, UINT32_MAX, 0));

            inline const __m128 kSignXYZW = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(0x80000000)));
            inline const __m128 kSignXYZ = _mm_castsi128_ps(_mm_setr_epi32(
                static_cast<int32_t>(0x80000000), static_cast<int32_t>(0x80000000), static_cast<int32_t>(0x80000000), 0));

            inline const __m128 kSignInverseXYZW = _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff));
            inline const __m128 kSignInverseXYZ = _mm_castsi128_ps(_mm_setr_epi32(0x7fffffff, 0x7fffffff, 0x7fffffff, 0));
        } // namespace Masks


        namespace Constants
        {
            inline const __m128 kAllOnes = _mm_set1_ps(1.0f);
            inline const __m128 kAllZeros = _mm_setzero_ps();

            inline const __m128 kFloat1110 = _mm_setr_ps(1.0f, 1.0f, 1.0f, 0.0f);
        } // namespace Constants


        //! @brief Select components of two vectors: from `rhs` where the bit of the mask is set and from `lhs` otherwise.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE __m128 FE_VECTORCALL Blend(const __m128 lhs, const __m128 rhs, const uint32_t mask)
        {
            const __m128i laneBits = _mm_setr_epi32(1, 2, 4, 8);
            const __m128i selected = _mm_and_si128(_mm_set1_epi32(static_cast<int32_t>(mask)), laneBits);
            const __m128 blendMask = _mm_castsi128_ps(_mm_cmpeq_epi32(selected, laneBits));
            return _mm_blendv_ps(lhs, rhs, blendMask);
        }
    } // namespace SSE
} // namespace FE::Simd
