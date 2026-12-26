#pragma once
#include <Core/Math/Vector2.h>
#include <Core/SIMD/Utils.h>

namespace FE
{
    //! @brief A rectangle defined by its minimum (left, top) and maximum (right, bottom) corners.
    template<class T>
    struct RectBase final
    {
        using SimdVecType = std::conditional_t<
            std::is_same_v<T, float>, __m128,
            std::conditional_t<std::is_same_v<T, int32_t> || std::is_same_v<T, uint32_t>, __m128i, EmptyStruct>>;

        static constexpr bool kIsSimd = !std::is_same_v<T, EmptyStruct>;

        union
        {
            SimdVecType m_simdVector;
            T m_values[4];
            struct
            {
                Vector2Base<T> min;
                Vector2Base<T> max;
            };
            struct
            {
                T left, top, right, bottom;
            };
        };

        //! @brief Write the value to a serialization context.
        static Serialization::ResultCode Serialize(Serialization::SerializationContext& context, const RectBase& value);

        //! @brief Read the value from a serialization context.
        static Serialization::ResultCode Deserialize(Serialization::DeserializationContext& context, RectBase& value);

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase() = default;

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase(ForceInitType)
        {
            if constexpr (std::is_same_v<T, float>)
            {
                m_simdVector = _mm_setzero_ps();
            }
            else if constexpr (std::is_same_v<T, int32_t> || std::is_same_v<T, uint32_t>)
            {
                m_simdVector = _mm_setzero_si128();
            }
            else
            {
                left = 0;
                top = 0;
                right = 0;
                bottom = 0;
            }
        }

        FE_FORCE_INLINE RectBase(const RectBase&) = default;
        FE_FORCE_INLINE RectBase(RectBase&&) = default;
        FE_FORCE_INLINE RectBase& operator=(const RectBase&) = default;
        FE_FORCE_INLINE RectBase& operator=(RectBase&&) = default;
        FE_FORCE_INLINE ~RectBase() = default;

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase(const Vector2Base<T> min, const Vector2Base<T> max)
            : min(min)
            , max(max)
        {
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase(const T left, const T top, const T right, const T bottom)
            : left(left)
            , top(top)
            , right(right)
            , bottom(bottom)
        {
        }

        template<class TOther>
        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase(const RectBase<TOther> other)
            : left(static_cast<T>(other.left))
            , top(static_cast<T>(other.top))
            , right(static_cast<T>(other.right))
            , bottom(static_cast<T>(other.bottom))
        {
        }

        //! @brief Create a rectangle from its left top corner and dimensions.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static RectBase FE_VECTORCALL FromPosAndSize(const Vector2Base<T> pos,
                                                                                           const Vector2Base<T> size)
        {
            return RectBase{ pos, pos + size };
        }

        //! @brief Get the pointer to the components: left, top, right, bottom.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE T* Data()
        {
            return m_values;
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE const T* Data() const
        {
            return m_values;
        }

        //! @brief Get the dimensions of the rectangle.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> Size() const
        {
            return max - min;
        }

        //! @brief Get the width of the rectangle.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE T Width() const
        {
            return right - left;
        }

        //! @brief Get the height of the rectangle.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE T Height() const
        {
            return bottom - top;
        }

        //! @brief Check that the minimum corner is not greater than the maximum one.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool IsValid() const
        {
            return left <= right && top <= bottom;
        }

        static const RectBase kZero;
        static const RectBase kInvalid;
    };

    template<class T>
    inline const RectBase<T> RectBase<T>::kZero{ kForceInit };

    template<class T>
    inline const RectBase<T> RectBase<T>::kInvalid =
        RectBase{ Vector2Base<T>{ Constants::kMaxValue<T> }, Vector2Base<T>{ Constants::kMinValue<T> } };


    using RectF = RectBase<float>;
    using RectInt = RectBase<int32_t>;
    using RectUInt = RectBase<uint32_t>;


