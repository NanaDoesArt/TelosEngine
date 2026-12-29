#pragma once

#include "CoreAPI.h"
#include "Modules/ModuleInterface.h"
#include "Modules/BootGraph.h"
#include "Modules/ModularFeature.h"
#include "Containers/String.h"
#include "Containers/Map.h"
#include "Containers/Array.h"
#include <atomic>
#include <cstdint>
#include <type_traits>
#include <mutex>

// One per leaseable module. State packs the live lease count in the low bits and
// a closed flag in the high bit; acquisitions and releases only touch this
// atomic word, so copying shared pointers never takes a lock or looks up a string.
struct FModuleLeaseRecord
{
    static constexpr uint32_t ClosedFlag = 0x80000000u;
    static constexpr uint32_t CountMask = 0x7fffffffu;

    explicit FModuleLeaseRecord(const FString& InName) : ModuleName(InName) {}

    FString ModuleName;
    std::atomic<uint32_t> State{0};
    bool bPermanent = false;
};

class Core_API FModuleManager
{
    public:
    static FModuleManager& Get();

    // Installs the executable-generated dependency manifest before any module is loaded.
    // The manifest is validated atomically and remains authoritative for this process.
    bool RegisterBootGraph(const FBootGraph& BootGraph);

    // Returns a host-owned lifecycle adapter, not the module's concrete C++ object.
    // Do not cast it to a module implementation type. Use a declared public API for
    // required dependencies or typed modular features for optional discovery.
    // After boot-graph registration, only modules declared in that manifest can load
    // until a separate dynamic-plugin manifest mechanism is introduced.
    IModuleInterface* LoadModule(const FString& ModuleName);

    // Destroy: unload the library and release the runtime state it produced.
    // Detach:  unload the library but keep the runtime state, for hot reload.
    //
    // Detach is refused before anything is touched when the module did not opt in, when a
    // runtime owns this module's implementation, or when any runtime cannot capture the
    // state. The default is the ordinary, permanent unload.
    bool UnloadModule(const FString& ModuleName, EModuleTeardownMode Mode = EModuleTeardownMode::Destroy);
    // Unloads non-resident modules in reverse load order. Resident modules remain
    // registered and mapped until process termination. Returns false on the first
    // module that cannot be safely unloaded; callers must keep global services alive
    // until true so a failed teardown can be retried.
    bool UnloadAllModules();

    bool IsModuleLoaded(const FString& ModuleName) const;
    EModuleLifetimePolicy GetModuleLifetimePolicy(const FString& ModuleName) const;

    // True while a module must not create new runtime state: it is stopping, has failed, or
    // its library is already gone but its detached representation remains.
    bool IsModuleUnloading(const FString& ModuleName) const;
    bool IsModuleDetached(const FString& ModuleName) const;

    // Registers an immortal, process-owned lease domain for metadata that has no
    // loadable module image (for example, intrinsic bootstrap types). It cannot
    // be unloaded; normal module names must use the records created by LoadModule.
    bool RegisterPermanentModuleLeaseDomain(const FString& DomainName);

    // Shared/weak handles use module leases to keep the originating image mapped
    // until both the managed object and its control block have been destroyed.
    int32_t GetModuleLeaseCount(const FString& ModuleName) const;

    // Counts modules that are loaded and started, whether built-in or dynamically mapped.
    int32_t GetLoadedModuleCount() const;

    // Counts every still-mapped non-resident module image, including failed or partially
    // torn-down records. A successful host shutdown must leave this at zero.
    int32_t GetRemainingNonResidentModuleCount() const;

    // ==========================================================================
    // Engine runtimes.
    //
    // A runtime is implemented by an engine module and materializes state on behalf of every
    // module. OwnerModule is that implementing module: the manager keeps the registration
    // callable until the owner's own teardown notification has run, then removes it before
    // FreeDllHandle. The manager never deletes a runtime; the owner does.
    //
    // Register from the runtime owner's engine-managed startup callback. It is a no-op for a runtime that is
    // already registered.
    // ==========================================================================
    bool RegisterRuntime(const FString& OwnerModule, IModuleRuntime* Runtime);

    // Publish an interface implementation from the calling module. The manager
    // records its owner from TELOS_CURRENT_MODULE_NAME at the call site and removes
    // all of that module's features as soon as shutdown begins.
    // ModuleId makes the owner context part of the template specialization so
    // two baked modules cannot COMDAT-merge calls with different module ownership.
    template <typename TFeature, uint64_t ModuleId = TELOS_CURRENT_MODULE_ID>
    bool RegisterModularFeature(TFeature* Feature)
    {
        static_assert(std::is_base_of<IModularFeature, TFeature>::value,
            "A modular feature implementation must derive from IModularFeature.");
        return Feature && RegisterModularFeatureInternal(
            FString(TELOS_CURRENT_MODULE_NAME),
            FString(TFeature::GetModularFeatureName()),
            Feature);
    }

