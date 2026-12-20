#pragma once

#include "CoreAPI.h"
#include "Modules/ModuleApi.h"
#include "Modules/ModuleStartup.h"
#include "HAL/Memory.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/String.h"
#include <cstdint>
#include <new>

#ifdef _WIN32
    #define TELOS_DLLEXPORT __declspec(dllexport)
#else
    #define TELOS_DLLEXPORT __attribute__((visibility("default")))
#endif

#ifndef TELOS_CURRENT_MODULE_NAME
    #define TELOS_CURRENT_MODULE_NAME "UnknownModule"
#endif

#ifndef TELOS_CURRENT_MODULE_ID
    // Host code outside a generated module has no module-specific ownership context.
    #define TELOS_CURRENT_MODULE_ID 0ULL
#endif

// ==============================================================================
// Module lifetime vocabulary
//
// These enums are shared by the loader (Core) and by engine runtimes that keep
// state on a module's behalf. They live here, with IModuleInterface, so a module
// author reads one header and never a private one.
// ==============================================================================

// Whether a module may be removed while the host process remains alive.
// Reloadable is a future capability; detach/reattach is not implemented yet.
enum class EModuleLifetimePolicy : uint8_t
{
    Unknown,
    Resident,
    Unloadable,
    Reloadable
};

static_assert(static_cast<uint32_t>(EModuleLifetimePolicy::Resident) == TELOS_MODULE_LIFETIME_RESIDENT);
static_assert(static_cast<uint32_t>(EModuleLifetimePolicy::Unloadable) == TELOS_MODULE_LIFETIME_UNLOADABLE);
static_assert(static_cast<uint32_t>(EModuleLifetimePolicy::Reloadable) == TELOS_MODULE_LIFETIME_RELOADABLE);

// What the loader currently knows about a module.
//
// Loading / Started / Stopping / Failed are the ordinary lifecycle.
//
// Detaching / Detached / Attaching belong to hot reload: the library leaves the
// process while the runtime representation its blueprints produced stays in the
// engine. Detached is the only state in which the module is not loaded but still
// has an engine-owned record.
enum class EModuleState : uint8_t
{
    Loading,    // library mapped, module object created, startup in progress
    Started,    // author startup finished; the module is live
    Detaching,  // hot reload: runtime state is being captured, library still mapped
    Detached,   // hot reload: library unloaded, runtime representation retained
    Attaching,  // a detached module's library is back; blueprints are merging
    Stopping,   // permanent teardown in progress
    Failed      // startup failed; library retained for a later cleanup attempt
};

// What happens to the runtime state a module's blueprints produced.
//
// Destroy: the state is going away with the module (engine exit, plugin removed).
// Detach:  the code is going away, the state stays. Every reference into the
//          library must be dropped, and nothing may execute until a new library
//          attaches and the state is reconciled.
enum class EModuleTeardownMode : uint8_t
{
    Destroy,
    Detach
};

// ==============================================================================
// Engine-side runtime hook
//
// This is NOT implemented by modules. It is implemented by an engine subsystem
// that materializes runtime state on behalf of every module (today: the object
// runtime). Core never learns what that state is; it only asks whether it may be
// preserved.
//
// Ownership and ordering:
//
//   fresh load:  OnModuleLoaded -> PrepareModule/startup callbacks/registrations/StartupModule
//   reattach:    OnModuleLoaded -> registrations -> OnModuleReattached -> StartupModule
//   teardown:    [CanDetachModule] -> ShutdownModule -> OnModuleTeardown -> FinalizeModule (Destroy only)
//
// The manager stores an owner module name with every runtime and removes the
// registration right after that owner's teardown notification, before the
// owner's library is freed. A runtime must therefore never be called after its
// owner is gone. The manager never deletes a runtime: the owner does.
//
// A runtime that cannot preserve a module's state must answer false from
// CanDetachModule(). That default is deliberate: a module cannot be detached by
// accident, only by an engine runtime that knows how to capture every value.
// ==============================================================================
class IModuleRuntime
{
public:
    virtual ~IModuleRuntime() = default;

