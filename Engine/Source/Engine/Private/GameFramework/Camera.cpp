#include "GameFramework/Camera.h"
#include "Serialization.h"

void WCamera::Serialize(FArchive& Ar)
{
    WObject::Serialize(Ar);

    Ar << Transform.Translation.X;
    Ar << Transform.Translation.Y;
    Ar << Transform.Translation.Z;
    Ar << Transform.Rotation.Pitch;
    Ar << Transform.Rotation.Yaw;
    Ar << Transform.Rotation.Roll;
    Ar << Transform.Scale.X;
    Ar << Transform.Scale.Y;
    Ar << Transform.Scale.Z;
    Ar << FieldOfView;
    Ar << NearClipPlane;
    Ar << FarClipPlane;
    Ar << bActive;
}
