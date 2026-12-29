
#include "Modules/ModuleManager.h"
#include "HAL/PlatformProcess.h"
#include "Logging/Log.h"
#include <cstring>
#include <limits>
#include <utility>

namespace
{
    struct FModuleApiCallFailure {};

    bool TryAcquireModuleLease(FModuleLeaseRecord* Record)
    {
        if (!Record)
            return false;

        uint32_t State = Record->State.load(std::memory_order_acquire);
        for (;;)
        {
            if ((State & FModuleLeaseRecord::ClosedFlag) != 0)
                return false;

            const uint32_t Count = State & FModuleLeaseRecord::CountMask;
            if (Count == FModuleLeaseRecord::CountMask)
            {
                TELOS_LOG(LogCore, Error,
                    "[ModuleManager] Refused a module lease for '{}': lease count overflow.",
                    Record->ModuleName.CStr());
                return false;
            }

            if (Record->State.compare_exchange_weak(State, State + 1,
                    std::memory_order_acq_rel, std::memory_order_acquire))
            {
                return true;
            }
        }
    }

    void ReleaseModuleLeaseRecord(FModuleLeaseRecord* Record)
    {
        Record->State.fetch_sub(1, std::memory_order_acq_rel);
    }

    // Host-owned adapter: module authors still implement IModuleInterface, but the
    // manager only talks to this host-side object. Every call into the DLL is made
    // through the versioned POD function table, and destruction is paired in the DLL.
    class FModuleInstanceAdapter final : public IModuleInterface
    {
    public:
        FModuleInstanceAdapter(const FModuleAPIV1* InApi, void* InInstance)
            : Api(InApi), ModuleInstance(InInstance)
        {
        }

        ~FModuleInstanceAdapter() override
        {
            if (ModuleInstance && Api && Api->DestroyInstance)
            {
                Api->DestroyInstance(ModuleInstance);
                ModuleInstance = nullptr;
            }
        }

        bool StartupModule() override
        {
            return Api->Startup(ModuleInstance) != 0;
        }

        void ShutdownModule() override
        {
            if (Api->Shutdown(ModuleInstance) == 0)
            {
                throw FModuleApiCallFailure{};
            }
        }

        bool FinalizeModule() override
        {
            return Api->Finalize(ModuleInstance) != 0;
        }

        bool SupportsDetach() const override
        {
            return Api->SupportsDetach(ModuleInstance) != 0;
        }

    private:
        const FModuleAPIV1* Api = nullptr;
        void* ModuleInstance = nullptr;
    };

    // ModuleManager currently assumes that lifecycle operations are serialized.
    // Runtime callbacks must not recursively load/unload modules or modify the
    // runtime registration list.
    //
    // This is a reentrancy guard, not a thread-synchronization primitive.
    bool GIsDispatchingRuntimeCallbacks = false;

    class FRuntimeCallbackGuard
    {
    public:
        FRuntimeCallbackGuard()
            : bPreviousValue(GIsDispatchingRuntimeCallbacks)
        {
            GIsDispatchingRuntimeCallbacks = true;
        }

        ~FRuntimeCallbackGuard()
        {
            GIsDispatchingRuntimeCallbacks = bPreviousValue;
        }

        FRuntimeCallbackGuard(const FRuntimeCallbackGuard&) = delete;
        FRuntimeCallbackGuard& operator=(const FRuntimeCallbackGuard&) = delete;

    private:
        bool bPreviousValue;
    };
}

FModuleManager& FModuleManager::Get()
{
    static FModuleManager Instance;
    return Instance;
}

// ============================================================================
// Boot graph registration
// ============================================================================

bool FModuleManager::RegisterBootGraph(const FBootGraph& BootGraph)
{
    if (GIsDispatchingRuntimeCallbacks || LoadedModules.Num() != 0 || bBootGraphRegistered ||
        BootGraph.AbiVersion != TELOS_BOOT_GRAPH_ABI_VERSION ||
        BootGraph.StructSize < sizeof(FBootGraph) ||
        BootGraph.ModuleCount < 0 ||
        (BootGraph.ModuleCount > 0 && !BootGraph.Modules))
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Rejected an invalid or late boot dependency manifest.");
        return false;
    }

    TMap<FString, TArray<FString>> NewDependencies;
    TMap<FString, FGetModuleAPIFn> NewBuiltInModuleAPIs;
    TArray<FString> ModuleNames;

    for (int32_t ModuleIndex = 0; ModuleIndex < BootGraph.ModuleCount; ++ModuleIndex)
    {
        const FBootModule& Module = BootGraph.Modules[ModuleIndex];
        if (!Module.ModuleName || Module.DependencyCount < 0 ||
            (Module.DependencyCount > 0 && !Module.Dependencies))
        {
            TELOS_LOG(LogCore, Error,
                "[ModuleManager] Boot manifest contains an invalid module record at index {}.",
                ModuleIndex);
            return false;
        }

        const FString ModuleName(Module.ModuleName);
        if (ModuleName.IsEmpty() || NewDependencies.Contains(ModuleName))
        {
            TELOS_LOG(LogCore, Error,
                "[ModuleManager] Boot manifest contains an empty or duplicate module name '{}'.",
                ModuleName.CStr());
            return false;
        }

        TArray<FString> Dependencies;
        for (int32_t DependencyIndex = 0;
             DependencyIndex < Module.DependencyCount;
             ++DependencyIndex)
        {
            const char* DependencyName = Module.Dependencies[DependencyIndex];
            if (!DependencyName)
            {
                TELOS_LOG(LogCore, Error,
                    "[ModuleManager] Module '{}' has a null dependency name.",
                    ModuleName.CStr());
                return false;
            }

            const FString Dependency(DependencyName);
            if (Dependency.IsEmpty() || Dependency == ModuleName ||
                Dependencies.Contains(Dependency))
            {
                TELOS_LOG(LogCore, Error,
                    "[ModuleManager] Module '{}' has an empty, self, or duplicate dependency '{}'.",
                    ModuleName.CStr(),
                    Dependency.CStr());
                return false;
            }

            Dependencies.Add(Dependency);
        }

        if (Module.BuiltInAPI)
        {
            NewBuiltInModuleAPIs.Add(ModuleName, Module.BuiltInAPI);
        }

        ModuleNames.Add(ModuleName);
        NewDependencies.Add(ModuleName, Dependencies);
    }

    // The generated manifest is dependency-sorted. Validate that contract as well:
    // a dependency must be present and must precede its dependent in the load list.
    for (int32_t ModuleIndex = 0; ModuleIndex < ModuleNames.Num(); ++ModuleIndex)
    {
        const FString& ModuleName = ModuleNames[ModuleIndex];
        const TArray<FString>* Dependencies = NewDependencies.Find(ModuleName);
        if (!Dependencies)
        {
            return false;
        }

        for (const FString& Dependency : *Dependencies)
        {
            int32_t DependencyIndex = -1;
            for (int32_t CandidateIndex = 0;
                 CandidateIndex < ModuleNames.Num();
                 ++CandidateIndex)
            {
                if (ModuleNames[CandidateIndex] == Dependency)
                {
                    DependencyIndex = CandidateIndex;
                    break;
                }
            }

            if (DependencyIndex < 0 || DependencyIndex >= ModuleIndex)
            {
                TELOS_LOG(LogCore, Error,
                    "[ModuleManager] Boot manifest dependency '{}' for '{}' is missing or appears after its dependent.",
                    Dependency.CStr(),
                    ModuleName.CStr());
                return false;
            }
        }
    }

    ModuleDependencies = NewDependencies;
    BuiltInModuleAPIs = NewBuiltInModuleAPIs;
    bBootGraphRegistered = true;
    return true;
}