    // Fresh library, module record exists, before PrepareModule() and before any
    // of the module's contributions are registered. Return false to fail the load.
    virtual bool OnModuleLoaded(const FString& ModuleName) { return true; }

    // Preflight for hot reload. Must not mutate anything: it is asked before the
    // module's ShutdownModule() runs, and a false answer must leave the module
    // exactly as it was.
    //
    // Return false when any live state cannot be represented without the module's
    // code (native instances that cannot be captured, subclasses in other modules,
    // code references that cannot be dropped). The default is false.
    virtual bool CanDetachModule(const FString& ModuleName) { return false; }

    // Called after ShutdownModule(), before metadata unregistration and before the
    // library is freed.
    //
    // Detach:  capture everything that outlives the library into runtime-owned
    //          storage, destroy or freeze the native representation, and drop every
    //          code reference into the library. The representation stays readable.
    // Destroy: release everything this module owns. When the module is already
    //          Detached there is no library: no module code may run, only
    //          runtime-owned data is discarded.
    //
    // false keeps the library (Destroy) or aborts the detach before the handle is
    // freed (Detach). A retry is allowed. A successful callback is remembered by
    // ModuleManager and is not invoked again for that module during later retries.
    virtual bool OnModuleTeardown(const FString& ModuleName, EModuleTeardownMode Mode) = 0;

    // A detached module's library is back and its blueprints have merged. Called
    // before StartupModule() so the author starts from a rehydrated world.
    virtual bool OnModuleReattached(const FString& ModuleName) { return true; }
};

// ==============================================================================
// Module implementation contract
//
// Every runtime module is represented by an implementation of IModuleInterface.
// For ordinary modules, the CMake module template generates a default
// implementation and entry point. A module with custom lifecycle behavior
// provides its implementation in Private/<Module>.cpp and registers it with
// IMPLEMENT_MODULE(F<Module>Module).
//
// The macro supplies the versioned C ABI entry point; the module manager owns
// loading and lifecycle orchestration.
// ==============================================================================
class IModuleInterface
{
public:
    virtual ~IModuleInterface() = default;

    // Establishes foundational registration required by automatic classes.
    // The generated IMPLEMENT_MODULE wrapper invokes this before startup callbacks
    // and automatic class registration.
    virtual bool PrepareModule() { return true; }

    // May be called after either full or partial StartupModule().
    // The manager invokes this at most once per library load. On a reattach it is
    // called again, after OnModuleReattached(), so check FModuleManager for the
    // state if the module must not rebuild what the runtime just restored.
    virtual bool StartupModule() { return true; }

    // Author-defined shutdown. Called once per library load, before object destruction.
    // In Detach mode the library is about to leave: release everything that cannot be
    // captured and expect to run StartupModule() again after recompilation.
    virtual void ShutdownModule() {}

    // Called after the manager has destroyed the module scope and confirmed
    // that no instances of this module's classes remain.
    //
    // Not called on Detach: the class metadata and runtime records survive, and the
    // library's own contribution table dies with the library.
    //
    // Implementations should be retry-safe if they can return false.
    virtual bool FinalizeModule() { return true; }

    // Hot reload opt-in.
    //
    // A module may only be detached if its author says it holds no state that
    // cannot be captured by the engine runtime, and every registered runtime
    // agrees. Default false: generated modules are safe by default and can never
    // be detached by accident.
    virtual bool SupportsDetach() const { return false; }
};

// ==============================================================================
// Module contributions
//
// A module publishes work that Core performs on its behalf at a fixed point in the
// module's life. Core only sees two function pointers; what they do is not Core's
// business. Object class registration is the only contribution today.
//
// The table is a function-local static, partitioned by module name. In a baked
// executable, several modules share the same table without sharing their contributions;
// in a dynamic build, each image has its own table. The module wrapper always reads the
// entries registered under its own name.
// ==============================================================================
struct FModuleClassRegistry
{
    using FRegisterFn = bool(*)(const FString& ModuleName);

