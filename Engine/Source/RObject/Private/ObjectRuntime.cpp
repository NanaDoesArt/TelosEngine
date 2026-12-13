#include "ObjectRuntime.h"
#include "Object/ObjectRegistry.h"
#include "Modules/ModuleManager.h"
#include "Logging/Log.h"
#include "ReflectionRegistry.h"

namespace
{
    // ==========================================================================
    // The object runtime.
    //
    // This is the only place where the module lifecycle meets object lifetime. Core sees
    // an IModuleRuntime and two strings; it never sees RObject, FObjectRegistry or packages.
    //
    // The runtime is a function-local static in this module. The manager removes the
    // registration before this module's library is freed, and never deletes the runtime.
    // ==========================================================================
    class FObjectRuntime final : public IModuleRuntime
    {
    public:
        void SetOwner(const FString& InOwner)
        {
            if (Owner.IsEmpty())
            {
                Owner = InOwner;
            }
        }

        const FString& GetOwner() const
        {
            return Owner;
        }

        bool OnModuleLoaded(const FString& ModuleName) override
        {
            // Package roots are created by each module's explicit
            // REGISTER_MODULE_PACKAGE contribution during startup, after this
            // notification and before reflected class contributions.
            return true;
        }

        bool CanDetachModule(const FString& ModuleName) override
        {
            // A native instance, its vtable, its destructor and its interface thunks are code
            // in the module's library. Keeping them alive after FreeDllHandle() would be a
            // use-after-unload. Until the runtime captures every reflected value into
            // engine-owned records, no module may detach.
            if (!bWarnedAboutDetach)
            {
                bWarnedAboutDetach = true;
                TELOS_LOG(
                    LogCore,
                    Warning,
                    "[ObjectRuntime] Hot detach is disabled: property capture is not implemented, "
                    "so '{}' must stay loaded.",
                    ModuleName.CStr()
                );
            }

            return false;
        }

        bool OnModuleTeardown(const FString& ModuleName, EModuleTeardownMode Mode) override
        {
            if (Mode == EModuleTeardownMode::Detach)
            {
                // Unreachable while CanDetachModule() returns false. Kept as a hard stop so a
                // future caller cannot free a library whose state was never captured.
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ObjectRuntime] Refusing to detach '{}' at teardown: capture support is missing.",
                    ModuleName.CStr()
                );
                return false;
            }

            FObjectRegistry& Registry = FObjectRegistry::Get();
            FReflectionRegistry& Reflection = FReflectionRegistry::Get();

            // Teardown is atomic: refuse before touching anything. Both preflights are
            // non-mutating, and releasing the package destroys objects owned by that module's package
            // and cannot be undone, so a module that either registry will refuse must keep its
            // objects as well. UnregisterModuleTypes() removes all of the module's types or
            // none, and CanUnregisterModuleClasses() mirrors what UnregisterModuleClasses()
            // will do, so these preflights and the commit below cannot disagree.
            if (!Reflection.CanUnregisterModuleTypes(ModuleName))
            {
                return false;
            }

            if (!Registry.CanUnregisterModuleClasses(ModuleName))
            {
                return false;
            }

            // Destroys the module's lifetime scope and refuses the unload if objects of this
            // module's classes survive in another module's scope.
            if (!Registry.ReleaseModuleObjects(ModuleName))
            {
                return false;
            }

            // FClassInfo points into reflection-owned FTypeInfo, so the runtime records must be
            // gone before the type metadata they point at is erased. This is the reverse of the
            // registration order in TObjectRegistrar.
            if (!Registry.UnregisterModuleClasses(ModuleName))
            {
                // Unreachable while the preflight above passes. Kept as a hard stop rather than
                // dropping class records after their types have already been removed.
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ObjectRuntime] Class teardown of '{}' failed after a successful preflight.",
                    ModuleName.CStr()
                );
                return false;
            }

            if (!Reflection.UnregisterModuleTypes(ModuleName))
            {
                // Unreachable while the preflight above passes: releasing objects registers
                // no types and adds no references. Kept as a hard stop rather than ignoring a
                // contract violation.
                return false;
            }

            if (ModuleName == Owner)
            {
                // Every module that can create objects depends on this module, so all of them
                // have unloaded by now. Only Core remains, and it owns no objects.
                Registry.Shutdown();
            }

            return true;
        }

        bool OnModuleReattached(const FString& ModuleName) override
        {
            // Unreachable while CanDetachModule() returns false.
            return true;
        }

    private:
        FString Owner;
        bool bWarnedAboutDetach = false;
    };

    FObjectRuntime& GetRuntime()
    {
        static FObjectRuntime Runtime;
        return Runtime;
    }
}

bool RegisterObjectRuntime(const char* OwnerModule)
{
    const FString Owner(OwnerModule ? OwnerModule : "UnknownModule");

    FObjectRuntime& Runtime = GetRuntime();
    Runtime.SetOwner(Owner);

    if (Runtime.GetOwner() != Owner)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRuntime] Already owned by '{}'; refusing a second registration from '{}'.",
            Runtime.GetOwner().CStr(),
            Owner.CStr()
        );
        return false;
    }

    if (!FModuleManager::Get().RegisterRuntime(Owner, &Runtime))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ObjectRuntime] Failed to register the object runtime."
        );

        return false;
    }
    return true;
}