// ============================================================================
// Queries
// ============================================================================

bool FModuleManager::IsModuleLoaded(const FString& ModuleName) const
{
    const FModuleRecord* Record = LoadedModules.Find(ModuleName);

    return Record &&
        Record->State == EModuleState::Started &&
        (Record->bBuiltIn || Record->Handle != nullptr) &&
        Record->Instance != nullptr;
}

EModuleLifetimePolicy FModuleManager::GetModuleLifetimePolicy(const FString& ModuleName) const
{
    const FModuleRecord* Record = LoadedModules.Find(ModuleName);
    return Record ? Record->LifetimePolicy : EModuleLifetimePolicy::Unknown;
}

bool FModuleManager::IsModuleUnloading(const FString& ModuleName) const
{
    const FModuleRecord* Record = LoadedModules.Find(ModuleName);

    if (!Record)
    {
        return false;
    }

    switch (Record->State)
    {
        case EModuleState::Stopping:
        case EModuleState::Failed:
        case EModuleState::Detaching:
        case EModuleState::Detached:
        case EModuleState::Attaching:
            return true;

        default:
            return false;
    }
}

bool FModuleManager::IsModuleDetached(const FString& ModuleName) const
{
    const FModuleRecord* Record = LoadedModules.Find(ModuleName);

    return Record && Record->State == EModuleState::Detached;
}

bool FModuleManager::RegisterPermanentModuleLeaseDomain(const FString& DomainName)
{
    if (DomainName.IsEmpty() || LoadedModules.Find(DomainName))
        return false;

    std::lock_guard<std::mutex> Lock(ModuleLeaseMutex);
    if (FModuleLeaseRecord** Existing = ModuleLeaseRecords.Find(DomainName))
        return (*Existing)->bPermanent;

    FModuleLeaseRecord* Record = new FModuleLeaseRecord(DomainName);
    Record->bPermanent = true;
    ModuleLeaseRecords.Add(DomainName, Record);
    return true;
}

int32_t FModuleManager::GetModuleLeaseCount(const FString& ModuleName) const
{
    std::lock_guard<std::mutex> Lock(ModuleLeaseMutex);
    const FModuleLeaseRecord* const* Record = ModuleLeaseRecords.Find(ModuleName);
    return (Record && *Record)
        ? static_cast<int32_t>((*Record)->State.load(std::memory_order_relaxed)
            & FModuleLeaseRecord::CountMask)
        : 0;
}

FModuleLease::FModuleLease(const FString& InModuleName)
{
    if (InModuleName.IsEmpty())
        return;

    FModuleManager& Manager = FModuleManager::Get();
    std::lock_guard<std::mutex> Lock(Manager.ModuleLeaseMutex);
    FModuleLeaseRecord** Candidate = Manager.ModuleLeaseRecords.Find(InModuleName);
    if (Candidate && *Candidate && TryAcquireModuleLease(*Candidate))
        Record = *Candidate;
}

FModuleLease::FModuleLease(const FModuleLease& Other)
{
    if (Other.Record && TryAcquireModuleLease(Other.Record))
        Record = Other.Record;
}

FModuleLease& FModuleLease::operator=(const FModuleLease& Other)
{
    if (this != &Other)
    {
        Reset();
        if (Other.Record && TryAcquireModuleLease(Other.Record))
            Record = Other.Record;
    }
    return *this;
}

FModuleLease::FModuleLease(FModuleLease&& Other) noexcept
    : Record(Other.Record)
{
    Other.Record = nullptr;
}

FModuleLease& FModuleLease::operator=(FModuleLease&& Other) noexcept
{
    if (this != &Other)
    {
        Reset();
        Record = Other.Record;
        Other.Record = nullptr;
    }
    return *this;
}