    // Returns false when the entry cannot be removed yet (another registered class still
    // derives from it). The DLL must stay loaded, and a later retry can finish the job.
    using FUnregisterFn = bool(*)(const FString& ModuleName);
    using FCompleteFn = bool(*)(const FString& ModuleName);

    struct FEntry
    {
        FRegisterFn Register;
        FUnregisterFn Unregister;
        FCompleteFn Complete = nullptr;
    };

    struct FRegistry
    {
        TArray<FEntry> Entries;
        int32_t RegisteredCount = 0;
    };

    static FRegistry& GetRegistry(const FString& ModuleName)
    {
        static TMap<FString, FRegistry> Registries;
        return Registries.FindOrAdd(ModuleName);
    }

    static TArray<FEntry>& GetEntries(const FString& ModuleName)
    {
        return GetRegistry(ModuleName).Entries;
    }

    static bool RegisterAll(const FString& ModuleName)
    {
        FRegistry& Registry = GetRegistry(ModuleName);
        TArray<FEntry>& Entries = Registry.Entries;
        int32_t& RegisteredCount = Registry.RegisteredCount;

        // Class registration can depend on another class in the same module. Static
        // initialization order across translation units is unspecified, so a subclass may
        // arrive before its base. Keep unsuccessful entries pending and retry them after
        // every pass that made progress. A genuinely missing base or other hard failure makes
        // no progress and fails module startup without discarding successful registrations.
        while (RegisteredCount < Entries.Num())
        {
            const int32_t PreviousRegisteredCount = RegisteredCount;
            TArray<FEntry> NextEntries;

            for (int32_t Index = 0; Index < PreviousRegisteredCount; ++Index)
            {
                NextEntries.Add(Entries[Index]);
            }

            TArray<FEntry> PendingEntries;
            const int32_t EntryCount = Entries.Num();
            for (int32_t Index = PreviousRegisteredCount; Index < EntryCount; ++Index)
            {
                const FEntry& Entry = Entries[Index];
                if (Entry.Register && !Entry.Register(ModuleName))
                {
                    PendingEntries.Add(Entry);
                    continue;
                }

                NextEntries.Add(Entry);
                ++RegisteredCount;
            }

            for (const FEntry& Entry : PendingEntries)
            {
                NextEntries.Add(Entry);
            }
            Entries = NextEntries;

            if (RegisteredCount == PreviousRegisteredCount)
            {
                return false;
            }
        }

        // All class metadata is now present. Complete registrations only after this point so
        // constructors can declare default subobjects of any class in the same module,
        // regardless of static initialization or generated registration order.
        for (const FEntry& Entry : Entries)
        {
            if (Entry.Complete && !Entry.Complete(ModuleName))
                return false;
        }

        return true;
    }

    static bool UnregisterAll(const FString& ModuleName)
    {
        FRegistry& Registry = GetRegistry(ModuleName);
        TArray<FEntry>& Entries = Registry.Entries;
        int32_t& RegisteredCount = Registry.RegisteredCount;

        // Entries are removed in reverse registration order, which normally puts a subclass
        // before its base. That order is not guaranteed (static initialization order across
        // translation units is arbitrary), and a class whose base is still registered refuses
        // to unregister. Such entries are kept and retried after the rest of the pass, so a
        // class chain of any depth converges within a few passes.
        //
        // A class that is still blocked at the end of a pass with no progress belongs to
        // another loaded module. Report failure and keep the entries so the caller can retry
        // after that module unloads; the caller must also keep this DLL loaded.
        while (RegisteredCount > 0)
        {
            TArray<FEntry> Pending;
            bool bProgress = false;

            for (int32_t Index = RegisteredCount - 1; Index >= 0; --Index)
            {
                const FEntry& Entry = Entries[Index];
                bool bUnregistered = true;

                try
                {
                    if (Entry.Unregister)
                    {
                        bUnregistered = Entry.Unregister(ModuleName);
                    }
                }
                catch (...)
                {
                    bUnregistered = false;
                }

                if (bUnregistered)
                {
                    bProgress = true;
                }
                else
                {
                    Pending.Add(Entry);
                }
            }

            if (Pending.Num() == 0)
            {
                RegisteredCount = 0;
                return true;
            }

            Entries = Pending;
            RegisteredCount = Pending.Num();

            if (!bProgress)
            {
                return false;
            }
        }

        return true;
    }
};

