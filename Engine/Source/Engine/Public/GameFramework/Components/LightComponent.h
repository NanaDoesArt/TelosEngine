#pragma once

#include "EngineAPI.h"
#include "GameFramework/Components/SceneComponent.h"
#include "Math/Math.h"

#include "LightComponent.generated.h"

#include <cstdint>

enum class ELightComponentType : uint8_t
{
    Directional,
    Point
};

// Immutable game-to-render snapshot. Kept free of component pointers and
// captured before the render-thread command is queued.
struct FLightComponentRenderData
{
    ELightComponentType Type = ELightComponentType::Directional;
    FVector3f Position = FVector3f::ZeroVector;
    FVector3f Direction = FVector3f(-1.0f, 0.0f, -0.25f);
    FVector3f Color = FVector3f(1.0f, 1.0f, 1.0f);
    float Intensity = 1.0f;
    float Radius = 10.0f;
    bool bEnabled = true;
};

RCLASS()
class Engine_API WLightComponent : public WSceneComponent
{
    GENERATED()

public:
    void Serialize(FArchive& Ar) override;
    void SetEnabled(bool bInEnabled);
    bool IsEnabled() const { return bEnabled; }

    void SetColor(const FVector3f& InColor);
    const FVector3f& GetColor() const { return Color; }

    void SetIntensity(float InIntensity);
    float GetIntensity() const { return Intensity; }

    FLightComponentRenderData GetRenderData() const;

protected:
    virtual ELightComponentType GetLightType() const
    {
        return ELightComponentType::Directional;
    }
    virtual float GetLightRadius() const { return 10.0f; }
    void MarkLightStateDirty();
    void OnRegister() override;
    void OnUnregister() override;
    void OnTransformUpdated() override;

private:
    FVector3f Color = FVector3f(1.0f, 1.0f, 1.0f);
    float Intensity = 1.0f;
    bool bEnabled = true;
};

RCLASS()
class Engine_API WDirectionalLightComponent final : public WLightComponent
{
    GENERATED()

protected:
    ELightComponentType GetLightType() const override
    {
        return ELightComponentType::Directional;
    }
};

RCLASS()
class Engine_API WPointLightComponent final : public WLightComponent
{
    GENERATED()

public:
    void Serialize(FArchive& Ar) override;
    void SetRadius(float InRadius);
    float GetRadius() const { return Radius; }

protected:
    ELightComponentType GetLightType() const override
    {
        return ELightComponentType::Point;
    }
    float GetLightRadius() const override { return Radius; }

private:
    float Radius = 10.0f;
};
