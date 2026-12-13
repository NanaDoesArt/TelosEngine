#pragma once
#include "Game.h"
#include "Core.h"
#include "Delegates/Delegate.h"
#include "GameFramework/WorldObject.h"
#include "Object/Object.h"
#include "GameObject.generated.h"

RCLASS()
class Game_API WGameObject : public WObject
{
    GENERATED()

public:
    DECLARE_EVENT_OneParam(WGameObject, FOnHealthChanged, float)
    FOnHealthChanged OnHealthChanged;

    WGameObject()
    {
        OnHealthChanged.Broadcast(Health);
        TELOS_LOG(LogCore, Info, "Entity created!");
    }
    
    RPROPERTY()
    int32 number = 10;
    
    RFUNCTION()
    float GetNumber();
    
    RFUNCTION()
    WGameObject* GetOwner(TFunction<bool(WGameObject*)>);
    

    float Health = 10.0f;

    void Test()
    {
        TELOS_LOG(LogCore, Info, "Game Entity Test");
        WGameObject* GEPtr = NewObject<WGameObject>(this);
        TArray<FString> Names = {"name 1", "name 2", "name 3"};
    }
};