    template <typename TFeature>
    TArray<TFeature*> GetModularFeatures() const
    {
        static_assert(std::is_base_of<IModularFeature, TFeature>::value,
            "A modular feature interface must derive from IModularFeature.");
        TArray<TFeature*> Result;
        const TArray<IModularFeature*> Features =
            GetModularFeaturesByName(FString(TFeature::GetModularFeatureName()));
        for (IModularFeature* Feature : Features)
        {
            Result.Add(static_cast<TFeature*>(Feature));
        }
        return Result;
    }
    void UnregisterRuntime(IModuleRuntime* Runtime);

    private:
    struct FModuleRecord
    {
        void* Handle = nullptr;
        IModuleInterface* Instance = nullptr;
        bool bBuiltIn = false;
        EModuleState State = EModuleState::Loading;
        EModuleLifetimePolicy LifetimePolicy = EModuleLifetimePolicy::Unknown;

        bool bShutdownExecuted = false;
        bool bShutdownFailed = false;
        bool bFinalizationExecuted = false;
        bool bUnloadInProgress = false;
    };

    struct FModularFeatureRecord
    {
        FString FeatureName;
        FString OwnerModule;
        IModularFeature* Feature = nullptr;
    };

    struct FRuntimeRecord
    {
        FString OwnerModule;
        IModuleRuntime* Runtime = nullptr;
        
        // Modules for which this runtime was asked to initialize state.
        // They must finish unloading before the runtime owner can unload.
        TArray<FString> ServicedModules;

        // Modules whose teardown callback completed successfully. Kept until the
        // module is fully unloaded so a later finalization retry does not repeat
        // destructive runtime work.
        TArray<FString> TornDownModules;
    };

    struct FUnloadGuard
    {
        FModuleManager& Manager;
        FString ModuleName;

        FUnloadGuard(FModuleManager& InManager, const FString& InModuleName)
            : Manager(InManager), ModuleName(InModuleName)
        {
        }

        ~FUnloadGuard()
        {
            if (FModuleRecord* Record = Manager.LoadedModules.Find(ModuleName))
            {
                Record->bUnloadInProgress = false;
            }
        }
    };
    
    friend class FModuleLease;

    bool RegisterModularFeatureInternal(const FString& OwnerModule, const FString& FeatureName, IModularFeature* Feature);
    TArray<IModularFeature*> GetModularFeaturesByName(const FString& FeatureName) const;
    bool UnloadModuleInternal(const FString& ModuleName, EModuleTeardownMode Mode);
    void RemoveServicedModule(const FString& ModuleName);
    bool HasServicedModules(const FString& OwnerModule,FString* OutFirstModule = nullptr) const;
    bool NotifyModuleLoaded(const FString& ModuleName);
    bool CanDetachModule(const FString& ModuleName) const;
    bool NotifyModuleTeardown(const FString& ModuleName, EModuleTeardownMode Mode);
    void RemoveRuntimesOwnedBy(const FString& ModuleName);
    void RemoveModularFeaturesOwnedBy(const FString& ModuleName);
    bool HasRuntimeOwnedBy(const FString& ModuleName) const;
    bool HasLoadedDependents(const FString& ModuleName, FString* OutFirstDependent = nullptr) const;

    mutable std::mutex ModuleLeaseMutex;
    TMap<FString, FModuleLeaseRecord*> ModuleLeaseRecords;
    TMap<FString, FModuleRecord> LoadedModules;
    TMap<FString, TArray<FString>> ModuleDependencies;
    TMap<FString, FGetModuleAPIFn> BuiltInModuleAPIs;
    bool bBootGraphRegistered = false;
    TArray<FRuntimeRecord> Runtimes;
    TArray<FModularFeatureRecord> ModularFeatures;
    TArray<FString> LoadOrder;
};
// A host-side pin on the module whose code may be required by an owned object's
// destructor or by EASTL's shared_ptr control-block finalizer.
class Core_API FModuleLease
{
public:
    FModuleLease() = default;
    explicit FModuleLease(const FString& ModuleName);
    FModuleLease(const FModuleLease& Other);
    FModuleLease& operator=(const FModuleLease& Other);
    FModuleLease(FModuleLease&& Other) noexcept;
    FModuleLease& operator=(FModuleLease&& Other) noexcept;
    ~FModuleLease();

    bool IsValid() const { return Record != nullptr; }
    void Reset();
    const FString& GetModuleName() const;

private:
    FModuleLeaseRecord* Record = nullptr;
};