FModuleLease::~FModuleLease()
{
    Reset();
}

void FModuleLease::Reset()
{
    if (Record)
    {
        ReleaseModuleLeaseRecord(Record);
        Record = nullptr;
    }
}

const FString& FModuleLease::GetModuleName() const
{
    static const FString EmptyName;
    return Record ? Record->ModuleName : EmptyName;
}

int32_t FModuleManager::GetLoadedModuleCount() const
{
    int32_t Count = 0;

    for (const FString& ModuleName : LoadOrder)
    {
        if (IsModuleLoaded(ModuleName))
        {
            ++Count;
        }
    }

    return Count;
}

int32_t FModuleManager::GetRemainingNonResidentModuleCount() const
{
    int32_t Count = 0;

    // LoadOrder also tracks failed loads after their runtime notification or startup
    // was entered. Count mapped records, not only Started modules: a failed teardown
    // must be visible to the host after Launch returns.
    for (const FString& ModuleName : LoadOrder)
    {
        const FModuleRecord* Record = LoadedModules.Find(ModuleName);
        if (Record &&
            Record->Handle != nullptr &&
            Record->LifetimePolicy != EModuleLifetimePolicy::Resident)
        {
            ++Count;
        }
    }

    return Count;
}

// ============================================================================
// Runtime registration
// ============================================================================

bool FModuleManager::RegisterRuntime(
    const FString& OwnerModule,
    IModuleRuntime* Runtime)
{
    if (GIsDispatchingRuntimeCallbacks)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Runtime registration rejected during a runtime callback."
        );
        return false;
    }

    if (OwnerModule.IsEmpty() || !Runtime)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Invalid runtime registration."
        );
        return false;
    }

    FModuleRecord* OwnerRecord = LoadedModules.Find(OwnerModule);

    // Runtime registration belongs in the implementing module's
    // engine-managed startup callback.
    if (!OwnerRecord ||
        OwnerRecord->State != EModuleState::Loading ||
        !OwnerRecord->Instance)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Runtime owner '{}' is not in its registration phase.",
            OwnerModule.CStr()
        );
        return false;
    }

    // Idempotent registration of the same runtime.
    for (const FRuntimeRecord& Existing : Runtimes)
    {
        if (Existing.Runtime == Runtime)
        {
            return Existing.OwnerModule == OwnerModule;
        }

        if (Existing.OwnerModule == OwnerModule)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Module '{}' already owns a different runtime.",
                OwnerModule.CStr()
            );
            return false;
        }
    }
    

    Runtimes.Add({ OwnerModule, Runtime, {} });

    TELOS_LOG(
        LogCore,
        Info,
        "[ModuleManager] Registered runtime owned by '{}'.",
        OwnerModule.CStr()
    );

    return true;
}

bool FModuleManager::RegisterModularFeatureInternal(
    const FString& OwnerModule,
    const FString& FeatureName,
    IModularFeature* Feature)
{
    if (GIsDispatchingRuntimeCallbacks || FeatureName.IsEmpty() || !Feature)
    {
        TELOS_LOG(LogCore, Error, "[ModuleManager] Invalid modular feature registration.");
        return false;
    }

    const FModuleRecord* OwnerRecord = LoadedModules.Find(OwnerModule);
    if (!OwnerRecord ||
        !OwnerRecord->Instance ||
        (OwnerRecord->State != EModuleState::Loading &&
         OwnerRecord->State != EModuleState::Started))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Feature provider '{}' is not in a registration-capable state.",
            OwnerModule.CStr()
        );
        return false;
    }

    for (const FModularFeatureRecord& Existing : ModularFeatures)
    {
        if (Existing.Feature == Feature)
        {
            return Existing.OwnerModule == OwnerModule &&
                Existing.FeatureName == FeatureName;
        }
    }

    ModularFeatures.Add({ FeatureName, OwnerModule, Feature });
    return true;
}

TArray<IModularFeature*> FModuleManager::GetModularFeaturesByName(
    const FString& FeatureName) const
{
    TArray<IModularFeature*> Result;
    for (const FModularFeatureRecord& Entry : ModularFeatures)
    {
        if (Entry.FeatureName == FeatureName && Entry.Feature)
        {
            Result.Add(Entry.Feature);
        }
    }
    return Result;
}

void FModuleManager::RemoveModularFeaturesOwnedBy(const FString& ModuleName)
{
    for (int32_t Index = ModularFeatures.Num() - 1; Index >= 0; --Index)
    {
        if (ModularFeatures[Index].OwnerModule == ModuleName)
        {
            ModularFeatures.RemoveAt(Index);
        }
    }
}

void FModuleManager::UnregisterRuntime(IModuleRuntime* Runtime)
{
    if (!Runtime)
    {
        return;
    }

    if (GIsDispatchingRuntimeCallbacks)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Runtime unregistration rejected during a runtime callback."
        );
        return;
    }

    for (int32_t Index = Runtimes.Num() - 1; Index >= 0; --Index)
    {
        if (Runtimes[Index].Runtime == Runtime)
        {
            Runtimes.RemoveAt(Index);
            return;
        }
    }
}

void FModuleManager::RemoveRuntimesOwnedBy(const FString& ModuleName)
{
    for (int32_t Index = Runtimes.Num() - 1; Index >= 0; --Index)
    {
        if (Runtimes[Index].OwnerModule == ModuleName)
        {
            Runtimes.RemoveAt(Index);
        }
    }
}

void FModuleManager::RemoveServicedModule(const FString& ModuleName)
{
    for (FRuntimeRecord& Runtime : Runtimes)
    {
        Runtime.ServicedModules.Remove(ModuleName);
        Runtime.TornDownModules.Remove(ModuleName);
    }
}

