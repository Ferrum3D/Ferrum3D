#pragma once
#include <Core/Base/Base.h>

namespace FE
{
    //! @brief A two-component vector.
    template<class T>
    struct Vector2Base final
    {
        union
        {
            T m_values[2];
            struct
            {
                T x, y;
            };
        };

        //! @brief Write the value to a serialization context.
        static Serialization::ResultCode Serialize(Serialization::SerializationContext& context, const Vector2Base& value);

        //! @brief Read the value from a serialization context.
        static Serialization::ResultCode Deserialize(Serialization::DeserializationContext& context, Vector2Base& value);

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base() = default;

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base(ForceInitType)
            : x(0)
            , y(0)
        {
        }

        explicit FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base(T value)
            : x(value)
            , y(value)
        {
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base(T x, T y)
            : x(x)
            , y(y)
        {
        }

        //! @brief Get the pointer to the components.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE T* Data()
        {
            return m_values;
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE const T* Data() const
        {
            return m_values;
        }

        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE T operator[](const uint32_t index) const
        {
            return m_values[index];
        }

        //! @brief Load the components from memory.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector2Base LoadUnaligned(const T* values)
        {
            return Vector2Base{ values[0], values[1] };
        }

        //! @brief Load the components from aligned memory.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector2Base LoadAligned(const T* values)
        {
            return Vector2Base{ values[0], values[1] };
        }

        //! @brief Get the unit vector of the X axis.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector2Base AxisX(const T length = 1)
        {
            return Vector2Base{ length, 0 };
        }

        //! @brief Get the unit vector of the Y axis.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE static Vector2Base AxisY(const T length = 1)
        {
            return Vector2Base{ 0, length };
        }

        template<class TOther>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE explicit operator Vector2Base<TOther>() const
        {
            return Vector2Base<TOther>{ static_cast<TOther>(x), static_cast<TOther>(y) };
        }

        static const Vector2Base kZero;
    };

    template<class T>
    inline const Vector2Base<T> Vector2Base<T>::kZero{ kForceInit };


    using Vector2 = Vector2Base<float>;
    using Vector2Int = Vector2Base<int32_t>;
    using Vector2UInt = Vector2Base<uint32_t>;


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> operator+(Vector2Base<T> lhs, Vector2Base<T> rhs)
    {
        return Vector2Base<T>{ lhs.x + rhs.x, lhs.y + rhs.y };
    }


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> operator-(Vector2Base<T> lhs, Vector2Base<T> rhs)
    {
        return Vector2Base<T>{ lhs.x - rhs.x, lhs.y - rhs.y };
    }


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> operator-(Vector2Base<T> vec)
    {
        return Vector2Base<T>{ -vec.x, -vec.y };
    }


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> operator*(Vector2Base<T> lhs, Vector2Base<T> rhs)
    {
        return Vector2Base<T>{ lhs.x * rhs.x, lhs.y * rhs.y };
    }


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> operator/(Vector2Base<T> lhs, Vector2Base<T> rhs)
    {
        return Vector2Base<T>{ lhs.x / rhs.x, lhs.y / rhs.y };
    }


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> operator*(Vector2Base<T> lhs, T rhs)
    {
        return Vector2Base<T>{ lhs.x * rhs, lhs.y * rhs };
    }


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> operator/(Vector2Base<T> lhs, T rhs)
    {
        return Vector2Base<T>{ lhs.x / rhs, lhs.y / rhs };
    }


    namespace Math
    {
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> Blend(const Vector2Base<T> lhs, const Vector2Base<T> rhs,
                                                                   const uint32_t mask)
        {
            return Vector2Base<T>{ (mask & 1) != 0 ? rhs.x : lhs.x, (mask & 2) != 0 ? rhs.y : lhs.y };
        }


        //! @brief Divide the components of two vectors and round the results up.
        template<std::integral TLeft, std::integral TRight>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE auto CeilDivide(const Vector2Base<TLeft> lhs, const Vector2Base<TRight> rhs)
            -> Vector2Base<decltype(CeilDivide(lhs.x, rhs.x))>
        {
            return Vector2Base<decltype(CeilDivide(lhs.x, rhs.x))>{ CeilDivide(lhs.x, rhs.x), CeilDivide(lhs.y, rhs.y) };
        }


        template<std::integral TLeft, std::integral TRight>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE auto CeilDivide(const Vector2Base<TLeft> lhs, const TRight rhs)
            -> Vector2Base<decltype(CeilDivide(lhs.x, rhs))>
        {
            return Vector2Base<decltype(CeilDivide(lhs.x, rhs))>{ CeilDivide(lhs.x, rhs), CeilDivide(lhs.y, rhs) };
        }


        //! @brief Calculate the dot product of two vectors.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float Dot(const Vector2Base<float> lhs, const Vector2Base<float> rhs)
        {
            return lhs.x * rhs.x + lhs.y * rhs.y;
        }


        //! @brief Get the absolute value of every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 Abs(const Vector2 vec)
        {
            return Vector2{ Abs(vec.x), Abs(vec.y) };
        }


        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Int Abs(const Vector2Int vec)
        {
            return Vector2Int{ Abs(vec.x), Abs(vec.y) };
        }


        //! @brief Get the lesser value of every component.
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> Min(Vector2Base<T> lhs, Vector2Base<T> rhs)
        {
            return Vector2Base<T>{ Min(lhs.x, rhs.x), Min(lhs.y, rhs.y) };
        }


        //! @brief Get the greater value of every component.
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> Max(Vector2Base<T> lhs, Vector2Base<T> rhs)
        {
            return Vector2Base<T>{ Max(lhs.x, rhs.x), Max(lhs.y, rhs.y) };
        }


        //! @brief Limit every component to the range [min, max].
        template<class T>
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2Base<T> Clamp(Vector2Base<T> vec, Vector2Base<T> min, Vector2Base<T> max)
        {
            return Vector2Base<T>{ Clamp(vec.x, min.x, max.x), Clamp(vec.y, min.y, max.y) };
        }


        //! @brief Limit every component to the range [0, 1].
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 Saturate(const Vector2 vec)
        {
            return Vector2{ Saturate(vec.x), Saturate(vec.y) };
        }


        //! @brief Round every component down to an integer.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 Floor(const Vector2 vec)
        {
            return Vector2{ Floor(vec.x), Floor(vec.y) };
        }


        //! @brief Round every component up to an integer.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 Ceil(const Vector2 vec)
        {
            return Vector2{ Ceil(vec.x), Ceil(vec.y) };
        }


        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 Round(const Vector2 vec)
        {
            return Vector2{ Round(vec.x), Round(vec.y) };
        }


        //! @brief Calculate 1 / x for every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 Reciprocal(const Vector2 vec)
        {
            return Vector2{ 1.0f / vec.x, 1.0f / vec.y };
        }


        //! @brief Calculate a fast approximation of 1 / x for every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 ReciprocalEstimate(const Vector2 vec)
        {
            return Vector2{ 1.0f / vec.x, 1.0f / vec.y };
        }


        //! @brief Calculate the square root of every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 Sqrt(const Vector2 vec)
        {
            return Vector2{ Sqrt(vec.x), Sqrt(vec.y) };
        }


        //! @brief Calculate 1 / sqrt(x) for every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 ReciprocalSqrt(const Vector2 vec)
        {
            return Vector2{ 1.0f / Sqrt(vec.x), 1.0f / Sqrt(vec.y) };
        }


        //! @brief Calculate a fast approximation of 1 / sqrt(x) for every component.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 ReciprocalSqrtEstimate(const Vector2 vec)
        {
            return Vector2{ 1.0f / Sqrt(vec.x), 1.0f / Sqrt(vec.y) };
        }


        //! @brief Get the squared length of a vector. Faster than Length, use it to compare lengths.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float LengthSquared(const Vector2 vec)
        {
            return Dot(vec, vec);
        }


        //! @brief Get the length of a vector.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float Length(const Vector2 vec)
        {
            return Sqrt(LengthSquared(vec));
        }


        //! @brief Scale a vector to the length of 1. The vector must not be zero.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE Vector2 Normalize(const Vector2 vec)
        {
            return vec / Length(vec);
        }


        //! @brief Get the squared distance between two points.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float DistanceSquared(const Vector2 lhs, const Vector2 rhs)
        {
            return LengthSquared(lhs - rhs);
        }


        //! @brief Get the distance between two points.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE float Distance(const Vector2 lhs, const Vector2 rhs)
        {
            return Length(lhs - rhs);
        }


        //! @brief Check if the difference between the components of two values is within an absolute epsilon.
        FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool CmpEqual(const Vector2 lhs, const Vector2 rhs,
                                                            const float epsilon = Constants::kEpsilon)
        {
            return CmpEqual(lhs.x, rhs.x, epsilon) && CmpEqual(lhs.y, rhs.y, epsilon);
        }
    } // namespace Math


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool operator==(Vector2Base<T> lhs, Vector2Base<T> rhs)
    {
        return lhs.x == rhs.x && lhs.y == rhs.y;
    }


    template<class T>
    FE_FORCE_INLINE FE_NO_SECURITY_COOKIE bool operator!=(Vector2Base<T> lhs, Vector2Base<T> rhs)
    {
        return lhs.x != rhs.x || lhs.y != rhs.y;
    }
} // namespace FE

FE_RTTI_Reflect(FE::Vector2, "25C934E8-ED78-41D5-B3E2-E13B97AFCAC6");
FE_RTTI_Reflect(FE::Vector2Int, "BE98048D-4F2C-400E-AD72-07B20661C396");
FE_RTTI_Reflect(FE::Vector2UInt, "9B8943C5-643C-4F9B-9F20-F2A282355AD2");
