#include "RObject.h"

#include "Core.h"
#include "ObjectRuntime.h"
#include "ReflectionRegistry.h"
#include "TypeRegistration.h"
#include "Math/Vector2D.h"
#include "Math/Vector3D.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Matrix4x4.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Serialization.h"

namespace
{
    bool SerializeMatrix4x4f(FArchive& Ar, void* Value)
    {
        if (!Value)
        {
            Ar.SetError();
            return false;
        }
        FMatrix4x4f& Matrix = *static_cast<FMatrix4x4f*>(Value);
        for (float& Element : Matrix.Values)
            Ar << Element;
        return !Ar.IsError();
    }

    bool RegisterCoreMathValueTypes()
    {
#define REGISTER_REFLECTED_TYPE(Result) \
        do { if ((Result) == ETypeRegistrationResult::Failed) return false; } while (false)

        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FVector2f, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FVector2f, X, "X"),
            RREFLECT_PROPERTY(FVector2f, Y, "Y")));
        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FVector2d, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FVector2d, X, "X"),
            RREFLECT_PROPERTY(FVector2d, Y, "Y")));

        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FVector2f, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FVector2f, X, "X"),
            RREFLECT_PROPERTY(FVector2f, Y, "Y")));
        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FVector2d, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FVector2d, X, "X"),
            RREFLECT_PROPERTY(FVector2d, Y, "Y")));

        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FVector3f, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FVector3f, X, "X"),
            RREFLECT_PROPERTY(FVector3f, Y, "Y"),
            RREFLECT_PROPERTY(FVector3f, Z, "Z")));
        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FVector3d, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FVector3d, X, "X"),
            RREFLECT_PROPERTY(FVector3d, Y, "Y"),
            RREFLECT_PROPERTY(FVector3d, Z, "Z")));

        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FRotator3f, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FRotator3f, Pitch, "Pitch"),
            RREFLECT_PROPERTY(FRotator3f, Yaw, "Yaw"),
            RREFLECT_PROPERTY(FRotator3f, Roll, "Roll")));

        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FTransform3f, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FTransform3f, Translation, "Translation"),
            RREFLECT_PROPERTY(FTransform3f, Rotation, "Rotation"),
            RREFLECT_PROPERTY(FTransform3f, Scale, "Scale")));

        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FLinearColor, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FLinearColor, R, "R"),
            RREFLECT_PROPERTY(FLinearColor, G, "G"),
            RREFLECT_PROPERTY(FLinearColor, B, "B"),
            RREFLECT_PROPERTY(FLinearColor, A, "A")));
        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FColor, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FColor, R, "R"),
            RREFLECT_PROPERTY(FColor, G, "G"),
            RREFLECT_PROPERTY(FColor, B, "B"),
            RREFLECT_PROPERTY(FColor, A, "A")));

        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FIntPoint, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FIntPoint, X, "X"),
            RREFLECT_PROPERTY(FIntPoint, Y, "Y")));
        REGISTER_REFLECTED_TYPE(RREFLECT_TYPE_WITH_PROPERTIES(
            FIntRect, TELOS_CURRENT_MODULE_NAME, ETypeKind::Struct,
            RREFLECT_PROPERTY(FIntRect, Min, "Min"),
            RREFLECT_PROPERTY(FIntRect, Max, "Max")));

        REGISTER_REFLECTED_TYPE(RegisterReflectedTypeWithSerializer<FMatrix4x4f>(
            FString(TELOS_CURRENT_MODULE_NAME), ETypeKind::Struct,
            "FMatrix4x4f", &SerializeMatrix4x4f));

#undef REGISTER_REFLECTED_TYPE
        return true;
    }
}

class FRObjectModule : public IModuleInterface
{
public:
    bool PrepareModule() override
    {
        // Install built-in value types before automatic class contributions
        // are registered by the generated wrapper.
        FReflectionRegistry::Get();
        if (!RegisterCoreMathValueTypes())
        {
            TELOS_LOG(LogCore, Error, "[Engine_RObject] Failed to register Core math value types.");
            return false;
        }

        TELOS_LOG(LogCore, Info, "[Engine_RObject] Initializing object runtime...");
        return RegisterObjectRuntime(TELOS_CURRENT_MODULE_NAME);
    }

    bool StartupModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_RObject] Module started!");
        return true;
    }

    void ShutdownModule() override
    {
        TELOS_LOG(LogCore, Verbose, "[Engine_RObject] Module shutting down!");
    }
};

IMPLEMENT_MODULE(FRObjectModule)