bool FModuleManager::HasServicedModules(
    const FString& OwnerModule,
    FString* OutFirstModule
) const
{
    for (const FRuntimeRecord& Runtime : Runtimes)
    {
        if (Runtime.OwnerModule != OwnerModule)
        {
            continue;
        }

        for (const FString& ServicedModule : Runtime.ServicedModules)
        {
            // Failed and detached records count too: their DLL or runtime
            // representation still requires the runtime to remain alive.
            if (LoadedModules.Find(ServicedModule))
            {
                if (OutFirstModule)
                {
                    *OutFirstModule = ServicedModule;
                }

                return true;
            }
        }
    }

    return false;
}

bool FModuleManager::HasLoadedDependents(
    const FString& ModuleName,
    FString* OutFirstDependent) const
{
    // Inspect the records directly rather than LoadOrder: the module whose
    // StartupModule() is currently executing has a mapped record before it is
    // appended to the completed load order.
    for (const auto& Entry : LoadedModules)
    {
        const FString& CandidateName = Entry.first;
        const FModuleRecord& Candidate = Entry.second;
        if (CandidateName == ModuleName || (!Candidate.Handle && !Candidate.bBuiltIn))
        {
            continue;
        }

        const TArray<FString>* Dependencies = ModuleDependencies.Find(CandidateName);
        if (!Dependencies || !Dependencies->Contains(ModuleName))
        {
            continue;
        }

        if (OutFirstDependent)
        {
            *OutFirstDependent = CandidateName;
        }
        return true;
    }

    return false;
}

bool FModuleManager::HasRuntimeOwnedBy(const FString& ModuleName) const
{
    for (const FRuntimeRecord& Runtime : Runtimes)
    {
        if (Runtime.OwnerModule == ModuleName)
        {
            return true;
        }
    }

    return false;
}

// ============================================================================
// Runtime notifications
// ============================================================================

bool FModuleManager::NotifyModuleLoaded(const FString& ModuleName)
{
    FRuntimeCallbackGuard CallbackGuard;

    // A new load/reattach starts a new runtime lifetime for this module. Any
    // successful teardown marker from its previous lifetime must not suppress
    // cleanup of state created by this one.
    for (FRuntimeRecord& Runtime : Runtimes)
    {
        Runtime.TornDownModules.Remove(ModuleName);
    }

    // Copy the records so no reference into Runtimes survives an external
    // callback. Registration changes are rejected while dispatching.
    const TArray<FRuntimeRecord> RuntimeSnapshot = Runtimes;

    for (const FRuntimeRecord& Entry : RuntimeSnapshot)
    {
        if (!Entry.Runtime)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Encountered a null runtime registration."
            );
            return false;
        }

        // The runtime's own module creates its own scope during
        // RegisterObjectRuntime(). It must not receive this notification.
        if (Entry.OwnerModule == ModuleName)
        {
            continue;
        }

        // Record the relationship before invoking external code.
        // Even if OnModuleLoaded() fails partway through, the failed module
        // must be cleaned up before this runtime can disappear.
        for (FRuntimeRecord& Registered : Runtimes)
        {
            if (Registered.OwnerModule == Entry.OwnerModule &&
                Registered.Runtime == Entry.Runtime)
            {
                if (!Registered.ServicedModules.Contains(ModuleName))
                {
                    Registered.ServicedModules.Add(ModuleName);
                }

                break;
            }
        }

        bool bSuccess = false;

        try
        {
            bSuccess = Entry.Runtime->OnModuleLoaded(ModuleName);
        }
        catch (...)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Runtime owned by '{}' threw while "
                "processing module '{}'.",
                Entry.OwnerModule.CStr(),
                ModuleName.CStr()
            );
        }

        if (!bSuccess)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Runtime owned by '{}' rejected module '{}'.",
                Entry.OwnerModule.CStr(),
                ModuleName.CStr()
            );
            return false;
        }
    }

    return true;
}

bool FModuleManager::CanDetachModule(const FString& ModuleName) const
{
    const FModuleRecord* Record = LoadedModules.Find(ModuleName);

    if (!Record ||
        !Record->Instance ||
        !Record->Instance->SupportsDetach())
    {
        return false;
    }

    FRuntimeCallbackGuard CallbackGuard;

    for (const FRuntimeRecord& Entry : Runtimes)
    {
        if (!Entry.Runtime)
        {
            return false;
        }

        bool bCanDetach = false;

        try
        {
            bCanDetach = Entry.Runtime->CanDetachModule(ModuleName);
        }
        catch (...)
        {
            bCanDetach = false;
        }

        if (!bCanDetach)
        {
            return false;
        }
    }

    return true;
}

