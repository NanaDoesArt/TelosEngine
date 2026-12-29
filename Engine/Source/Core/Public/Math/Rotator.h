#pragma once

#include <algorithm>
#include <cmath>
#include <rtm/quatf.h>

namespace Math
{
    template <typename T>
    struct TVector3;
}

// Engine Euler rotation in degrees. The axes follow the engine basis (+X forward,
// +Y right, +Z up) and the RTM pitch/yaw/roll convention:
//   - positive Pitch raises +X forward toward +Z (rotation about the right axis),
//   - positive Yaw turns +X forward toward +Y (rotation about world up),
//   - positive Roll moves +Y right toward -Z (rotation about forward).
// RTM applies local Roll, then Pitch, then Yaw. Named angles prevent callers from
// treating FVector3f.X/Y/Z as rotations around the matching world axes.
struct FRotator3f
{
    float Pitch = 0.0f;
    float Yaw = 0.0f;
    float Roll = 0.0f;

    constexpr FRotator3f() = default;
    constexpr FRotator3f(float InPitch, float InYaw, float InRoll)
        : Pitch(InPitch), Yaw(InYaw), Roll(InRoll)
    {
    }

    static constexpr FRotator3f ZeroRotator()
    {
        return FRotator3f{};
    }

    // Applies Local first, then Parent, producing a local-to-world rotation.
    static FRotator3f Compose(const FRotator3f& Local, const FRotator3f& Parent)
    {
        const rtm::quatf LocalToWorld = rtm::quat_normalize(
            rtm::quat_mul(Local.ToQuaternion(), Parent.ToQuaternion()));
        return FromQuaternion(LocalToWorld);
    }

    FRotator3f GetInverse() const
    {
        const rtm::quatf Q = ToQuaternion();
        const rtm::quatf Inverse = rtm::quat_set(
            -rtm::quat_get_x(Q), -rtm::quat_get_y(Q),
            -rtm::quat_get_z(Q),  rtm::quat_get_w(Q));
        return FromQuaternion(rtm::quat_normalize(Inverse));
    }

private:
    template <typename T>
    friend struct Math::TVector3;

    rtm::quatf ToQuaternion() const
    {
        constexpr float DegreesToRadians = 0.01745329251994329577f;
        return rtm::quat_normalize(rtm::quat_from_euler(
            Pitch * DegreesToRadians,
            Yaw * DegreesToRadians,
            Roll * DegreesToRadians));
    }

    static FRotator3f FromQuaternion(rtm::quatf Rotation)
    {
        // Extract Pitch/Yaw/Roll from the equivalent active rotation matrix.
        // At the Euler singularity, Roll is fixed to zero.
        const float X = rtm::quat_get_x(Rotation);
        const float Y = rtm::quat_get_y(Rotation);
        const float Z = rtm::quat_get_z(Rotation);
        const float W = rtm::quat_get_w(Rotation);

        const float R00 = 1.0f - 2.0f * (Y * Y + Z * Z);
        const float R01 = 2.0f * (X * Y - Z * W);
        const float R10 = 2.0f * (X * Y + Z * W);
        const float R11 = 1.0f - 2.0f * (X * X + Z * Z);
        const float R20 = 2.0f * (X * Z - Y * W);
        const float R21 = 2.0f * (Y * Z + X * W);
        const float R22 = 1.0f - 2.0f * (X * X + Y * Y);

        const float PitchRadians = std::asin(std::clamp(R20, -1.0f, 1.0f));
        float YawRadians = 0.0f;
        float RollRadians = 0.0f;
        if (std::abs(std::cos(PitchRadians)) > 1.0e-6f)
        {
            YawRadians = std::atan2(R10, R00);
            RollRadians = std::atan2(-R21, R22);
        }
        else
        {
            YawRadians = std::atan2(-R01, R11);
        }

        constexpr float RadiansToDegrees = 57.295779513082320876f;
        return FRotator3f(
            PitchRadians * RadiansToDegrees,
            YawRadians * RadiansToDegrees,
            RollRadians * RadiansToDegrees);
    }
};
