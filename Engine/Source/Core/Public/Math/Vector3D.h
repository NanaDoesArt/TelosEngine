#pragma once

#include <rtm/vector4f.h>
#include <type_traits>

// 3D vectors keep scalar storage so containers and object layouts remain compact.
// RTM supplies the SIMD implementations at operation boundaries, matching Vector2D.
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
            return TVector3<T>(
                static_cast<T>(rtm::vector_get_x(Value)),
                static_cast<T>(rtm::vector_get_y(Value)),
                static_cast<T>(rtm::vector_get_z(Value)));
        }

        constexpr TVector3 operator+(const TVector3& Other) const { return { X + Other.X, Y + Other.Y, Z + Other.Z }; }
        constexpr TVector3 operator-(const TVector3& Other) const { return { X - Other.X, Y - Other.Y, Z - Other.Z }; }
        constexpr TVector3 operator*(T Scale) const { return { X * Scale, Y * Scale, Z * Scale }; }
        constexpr TVector3 operator/(T Scale) const { return *this * (T(1) / Scale); }
        constexpr TVector3 operator-() const { return { -X, -Y, -Z }; }

        TVector3& operator+=(const TVector3& Other) { X += Other.X; Y += Other.Y; Z += Other.Z; return *this; }
        TVector3& operator-=(const TVector3& Other) { X -= Other.X; Y -= Other.Y; Z -= Other.Z; return *this; }
        TVector3& operator*=(T Scale) { X *= Scale; Y *= Scale; Z *= Scale; return *this; }

        T Length() const { return static_cast<T>(rtm::vector_length3(ToRTM())); }
        T LengthSquared() const { return static_cast<T>(rtm::vector_length_squared3(ToRTM())); }

        TVector3 GetSafeNormal(T Tolerance = T(1e-4)) const
        {
            if (LengthSquared() <= Tolerance * Tolerance)
                return ZeroVector;
            return FromRTM(rtm::vector_normalize3(ToRTM()));
        }

        static T DotProduct(const TVector3& A, const TVector3& B)
        {
            return static_cast<T>(rtm::vector_get_x(rtm::vector_dot3(A.ToRTM(), B.ToRTM())));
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