bool FModuleManager::NotifyModuleTeardown(
    const FString& ModuleName,
    EModuleTeardownMode Mode)
{
    FRuntimeCallbackGuard CallbackGuard;

    // Copy the records so no reference into Runtimes survives an external
    // callback. Registration changes are rejected while dispatching.
    const TArray<FRuntimeRecord> RuntimeSnapshot = Runtimes;

    bool bAllSucceeded = true;

    // Notify only runtimes that could have state for this module: runtimes that
    // serviced it during load, plus the runtime implemented by the module itself.
    // Successful callbacks are remembered independently so a later runtime
    // failure does not make already-completed teardown run a second time.
    for (const FRuntimeRecord& Entry : RuntimeSnapshot)
    {
        const bool bIsOwner = Entry.OwnerModule == ModuleName;
        const bool bWasServiced = Entry.ServicedModules.Contains(ModuleName);

        if (!bIsOwner && !bWasServiced)
        {
            continue;
        }

        if (Entry.TornDownModules.Contains(ModuleName))
        {
            continue;
        }

        if (!Entry.Runtime)
        {
            bAllSucceeded = false;
            continue;
        }

        bool bSuccess = false;

        try
        {
            bSuccess = Entry.Runtime->OnModuleTeardown(ModuleName, Mode);
        }
        catch (...)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Runtime owned by '{}' threw while "
                "tearing down module '{}'.",
                Entry.OwnerModule.CStr(),
                ModuleName.CStr()
            );
        }

        if (bSuccess)
        {
            // Update the live record, not the snapshot. The callback guard
            // guarantees the registration list cannot change during dispatch.
            for (FRuntimeRecord& Registered : Runtimes)
            {
                if (Registered.Runtime == Entry.Runtime &&
                    Registered.OwnerModule == Entry.OwnerModule)
                {
                    if (!Registered.TornDownModules.Contains(ModuleName))
                    {
                        Registered.TornDownModules.Add(ModuleName);
                    }
                    break;
                }
            }
        }
        else
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Runtime owned by '{}' could not "
                "complete teardown of '{}'.",
                Entry.OwnerModule.CStr(),
                ModuleName.CStr()
            );

            bAllSucceeded = false;
        }
    }

    return bAllSucceeded;
}

// ============================================================================
// Loading
// ============================================================================