#ifndef TELOS_MODULE_LIFETIME_POLICY_VALUE
    // Non-generated consumers that only include this header use the conservative default.
    #define TELOS_MODULE_LIFETIME_POLICY_VALUE 2
#endif

// Dynamic modules define replacement allocation operators in their own images. A baked
// executable defines them once from its entry-point module. Every definition routes through
// FMemory exported by Core, so all images use one process-wide mimalloc heap.
#ifndef TELOS_MODULE_API_SYMBOL
    #define TELOS_MODULE_API_SYMBOL TelosGetModuleAPI
#endif

#if defined(TELOS_MODULE_BUILTIN) && !defined(TELOS_MODULE_DEFINE_ALLOCATORS)
    // Most baked modules use the executable's one process-wide allocator definition.
    #define TELOS_MODULE_ALLOCATORS
#else
    // Dynamic modules each define these operators in their own image. The baked
    // entry-point module defines them once for the host executable.
    #define TELOS_MODULE_ALLOCATORS \
        void* operator new(size_t size) { void* Ptr = FMemory::Malloc(size); if (!Ptr) throw std::bad_alloc(); return Ptr; } \
        void* operator new[](size_t size) { void* Ptr = FMemory::Malloc(size); if (!Ptr) throw std::bad_alloc(); return Ptr; } \
        void* operator new(size_t size, std::align_val_t al) { void* Ptr = FMemory::Malloc(size, static_cast<uint32_t>(al)); if (!Ptr) throw std::bad_alloc(); return Ptr; } \
        void* operator new[](size_t size, std::align_val_t al) { void* Ptr = FMemory::Malloc(size, static_cast<uint32_t>(al)); if (!Ptr) throw std::bad_alloc(); return Ptr; } \
        void* operator new(size_t size, const std::nothrow_t&) noexcept { return FMemory::Malloc(size); } \
        void* operator new[](size_t size, const std::nothrow_t&) noexcept { return FMemory::Malloc(size); } \
        void* operator new(size_t size, std::align_val_t al, const std::nothrow_t&) noexcept { return FMemory::Malloc(size, static_cast<uint32_t>(al)); } \
        void* operator new[](size_t size, std::align_val_t al, const std::nothrow_t&) noexcept { return FMemory::Malloc(size, static_cast<uint32_t>(al)); } \
        void operator delete(void* ptr, const std::nothrow_t&) noexcept { FMemory::Free(ptr); } \
        void operator delete[](void* ptr, const std::nothrow_t&) noexcept { FMemory::Free(ptr); } \
        void operator delete(void* ptr, std::align_val_t, const std::nothrow_t&) noexcept { FMemory::Free(ptr); } \
        void operator delete[](void* ptr, std::align_val_t, const std::nothrow_t&) noexcept { FMemory::Free(ptr); } \
        void operator delete(void* ptr) noexcept { FMemory::Free(ptr); } \
        void operator delete[](void* ptr) noexcept { FMemory::Free(ptr); } \
        void operator delete(void* ptr, size_t) noexcept { FMemory::Free(ptr); } \
        void operator delete[](void* ptr, size_t) noexcept { FMemory::Free(ptr); } \
        void operator delete(void* ptr, std::align_val_t) noexcept { FMemory::Free(ptr); } \
        void operator delete[](void* ptr, std::align_val_t) noexcept { FMemory::Free(ptr); }
