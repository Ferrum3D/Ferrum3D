#pragma once
#include <Core/Base/BaseTypes.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector3.h>

namespace FE
{
    //! @brief An axis-aligned bounding box defined by its minimum and maximum corners.
    //!
    //! Aabb::kInvalid is an inverted box, start with it to calculate the union of several boxes.
    struct Aabb final
    {
        union
        {
            float m_values[8];
            struct
            {
                __m128 m_simdVectorMin;
                __m128 m_simdVectorMax;
            };
            struct
            {
                Vector3 min, max;
            };
        };

        FE_RTTI_Reflect("521E1592-5FF2-402B-9C85-8EDE1D30798C");

        //! @brief Write the value to a serialization context.
        static Serialization::ResultCode Serialize(Serialization::SerializationContext& context, const Aabb& value);

        //! @brief Read the value from a serialization context.
        static Serialization::ResultCode Deserialize(Serialization::DeserializationContext& context, Aabb& value);

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb() = default;

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb(ForceInitType)
            : m_simdVectorMin(_mm_setzero_ps())
            , m_simdVectorMax(_mm_setzero_ps())
        {
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb(const __m128 min, const __m128 max)
            : m_simdVectorMin(min)
            , m_simdVectorMax(max)
        {
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb(const Vector3 min, const Vector3 max)
            : min(min)
            , max(max)
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb(const RectF rect, const float zMin = 0.0f, const float zMax = 1.0f)
        {
            m_simdVectorMin = _mm_setr_ps(rect.min.x, rect.min.y, zMin, 0.0f);
            m_simdVectorMax = _mm_setr_ps(rect.max.x, rect.max.y, zMax, 0.0f);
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

        //! @brief Get the dimensions of the box.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector3 FE_VECTORCALL Size() const
        {
            return max - min;
        }

        //! @brief Check that the minimum corner is not greater than the maximum one.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool IsValid() const
        {
            return Math::CmpGreaterMask(min, max) == 0;
        }

        //! @brief Project the box onto the XY plane.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE RectF FE_VECTORCALL GetRect() const
        {
            return RectF{ Vector2{ min.x, min.y }, Vector2{ max.x, max.y } };
        }

        static const Aabb kZero;
        static const Aabb kInvalid;
    };

    inline const Aabb Aabb::kZero{ kForceInit };
    inline const Aabb Aabb::kInvalid{ _mm_set1_ps(Constants::kMaxFloat), _mm_set1_ps(-Constants::kMaxFloat) };


    //! @brief A bounding box without SIMD padding and alignment, for storage and GPU buffers.
    struct PackedAabb final
    {
        union
        {
            float m_values[6];
            struct
            {
                PackedVector3F min, max;
            };
        };

        FE_RTTI_Reflect("8CF4D497-C07B-4881-9149-47A33F9AA20D");

        //! @brief Write the value to a serialization context.
        static Serialization::ResultCode Serialize(Serialization::SerializationContext& context, const PackedAabb& value);

        //! @brief Read the value from a serialization context.
        static Serialization::ResultCode Deserialize(Serialization::DeserializationContext& context, PackedAabb& value);

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE PackedAabb() = default;

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE PackedAabb(const PackedVector3F min, const PackedVector3F max)
            : min(min)
            , max(max)
        {
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE PackedAabb(const Vector3 min, const Vector3 max)
            : min(min)
            , max(max)
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE PackedAabb(const Aabb& aabb)
            : min(aabb.min)
            , max(aabb.max)
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE operator Aabb() const
        {
            return Aabb{ Vector3{ min }, Vector3{ max } };
        }
    };

    static_assert(sizeof(PackedAabb) == 2 * sizeof(PackedVector3F));


    namespace Math
    {
        //! @brief Get the smallest box that contains both boxes.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb FE_VECTORCALL Union(const Aabb& lhs, const Aabb& rhs)
        {
            return Aabb{ Min(lhs.min, rhs.min), Max(lhs.max, rhs.max) };
        }


        //! @brief Get the smallest box that contains the box and the point.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb FE_VECTORCALL Union(const Aabb& lhs, const Vector3 rhs)
        {
            return Aabb{ Min(lhs.min, rhs), Max(lhs.max, rhs) };
        }


        //! @brief Move a box.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb FE_VECTORCALL Offset(const Aabb& lhs, const Vector3 offset)
        {
            return Aabb{ lhs.min + offset, lhs.max + offset };
        }


        //! @brief Move the maximum corner of a box by a vector. The minimum corner does not change.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Aabb FE_VECTORCALL Inflate(const Aabb& lhs, const Vector3 rhs)
        {
            return Aabb{ lhs.min, lhs.max + rhs };
        }


        //! @brief Get the squared distance from a point to the closest point of a box. Zero if the point is inside.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL DistanceSquared(const Aabb& lhs, const Vector3 rhs)
        {
            const Vector3 closestPoint = Clamp(rhs, lhs.min, lhs.max);
            return DistanceSquared(closestPoint, rhs);
        }


        //! @brief Get the distance from a point to the closest point of a box. Zero if the point is inside.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float FE_VECTORCALL Distance(const Aabb& lhs, const Vector3 rhs)
        {
            const Vector3 closestPoint = Clamp(rhs, lhs.min, lhs.max);
            return Distance(closestPoint, rhs);
        }


        //! @brief Check if two boxes intersect or touch each other.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL Overlaps(const Aabb& lhs, const Aabb& rhs)
        {
            return (CmpLessEqualMask(lhs.min, rhs.max) & CmpGreaterEqualMask(lhs.max, rhs.min)) == 0b111;
        }


        //! @brief Check if the first box completely contains the second one.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL Contains(const Aabb& lhs, const Aabb& rhs)
        {
            return (CmpGreaterEqualMask(rhs.min, lhs.min) & CmpLessEqualMask(rhs.max, lhs.max)) == 0b111;
        }


        //! @brief Check if the difference between the components of two values is within an absolute epsilon.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool FE_VECTORCALL CmpEqual(const Aabb& lhs, const Aabb& rhs,
                                                                          const float epsilon = Constants::kEpsilon)
        {
            return CmpEqual(lhs.min, rhs.min, epsilon) && CmpEqual(lhs.max, rhs.max, epsilon);
        }
    } // namespace Math
} // namespace FE