IModuleInterface* FModuleManager::LoadModule(const FString& ModuleName)
{
    if (GIsDispatchingRuntimeCallbacks)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Module loading rejected during a runtime callback."
        );
        return nullptr;
    }

    if (ModuleName.IsEmpty())
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Cannot load a module with an empty name."
        );
        return nullptr;
    }

    if (FModuleRecord* Existing = LoadedModules.Find(ModuleName))
    {
        switch (Existing->State)
        {
            case EModuleState::Started:
                return Existing->Instance;

            case EModuleState::Loading:
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ModuleManager] Recursive load rejected for '{}'.",
                    ModuleName.CStr()
                );
                return nullptr;

            case EModuleState::Stopping:
            case EModuleState::Detaching:
            case EModuleState::Attaching:
                TELOS_LOG(
                    LogCore,
                    Warning,
                    "[ModuleManager] Cannot load '{}' during a lifecycle transition.",
                    ModuleName.CStr()
                );
                return nullptr;

            case EModuleState::Failed:
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ModuleManager] Previous load of '{}' failed. "
                    "Unload it before attempting another load.",
                    ModuleName.CStr()
                );
                return nullptr;

            case EModuleState::Detached:
                TELOS_LOG(
                    LogCore,
                    Error,
                    "[ModuleManager] Reattachment of '{}' is not implemented yet.",
                    ModuleName.CStr()
                );
                return nullptr;
        }
    }

    // Once a boot manifest is installed, only its declared module closure may
    // be loaded. The generated boot order handles normal startup sequencing;
    // explicit nested loads remain supported for modules already in that closure.
    if (bBootGraphRegistered && !ModuleDependencies.Contains(ModuleName))
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Cannot load '{}': it is not declared in the boot dependency manifest.",
            ModuleName.CStr());
        return nullptr;
    }

    const FGetModuleAPIFn* BuiltInAPI = BuiltInModuleAPIs.Find(ModuleName);
    const bool bBuiltIn = BuiltInAPI != nullptr;
    FString DllLoadError;
    void* Handle = bBuiltIn ? nullptr : FPlatformProcess::GetDllHandle(ModuleName, &DllLoadError);

    if (!bBuiltIn && !Handle)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Failed to load shared library '{}': {}.",
            ModuleName.CStr(),
            DllLoadError.IsEmpty() ? "no platform loader diagnostic was available" : DllLoadError.CStr()
        );
        return nullptr;
    }

    // Insert the record before calling runtime code. The module is already
    // mapped, so static initialization may have run, but the engine now has
    // a stable identity for the module.
    FModuleRecord NewRecord;
    NewRecord.Handle = Handle;
    NewRecord.Instance = nullptr;
    NewRecord.bBuiltIn = bBuiltIn;
    NewRecord.State = EModuleState::Loading;

    LoadedModules.Add(ModuleName, NewRecord);
    {
        std::lock_guard<std::mutex> Lock(ModuleLeaseMutex);
        ModuleLeaseRecords.Add(ModuleName, new FModuleLeaseRecord(ModuleName));
    }

    bool bRuntimeNotificationAttempted = false;

    auto MarkFailed = [&](bool bStartupWasEntered)
    {
        {
            std::lock_guard<std::mutex> Lock(ModuleLeaseMutex);
            if (FModuleLeaseRecord** LeaseRecord = ModuleLeaseRecords.Find(ModuleName))
            {
                if (*LeaseRecord)
                {
                    (*LeaseRecord)->State.fetch_or(
                        FModuleLeaseRecord::ClosedFlag, std::memory_order_acq_rel);
                }
            }
        }
        if (FModuleRecord* Record = LoadedModules.Find(ModuleName))
        {
            Record->State = EModuleState::Failed;

            // If failure happened before StartupModule(), there is no
            // author startup state to shut down.
            if (!bStartupWasEntered)
            {
                Record->bShutdownExecuted = true;
            }
        }

        // A module that fails before its startup entry point is entered must undo
        // any runtime state established by NotifyModuleLoaded(). Mark it Failed
        // first so runtime cleanup observes the correct transition state. If
        // startup was entered, normal unload ordering performs shutdown first.
        if (bRuntimeNotificationAttempted && !bStartupWasEntered)
        {
            NotifyModuleTeardown(ModuleName, EModuleTeardownMode::Destroy);
        }

        // Add only after the load attempt has finished. Nested dependencies
        // loaded during StartupModule() must precede this module in LoadOrder.
        if (!LoadOrder.Contains(ModuleName))
        {
            LoadOrder.Add(ModuleName);
        }
    };

    // If the binary cannot provide a trustworthy ABI table, its lifetime is
    // unknown. Pin it for the process rather than guessing that it is unloadable.
    auto MarkAbiFailure = [&]()
    {
        if (FModuleRecord* Record = LoadedModules.Find(ModuleName))
        {
            Record->LifetimePolicy = EModuleLifetimePolicy::Resident;
        }
        MarkFailed(false);
    };

    FGetModuleAPIFn GetModuleApi = bBuiltIn
        ? *BuiltInAPI
        : reinterpret_cast<FGetModuleAPIFn>(
            FPlatformProcess::GetDllExport(Handle, "TelosGetModuleAPI")
        );

    if (!GetModuleApi)
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] TelosGetModuleAPI() export not found in '{}'.",
            ModuleName.CStr());
        MarkAbiFailure();
        return nullptr;
    }

    const FModuleAPIV1* Api = nullptr;
    try
    {
        Api = GetModuleApi(TELOS_MODULE_ABI_VERSION);
    }
    catch (...)
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Module API query threw for '{}'.",
            ModuleName.CStr());
        MarkAbiFailure();
        return nullptr;
    }

    if (!Api ||
        Api->AbiVersion != TELOS_MODULE_ABI_VERSION ||
        Api->StructSize < sizeof(FModuleAPIV1) ||
        !Api->ModuleName ||
        std::strcmp(Api->ModuleName, ModuleName.CStr()) != 0 ||
        !Api->CreateInstance ||
        !Api->DestroyInstance ||
        !Api->Startup ||
        !Api->Shutdown ||
        !Api->Finalize ||
        !Api->SupportsDetach)
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Module '{}' returned an incompatible or incomplete API table.",
            ModuleName.CStr());
        MarkAbiFailure();
        return nullptr;
    }

    if ((bBuiltIn && Api->LifetimePolicy != TELOS_MODULE_LIFETIME_RESIDENT) ||
        (Api->LifetimePolicy != TELOS_MODULE_LIFETIME_RESIDENT &&
         Api->LifetimePolicy != TELOS_MODULE_LIFETIME_UNLOADABLE &&
         Api->LifetimePolicy != TELOS_MODULE_LIFETIME_RELOADABLE))
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Module '{}' returned an invalid lifetime policy.",
            ModuleName.CStr());
        MarkAbiFailure();
        return nullptr;
    }

    FModuleRecord* ApiRecord = LoadedModules.Find(ModuleName);
    if (!ApiRecord || ApiRecord->Handle != Handle || ApiRecord->bBuiltIn != bBuiltIn)
    {
        MarkAbiFailure();
        return nullptr;
    }
    // Once the table is validated, its policy is trustworthy even if instance
    // creation later fails. This allows safe cleanup of failed unloadable modules.
    ApiRecord->LifetimePolicy = static_cast<EModuleLifetimePolicy>(Api->LifetimePolicy);

    // Do not publish a module to engine runtimes until its ABI and lifetime
    // contract have been validated. This must still precede StartupModule(),
    // because runtimes prepare per-module state before author startup runs.
    bRuntimeNotificationAttempted = true;
    if (!NotifyModuleLoaded(ModuleName))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Runtime initialization failed for '{}'.",
            ModuleName.CStr()
        );

        MarkFailed(false);
        return nullptr;
    }

    void* ModuleObject = nullptr;
    try
    {
        ModuleObject = Api->CreateInstance();
    }
    catch (...)
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Module '{}' threw while creating its implementation.",
            ModuleName.CStr());
        MarkFailed(false);
        return nullptr;
    }

    if (!ModuleObject)
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Module '{}' failed to create its implementation.",
            ModuleName.CStr());
        MarkFailed(false);
        return nullptr;
    }

    IModuleInterface* ModuleInstance = nullptr;
    try
    {
        ModuleInstance = new FModuleInstanceAdapter(Api, ModuleObject);
    }
    catch (...)
    {
        Api->DestroyInstance(ModuleObject);
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Failed to allocate the host adapter for '{}'.",
            ModuleName.CStr());
        MarkFailed(false);
        return nullptr;
    }

    FModuleRecord* Record = LoadedModules.Find(ModuleName);

    if (!Record || Record->Handle != Handle || Record->bBuiltIn != bBuiltIn)
    {
        delete ModuleInstance;
        TELOS_LOG(LogCore, Fatal,
            "[ModuleManager] Module record disappeared during creation of '{}'.",
            ModuleName.CStr());
        return nullptr;
    }

    Record->Instance = ModuleInstance;

    bool bStarted = false;

    try
    {
        // The wrapper performs:
        // PrepareModule()
        // FModuleClassRegistry::RegisterAll()
        // ModuleClass::StartupModule()
        bStarted = ModuleInstance->StartupModule();
    }
    catch (...)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] StartupModule() threw for '{}'.",
            ModuleName.CStr()
        );
    }

    Record = LoadedModules.Find(ModuleName);

    if (!Record || Record->Handle != Handle || Record->bBuiltIn != bBuiltIn || Record->Instance != ModuleInstance)
    {
        TELOS_LOG(
            LogCore,
            Fatal,
            "[ModuleManager] Module record changed during startup of '{}'.",
            ModuleName.CStr()
        );

        return nullptr;
    }

    if (!bStarted)
    {
        // A startup callback may have registered features before a later
        // callback or reflected contribution failed. Failed modules are not
        // discoverable, even though their image remains mapped for cleanup.
        RemoveModularFeaturesOwnedBy(ModuleName);

        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Startup failed for '{}'. "
            "The DLL is retained for safe cleanup.",
            ModuleName.CStr()
        );

        MarkFailed(true);
        return nullptr;
    }

    Record->State = EModuleState::Started;

    if (!LoadOrder.Contains(ModuleName))
    {
        LoadOrder.Add(ModuleName);
    }

    TELOS_LOG(
        LogCore,
        Info,
        "[ModuleManager] Loaded module '{}'.",
        ModuleName.CStr()
    );

    return ModuleInstance;
}

