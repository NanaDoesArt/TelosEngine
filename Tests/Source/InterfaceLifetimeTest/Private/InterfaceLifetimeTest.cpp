#include "RObject.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Modules/ModuleStartup.h"
#include "InterfaceTest.h"
#include "FunctionReflectionShared.h"

#include "Logging/Log.h"
#include "Object/ObjectRegistry.h"
#include "ReflectionRegistry.h"

#include <cstring>

namespace
{
    class FInterfaceLifetimeFeature final : public IInterfaceLifetimeFeature
    {
    public:
        int32_t GetFeatureValue() const override
        {
            return 0x5A17;
        }

        TSharedPtr<int32_t> CreateSharedValue() const override
        {
            return MakeShared<int32_t>(0x5A17);
        }
    };

    FInterfaceLifetimeFeature GInterfaceLifetimeFeature;

    bool RegisterInterfaceLifetimeFeature(const FString&)
    {
        return FModuleManager::Get().RegisterModularFeature(&GInterfaceLifetimeFeature);
    }

    REGISTER_MODULE_STARTUP(RegisterInterfaceLifetimeFeature)

    int32_t GUnregisterRetryAttempts = 0;

    bool RegisterFinalizeRetryProbe(const FString&)
    {
        return true;
    }

    // UnregisterAll makes two passes when other contributions are removed in
    // the first pass. Stay blocked through those two calls, then allow the next
    // FinalizeModule retry to complete.
    bool UnregisterFinalizeRetryProbe(const FString&)
    {
        ++GUnregisterRetryAttempts;
        return GUnregisterRetryAttempts >= 3;
    }
}

class FInterfaceLifetimeProbe
    : public RObject
    , public IInterfaceLifetimeProbe
{
    RCLASS_LEGACY(FInterfaceLifetimeProbe)
    RIMPLEMENTS(IInterfaceLifetimeProbe)

public:
    int32_t GetProbeValue() const override
    {
        return 0x1234;
    }
};

REGISTER_OBJECT_CLASS(FInterfaceLifetimeProbe)

class FInterfaceLifetimeModule : public IModuleInterface
{
public:
    bool PrepareModule() override
    {
        GUnregisterRetryAttempts = 0;
        FModuleClassRegistry::GetEntries(FString(TELOS_CURRENT_MODULE_NAME)).Add({
            &RegisterFinalizeRetryProbe,
            &UnregisterFinalizeRetryProbe
        });
        return true;
    }

    bool StartupModule() override
    {
        // This module compiled its own copy of FunctionReflectionShared.h. The Tests module
        // loaded first and owns FSharedFunctionObject, so registering it here must be accepted
        // as an agreeing duplicate. A Failed result means the two copies disagree about the
        // function list; a Registered result means the boot order assumption is broken.
        const EClassRegistrationResult SharedResult =
            FObjectRegistry::Get().RegisterClass<FSharedFunctionObject>(TELOS_CURRENT_MODULE_NAME);

        if (SharedResult != EClassRegistrationResult::AlreadyRegistered)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[InterfaceLifetimeTest] FSharedFunctionObject registered as a new class ({}), "
                "expected an agreeing duplicate from the Tests module.",
                static_cast<int32_t>(SharedResult)
            );
            return false;
        }

        const FTypeInfo* SharedType =
            FReflectionRegistry::Get().FindType<FSharedFunctionObject>();
        if (!SharedType || SharedType->Functions.Num() != 4)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[InterfaceLifetimeTest] FSharedFunctionObject has {}, expected 4 reflected functions.",
                SharedType ? SharedType->Functions.Num() : 0
            );
            return false;
        }

        const char* const ExpectedNames[] = { "Add", "Reset", "Touch", "GetValue" };
        for (int32_t Index = 0; Index < SharedType->Functions.Num(); ++Index)
        {
            if (SharedType->Functions[Index].Name != ExpectedNames[Index])
            {
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[InterfaceLifetimeTest] FSharedFunctionObject function {} is '{}', expected '{}'.",
                    Index,
                    SharedType->Functions[Index].Name.CStr(),
                    ExpectedNames[Index]
                );
                return false;
            }
        }

        if (SharedType->Functions[0].Parameters.Num() != 2 ||
            std::strcmp(
                SharedType->Functions[0].Parameters[0].TypeName
                    ? SharedType->Functions[0].Parameters[0].TypeName
                    : "",
                QualifiedTypeName<int32_t>()) != 0 ||
            !SharedType->Functions[1].bReturnsVoid ||
            !SharedType->Functions[3].bIsConst)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[InterfaceLifetimeTest] FSharedFunctionObject function signatures disagree with the "
                "shared header's expected shape."
            );
            return false;
        }

        return true;
    }

    void ShutdownModule() override
    {
        // The test feature is owned by this module and is removed by ModuleManager
        // before this module's image is released.
    }

    bool FinalizeModule() override
    {
        ++FinalizeAttempts;
        // A second author-finalization call is deliberately rejected. The
        // generated wrapper must remember the first success while contribution
        // unregistration is waiting for its retry.
        return FinalizeAttempts == 1;
    }

private:
    int32_t FinalizeAttempts = 0;
};

IMPLEMENT_MODULE(FInterfaceLifetimeModule)
