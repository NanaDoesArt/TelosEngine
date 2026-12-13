#pragma once

#include <rtm/vector4f.h>
#include <type_traits>

// 3D vectors use compact scalar storage; RTM performs SIMD operations at the boundary.
namespace Math
{
    template <typename T>
    struct TVector3
    {
        static_assert(std::is_floating_point_v<T>, "TVector3 only supports float or double.");

        T X = T(0);
        T Y = T(0);
        T Z = T(0);

        constexpr TVector3() = default;
        constexpr TVector3(T InX, T InY, T InZ) : X(InX), Y(InY), Z(InZ) {}
        explicit constexpr TVector3(T Value) : X(Value), Y(Value), Z(Value) {}

        template <typename U>
        explicit constexpr TVector3(const TVector3<U>& Other)
            : X(static_cast<T>(Other.X)), Y(static_cast<T>(Other.Y)), Z(static_cast<T>(Other.Z)) {}

        static const TVector3<T> ZeroVector;
        static const TVector3<T> UnitVector;

        rtm::vector4f ToRTM() const
        {
            return rtm::vector_set(static_cast<float>(X), static_cast<float>(Y), static_cast<float>(Z), 0.0f);
        }

        static TVector3<T> FromRTM(rtm::vector4f Value)
        {
            return { static_cast<T>(rtm::vector_get_x(Value)), static_cast<T>(rtm::vector_get_y(Value)),
                     static_cast<T>(rtm::vector_get_z(Value)) };
        }

        constexpr TVector3 operator+(const TVector3& V) const { return { X + V.X, Y + V.Y, Z + V.Z }; }
        constexpr TVector3 operator-(const TVector3& V) const { return { X - V.X, Y - V.Y, Z - V.Z }; }
        constexpr TVector3 operator*(T S) const { return { X * S, Y * S, Z * S }; }
        constexpr TVector3 operator/(T S) const { return *this * (T(1) / S); }
        constexpr TVector3 operator-() const { return { -X, -Y, -Z }; }

        TVector3& operator+=(const TVector3& V) { X += V.X; Y += V.Y; Z += V.Z; return *this; }
        TVector3& operator-=(const TVector3& V) { X -= V.X; Y -= V.Y; Z -= V.Z; return *this; }
        TVector3& operator*=(T S) { X *= S; Y *= S; Z *= S; return *this; }

        T Length() const { return static_cast<T>(rtm::scalar_cast(rtm::vector_length3_as_scalar(ToRTM()))); }
        T LengthSquared() const { return static_cast<T>(rtm::scalar_cast(rtm::vector_length_squared3_as_scalar(ToRTM()))); }

        TVector3 GetSafeNormal(T Tolerance = T(1e-4)) const
        {
            return LengthSquared() > Tolerance * Tolerance
                ? FromRTM(rtm::vector_normalize3(ToRTM())) : ZeroVector;
        }

        static T DotProduct(const TVector3& A, const TVector3& B)
        {
            return static_cast<T>(rtm::scalar_cast(rtm::vector_dot3_as_scalar(A.ToRTM(), B.ToRTM())));
        }

        static TVector3 CrossProduct(const TVector3& A, const TVector3& B)
        {
            return FromRTM(rtm::vector_cross3(A.ToRTM(), B.ToRTM()));
        }
    };

    template <typename T> inline const TVector3<T> TVector3<T>::ZeroVector(T(0), T(0), T(0));
    template <typename T> inline const TVector3<T> TVector3<T>::UnitVector(T(1), T(1), T(1));
}

using FVector3f = Math::TVector3<float>;
using FVector3d = Math::TVector3<double>;
using FVector3 = FVector3f;