// ============================================================================
// Unloading
// ============================================================================

bool FModuleManager::UnloadModule(
    const FString& ModuleName,
    EModuleTeardownMode Mode)
{
    return UnloadModuleInternal(ModuleName, Mode);
}

bool FModuleManager::UnloadModuleInternal(
    const FString& ModuleName,
    EModuleTeardownMode Mode)
{
    if (GIsDispatchingRuntimeCallbacks)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Module unloading rejected during a runtime callback."
        );
        return false;
    }

    FModuleRecord* InitialRecord = LoadedModules.Find(ModuleName);

    if (!InitialRecord)
    {
        return false;
    }

    FString BlockingDependent;
    if (HasLoadedDependents(ModuleName, &BlockingDependent))
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Cannot unload '{}': loaded module '{}' depends on it.",
            ModuleName.CStr(),
            BlockingDependent.CStr());
        return false;
    }

    // Resident modules provide process-wide services or host execution. They remain
    // mapped until the operating system tears down the process, even during orderly
    // engine shutdown. UnloadAllModules() deliberately skips them.
    if (InitialRecord->LifetimePolicy == EModuleLifetimePolicy::Resident)
    {
        TELOS_LOG(LogCore, Warning,
            "[ModuleManager] Refusing to unload resident module '{}' while the host process is alive.",
            ModuleName.CStr());
        return false;
    }

    if (InitialRecord->LifetimePolicy == EModuleLifetimePolicy::Unknown && InitialRecord->Instance)
    {
        TELOS_LOG(LogCore, Error,
            "[ModuleManager] Refusing to unload '{}' because its lifetime policy is unknown.",
            ModuleName.CStr());
        return false;
    }

    if (InitialRecord->bUnloadInProgress)
    {
        TELOS_LOG(
            LogCore,
            Warning,
            "[ModuleManager] Recursive unload rejected for '{}'.",
            ModuleName.CStr()
        );
        return false;
    }

    if (InitialRecord->State == EModuleState::Loading)
    {
        TELOS_LOG(
            LogCore,
            Warning,
            "[ModuleManager] Cannot unload '{}' while it is loading.",
            ModuleName.CStr()
        );
        return false;
    }

    if (InitialRecord->State == EModuleState::Detached ||
        InitialRecord->State == EModuleState::Attaching ||
        InitialRecord->State == EModuleState::Detaching)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Invalid unload transition for '{}'.",
            ModuleName.CStr()
        );
        return false;
    }

    // Detach is deliberately disabled until the module wrapper supports
    // registration -> rehydration -> author startup as separate phases.
    //
    // Preflight remains available so we can later enable it without changing
    // the ordinary Destroy lifecycle.
    if (Mode == EModuleTeardownMode::Detach)
    {
        if (!CanDetachModule(ModuleName))
        {
            TELOS_LOG(
                LogCore,
                Warning,
                "[ModuleManager] Module '{}' rejected hot detach.",
                ModuleName.CStr()
            );
            return false;
        }

        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Hot detach is not enabled yet. "
            "The reattachment lifecycle is not implemented."
        );
        return false;
    }

    // A runtime must outlive every module whose state it services.
    // Its own prerequisites are not consumers and do not block its unload.
    if (HasRuntimeOwnedBy(ModuleName))
    {
        FString BlockingModule;

        if (HasServicedModules(ModuleName, &BlockingModule))
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Cannot unload runtime owner '{}' while "
                "serviced module '{}' is still loaded.",
                ModuleName.CStr(),
                BlockingModule.CStr()
            );

            return false;
        }
    }

    // Close lease acquisition and inspect the outstanding count under the same
    // lock. A pointer cannot appear between the count check and unload transition.
    {
        std::lock_guard<std::mutex> Lock(ModuleLeaseMutex);
        InitialRecord = LoadedModules.Find(ModuleName);
        if (!InitialRecord || InitialRecord->bUnloadInProgress)
        {
            return false;
        }

        FModuleLeaseRecord** LeaseRecordRef = ModuleLeaseRecords.Find(ModuleName);
        FModuleLeaseRecord* LeaseRecord = LeaseRecordRef ? *LeaseRecordRef : nullptr;
        const uint32_t LeaseCount = LeaseRecord
            ? LeaseRecord->State.load(std::memory_order_acquire)
                & FModuleLeaseRecord::CountMask
            : 0;
        if (LeaseCount > 0)
        {
            TELOS_LOG(LogCore, Error,
                "[ModuleManager] Cannot unload '{}': {} shared/weak ownership lease(s) remain.",
                ModuleName.CStr(),
                LeaseCount);
            return false;
        }

        if (LeaseRecord)
        {
            LeaseRecord->State.fetch_or(
                FModuleLeaseRecord::ClosedFlag, std::memory_order_acq_rel);
        }
        InitialRecord->bUnloadInProgress = true;
    }
    FUnloadGuard UnloadGuard(*this, ModuleName);

    // Copy values before invoking external module code. Never keep a pointer
    // into LoadedModules across a callback.
    IModuleInterface* Instance = InitialRecord->Instance;
    void* Handle = InitialRecord->Handle;

    if (!Handle)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Module '{}' has no valid DLL handle.",
            ModuleName.CStr()
        );
        return false;
    }

    if (InitialRecord->bShutdownFailed)
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Cannot unload '{}': ShutdownModule() previously "
            "threw. The module is retained because its state is unknown.",
            ModuleName.CStr()
        );
        return false;
    }

    // ------------------------------------------------------------------------
    // Phase 1: author shutdown.
    // ------------------------------------------------------------------------

    FModuleRecord* Record = LoadedModules.Find(ModuleName);

    if (!Record || Record->Handle != Handle || Record->Instance != Instance)
    {
        return false;
    }

    Record->State = EModuleState::Stopping;

    // A feature implementation is a borrowed pointer into its provider image.
    // Withdraw it as soon as shutdown begins, even if a later teardown stage
    // fails and the library must remain mapped for a retry.
    RemoveModularFeaturesOwnedBy(ModuleName);


    if (Instance && !Record->bShutdownExecuted)
    {
        // Mark before calling external code. If it throws, we must not call
        // it again because its partial effects are unknown.
        Record->bShutdownExecuted = true;

        try
        {
            Instance->ShutdownModule();
        }
        catch (...)
        {
            Record = LoadedModules.Find(ModuleName);

            if (Record && Record->Instance == Instance)
            {
                Record->bShutdownFailed = true;
            }

            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] ShutdownModule() threw for '{}'. "
                "The DLL will remain loaded.",
                ModuleName.CStr()
            );

            return false;
        }
    }

    // ------------------------------------------------------------------------
    // Phase 2: runtime teardown.
    // ------------------------------------------------------------------------

    Record = LoadedModules.Find(ModuleName);

    if (!Record || Record->Handle != Handle || Record->Instance != Instance)
    {
        return false;
    }

    if (!NotifyModuleTeardown(ModuleName, EModuleTeardownMode::Destroy))
    {
        TELOS_LOG(
            LogCore,
            Error,
            "[ModuleManager] Runtime teardown failed for '{}'. "
            "The DLL remains loaded and cleanup can be retried.",
            ModuleName.CStr()
        );

        return false;
    }

    // The owner's runtime must be removed after its teardown callback has
    // completed, but before the owner DLL is released.
    RemoveRuntimesOwnedBy(ModuleName);

    // ------------------------------------------------------------------------
    // Phase 3: contribution finalization.
    // ------------------------------------------------------------------------

    Record = LoadedModules.Find(ModuleName);

    if (!Record || Record->Handle != Handle || Record->Instance != Instance)
    {
        return false;
    }

    if (Instance && !Record->bFinalizationExecuted)
    {
        bool bFinalized = false;

        try
        {
            bFinalized = Instance->FinalizeModule();
        }
        catch (...)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] FinalizeModule() threw for '{}'.",
                ModuleName.CStr()
            );
        }

        if (!bFinalized)
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Finalization of '{}' did not complete. "
                "The DLL remains loaded for a later retry.",
                ModuleName.CStr()
            );

            return false;
        }

        Record = LoadedModules.Find(ModuleName);

        if (!Record || Record->Handle != Handle || Record->Instance != Instance)
        {
            return false;
        }

        Record->bFinalizationExecuted = true;
    }

    // ------------------------------------------------------------------------
    // Phase 4: destroy the module object.
    // ------------------------------------------------------------------------

    if (Instance)
    {
        // The DLL must still be mapped because the module's destructor and
        // deallocation function may reside in it.
        delete Instance;
    }

    Record = LoadedModules.Find(ModuleName);

    if (!Record || Record->Handle != Handle || Record->Instance != Instance)
    {
        TELOS_LOG(
            LogCore,
            Fatal,
            "[ModuleManager] Module record changed during destruction of '{}'.",
            ModuleName.CStr()
        );

        return false;
    }

    // ------------------------------------------------------------------------
    // Phase 5: release the DLL.
    // ------------------------------------------------------------------------

    LoadedModules.Remove(ModuleName);
    LoadOrder.Remove(ModuleName);

    FPlatformProcess::FreeDllHandle(Handle);
    {
        std::lock_guard<std::mutex> Lock(ModuleLeaseMutex);
        FModuleLeaseRecord** LeaseRecord = ModuleLeaseRecords.Find(ModuleName);
        ModuleLeaseRecords.Remove(ModuleName);
        delete (LeaseRecord ? *LeaseRecord : nullptr);
    }
    
    // The module is now completely gone. No runtime needs to retain
    // its serviced-module relationship anymore.
    RemoveServicedModule(ModuleName);

    TELOS_LOG(
        LogCore,
        Info,
        "[ModuleManager] Unloaded module '{}'.",
        ModuleName.CStr()
    );

    return true;
}

// ============================================================================
// Unload all
// ============================================================================

bool FModuleManager::UnloadAllModules()
{
    // LoadOrder is dependency order: dependencies are loaded before dependents.
    // Therefore visit in reverse order. Resident modules are deliberately retained:
    // their code backs process-wide services and may still be executing shutdown code.
    for (int32_t Index = LoadOrder.Num() - 1; Index >= 0; --Index)
    {
        const FString ModuleName = LoadOrder[Index];
        const FModuleRecord* Record = LoadedModules.Find(ModuleName);

        if (Record && Record->LifetimePolicy == EModuleLifetimePolicy::Resident)
        {
            continue;
        }

        if (!UnloadModuleInternal(ModuleName, EModuleTeardownMode::Destroy))
        {
            TELOS_LOG(
                LogCore,
                Error,
                "[ModuleManager] Aborting remaining unloads because '{}' "
                "could not be safely unloaded. Lower-level dependencies "
                "will remain loaded.",
                ModuleName.CStr()
            );
            return false;
        }
    }

    return true;
}