#endif

#if defined(TELOS_MODULE_BUILTIN)
    #define TELOS_MODULE_API_EXPORT extern "C"
#else
    #define TELOS_MODULE_API_EXPORT extern "C" TELOS_DLLEXPORT
#endif

#define IMPLEMENT_MODULE(ModuleClass) \
    TELOS_MODULE_ALLOCATORS \
    namespace { \
        class FAutoRegisteredModuleWrapper final : public ModuleClass \
        { \
            bool bAuthorFinalizationExecuted = false; \
        public: \
            bool StartupModule() override \
            { \
                try { \
                    if (!ModuleClass::PrepareModule()) return false; \
                    if (!FModuleStartupRegistry::RunAll(FString(TELOS_CURRENT_MODULE_NAME))) return false; \
                    if (!FModuleClassRegistry::RegisterAll(FString(TELOS_CURRENT_MODULE_NAME))) return false; \
                    return ModuleClass::StartupModule(); \
                } catch (...) { return false; } \
            } \
            void ShutdownModule() override { ModuleClass::ShutdownModule(); } \
            bool FinalizeModule() override \
            { \
                if (!bAuthorFinalizationExecuted) { \
                    if (!ModuleClass::FinalizeModule()) return false; \
                    bAuthorFinalizationExecuted = true; \
                } \
                return FModuleClassRegistry::UnregisterAll(FString(TELOS_CURRENT_MODULE_NAME)); \
            } \
            bool SupportsDetach() const override { return ModuleClass::SupportsDetach(); } \
        }; \
        static void* TELOS_MODULE_CALL TelosCreateModuleInstance() \
        { try { return new FAutoRegisteredModuleWrapper(); } catch (...) { return nullptr; } } \
        static void TELOS_MODULE_CALL TelosDestroyModuleInstance(void* Instance) \
        { try { delete static_cast<FAutoRegisteredModuleWrapper*>(Instance); } catch (...) {} } \
        static uint8_t TELOS_MODULE_CALL TelosStartupModule(void* Instance) \
        { try { return static_cast<FAutoRegisteredModuleWrapper*>(Instance)->StartupModule() ? 1 : 0; } catch (...) { return 0; } } \
        static uint8_t TELOS_MODULE_CALL TelosShutdownModule(void* Instance) \
        { try { static_cast<FAutoRegisteredModuleWrapper*>(Instance)->ShutdownModule(); return 1; } catch (...) { return 0; } } \
        static uint8_t TELOS_MODULE_CALL TelosFinalizeModule(void* Instance) \
        { try { return static_cast<FAutoRegisteredModuleWrapper*>(Instance)->FinalizeModule() ? 1 : 0; } catch (...) { return 0; } } \
        static uint8_t TELOS_MODULE_CALL TelosModuleSupportsDetach(const void* Instance) \
        { try { return static_cast<const FAutoRegisteredModuleWrapper*>(Instance)->SupportsDetach() ? 1 : 0; } catch (...) { return 0; } } \
    } \
    TELOS_MODULE_API_EXPORT const FModuleAPIV1* TELOS_MODULE_CALL TELOS_MODULE_API_SYMBOL(uint32_t RequestedAbiVersion) \
    { \
        if (RequestedAbiVersion != TELOS_MODULE_ABI_VERSION) return nullptr; \
        static const FModuleAPIV1 Api = { \
            TELOS_MODULE_ABI_VERSION, \
            static_cast<uint32_t>(sizeof(FModuleAPIV1)), \
            TELOS_CURRENT_MODULE_NAME, \
            TELOS_MODULE_LIFETIME_POLICY_VALUE, \
            &TelosCreateModuleInstance, \
            &TelosDestroyModuleInstance, \
            &TelosStartupModule, \
            &TelosShutdownModule, \
            &TelosFinalizeModule, \
            &TelosModuleSupportsDetach \
        }; \
        return &Api; \
    }
