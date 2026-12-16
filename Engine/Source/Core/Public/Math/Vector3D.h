#pragma once

#include <rtm/vector4d.h>
#include <rtm/vector4f.h>
#include <rtm/quatf.h>
#include <type_traits>

// 3D vectors keep compact scalar storage and use RTM for SIMD operations.
namespace Math
{
    namespace Detail
    {
        template <typename T> struct RTMVector3Traits;

        template <>
        struct RTMVector3Traits<float>
        {
            using SimdType = rtm::vector4f;
            static SimdType Load(float X, float Y, float Z) { return rtm::vector_set(X, Y, Z, 0.0f); }
            static float GetX(SimdType V) { return rtm::vector_get_x(V); }
            static float GetY(SimdType V) { return rtm::vector_get_y(V); }
            static float GetZ(SimdType V) { return rtm::vector_get_z(V); }
            static float Length(SimdType V) { return rtm::scalar_cast(rtm::vector_length3_as_scalar(V)); }
            static float LengthSquared(SimdType V) { return rtm::scalar_cast(rtm::vector_length_squared3_as_scalar(V)); }
            static float Dot(SimdType A, SimdType B) { return rtm::scalar_cast(rtm::vector_dot3_as_scalar(A, B)); }
            static SimdType Normalize(SimdType V) { return rtm::vector_normalize3(V); }
            static SimdType Cross(SimdType A, SimdType B) { return rtm::vector_cross3(A, B); }
        };

        template <>
        struct RTMVector3Traits<double>
        {
            using SimdType = rtm::vector4d;
            static SimdType Load(double X, double Y, double Z) { return rtm::vector_set(X, Y, Z, 0.0); }
            static double GetX(SimdType V) { return rtm::vector_get_x(V); }
            static double GetY(SimdType V) { return rtm::vector_get_y(V); }
            static double GetZ(SimdType V) { return rtm::vector_get_z(V); }
            static double Length(SimdType V) { return rtm::scalar_cast(rtm::vector_length3_as_scalar(V)); }
            static double LengthSquared(SimdType V) { return rtm::scalar_cast(rtm::vector_length_squared3_as_scalar(V)); }
            static double Dot(SimdType A, SimdType B) { return rtm::scalar_cast(rtm::vector_dot3_as_scalar(A, B)); }
            static SimdType Normalize(SimdType V) { return rtm::vector_normalize3(V); }
            static SimdType Cross(SimdType A, SimdType B) { return rtm::vector_cross3(A, B); }
        };
    }

    template <typename T>
    struct TVector3
    {
        static_assert(std::is_same_v<T, float> || std::is_same_v<T, double>,
            "TVector3 only supports float or double.");

        using Traits = Detail::RTMVector3Traits<T>;
        using SimdType = typename Traits::SimdType;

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

        SimdType ToRTM() const { return Traits::Load(X, Y, Z); }
        static TVector3<T> FromRTM(SimdType Value)
        {
            return { Traits::GetX(Value), Traits::GetY(Value), Traits::GetZ(Value) };
        }

        constexpr TVector3 operator+(const TVector3& V) const { return { X + V.X, Y + V.Y, Z + V.Z }; }
        constexpr TVector3 operator-(const TVector3& V) const { return { X - V.X, Y - V.Y, Z - V.Z }; }
        constexpr TVector3 operator*(T S) const { return { X * S, Y * S, Z * S }; }
        constexpr TVector3 operator/(T S) const { return *this * (T(1) / S); }
        constexpr TVector3 operator-() const { return { -X, -Y, -Z }; }

        TVector3& operator+=(const TVector3& V) { X += V.X; Y += V.Y; Z += V.Z; return *this; }
        TVector3& operator-=(const TVector3& V) { X -= V.X; Y -= V.Y; Z -= V.Z; return *this; }
        TVector3& operator*=(T S) { X *= S; Y *= S; Z *= S; return *this; }

        T Length() const { return Traits::Length(ToRTM()); }
        T LengthSquared() const { return Traits::LengthSquared(ToRTM()); }

        TVector3 GetSafeNormal(T Tolerance = T(1e-4)) const
        {
            return LengthSquared() > Tolerance * Tolerance
                ? FromRTM(Traits::Normalize(ToRTM())) : ZeroVector;
        }

        static T DotProduct(const TVector3& A, const TVector3& B)
        {
            return Traits::Dot(A.ToRTM(), B.ToRTM());
        }

        static TVector3 CrossProduct(const TVector3& A, const TVector3& B)
        {
            return FromRTM(Traits::Cross(A.ToRTM(), B.ToRTM()));
        }

        // Rotate a vector by an Euler rotation expressed in degrees (pitch, yaw, roll).
        // RTM remains an implementation detail of the Core math layer.
        static TVector3 RotateVector(const TVector3& Vector, const TVector3& EulerDegrees)
        {
            static_assert(std::is_same_v<T, float>, "Euler vector rotation currently supports float vectors.");
            constexpr float DegreesToRadians = 0.01745329251994329577f;
            const rtm::quatf Rotation = rtm::quat_normalize(
                rtm::quat_from_euler(
                    static_cast<float>(EulerDegrees.X) * DegreesToRadians,
                    static_cast<float>(EulerDegrees.Y) * DegreesToRadians,
                    static_cast<float>(EulerDegrees.Z) * DegreesToRadians));
            return FromRTM(rtm::quat_mul_vector3(Vector.ToRTM(), Rotation));
        }
    };

    template <typename T> inline const TVector3<T> TVector3<T>::ZeroVector(T(0), T(0), T(0));
    template <typename T> inline const TVector3<T> TVector3<T>::UnitVector(T(1), T(1), T(1));
}

using FVector3f = Math::TVector3<float>;
using FVector3d = Math::TVector3<double>;
using FVector3 = FVector3f;