    template<>
    template<>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase<float>::RectBase(const RectBase<int32_t> other)
        : m_simdVector(_mm_cvtepi32_ps(other.m_simdVector))
    {
    }


    template<>
    template<>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase<int32_t>::RectBase(const RectBase<float> other)
        : m_simdVector(_mm_cvtps_epi32(other.m_simdVector))
    {
    }


    namespace Math
    {
        //! @brief Get the common part of two rectangles. The rectangles must overlap.
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase<T> Intersect(const RectBase<T> lhs, const RectBase<T> rhs)
        {
            RectBase<T> result;

            if ((lhs.left >= rhs.right) || (rhs.left >= lhs.right) || (lhs.top >= rhs.bottom) || (rhs.top >= lhs.bottom))
                return result;

            result.min = Max(lhs.min, rhs.min);
            result.max = Min(lhs.max, rhs.max);
            return result;
        }


        //! @brief Get the smallest rectangle that contains both rectangles.
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase<T> FE_VECTORCALL Union(const RectBase<T> lhs, const RectBase<T> rhs)
        {
            RectBase<T> result;
            result.min = Min(lhs.min, rhs.min);
            result.max = Max(lhs.max, rhs.max);
            return result;
        }


        //! @brief Move a rectangle.
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase<T> FE_VECTORCALL Offset(const RectBase<T> rect,
                                                                               const Vector2Base<T> offset)
        {
            RectBase<T> result = rect;
            result.min = result.min + offset;
            result.max = result.max + offset;
            return result;
        }


        //! @brief Move the maximum corner of a rectangle by a vector. The minimum corner does not change.
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectBase<T> FE_VECTORCALL Inflate(const RectBase<T> rect,
                                                                                const Vector2Base<T> offset)
        {
            RectBase<T> result = rect;
            result.max = result.max + offset;
            return result;
        }


        //! @brief Get the area of a rectangle.
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE T FE_VECTORCALL Area(const RectBase<T> rect)
        {
            const Vector2Base<T> size = rect.Size();
            return size.x * size.y;
        }


        //! @brief Check if the difference between the components of two values is within an absolute epsilon.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL CmpEqual(const RectF lhs, const RectF rhs,
                                                                          const float epsilon = Constants::kEpsilon)
        {
            using namespace Simd::SSE;
            const __m128 distance = _mm_and_ps(_mm_sub_ps(lhs.m_simdVector, rhs.m_simdVector), Masks::kSignInverseXYZW);
            const uint32_t mask = _mm_movemask_ps(_mm_cmpgt_ps(distance, _mm_set1_ps(epsilon)));
            return mask == 0;
        }


        //! @brief Check if all coordinates of a rectangle are close to zero.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL IsEmpty(const RectF rect,
                                                                         const float epsilon = Constants::kEpsilon)
        {
            using namespace Simd::SSE;
            const __m128 absValue = _mm_and_ps(rect.m_simdVector, Masks::kSignInverseXYZW);
            const uint32_t mask = _mm_movemask_ps(_mm_cmpgt_ps(absValue, _mm_set1_ps(epsilon)));
            return mask == 0;
        }
    } // namespace Math


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL operator==(const RectBase<T> lhs, const RectBase<T> rhs)
    {
        return lhs.min == rhs.min && lhs.max == rhs.max;
    }


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL operator!=(const RectBase<T> lhs, const RectBase<T> rhs)
    {
        return lhs.min != rhs.min || lhs.max != rhs.max;
    }
} // namespace FE

FE_RTTI_Reflect(FE::RectF, "F6A1B67E-7104-4E4E-BCFE-21A0A86B53D0");
FE_RTTI_Reflect(FE::RectInt, "7C4BC48B-EBD3-4551-8F29-A88ADBED7CE8");
FE_RTTI_Reflect(FE::RectUInt, "1E42E766-6EAE-4E7A-B674-D5EE11B6B830");
