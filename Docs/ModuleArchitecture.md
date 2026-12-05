# Module Architecture and Binary Lifetime Contract

Status: design contract for the current module system. This document distinguishes behavior that exists today from capabilities that are planned; it does not claim that hot reload is implemented.

## 1. The three different kinds of lifetime

A module has at least three lifetimes which must not be conflated:

1. **Logical module lifetime** — whether the module is registered with `FModuleManager`, has a live `IModuleInterface`, and may receive lifecycle calls.
2. **Runtime contribution lifetime** — whether objects, reflected types, callbacks, delegates, tasks, and other state created on behalf of the module still exist.
3. **Native image lifetime** — whether the operating system still has the module's DLL/shared object mapped into the process.

Removing a record from `FModuleManager` does not, by itself, prove that the native image has been unmapped. The OS loader may retain a library because another loaded image has a native dependency on it. Code pointers, vtables, return addresses, destructors, static objects, and callbacks can also make releasing an image unsafe.

A successful unload must therefore mean all three lifetimes have reached a safe end, not merely that the manager erased a map entry.

## 2. Module capability policy

The intended policy has three levels. These are represented by `EModuleLifetimePolicy`. The author-declared policy lives in each module's `Build.cmake`; ordinary modules default to `Unloadable`. CMake resolves native dependency constraints after all targets are configured and generates the effective policy into the module's `IMPLEMENT_MODULE` wrapper. The manager validates and caches the policy field from the API table before creating the module instance.

| Policy | Ordinary unload | Replace binary in-process | Meaning |
| --- | --- | --- | --- |
| `Resident` | No, while the host is running | No | Part of the process foundation or has code that must remain mapped |
| `Unloadable` | Yes, after dependents and contributions are gone | Not guaranteed | Can be cleanly torn down and permanently removed |
| `Reloadable` | Yes | Intended, after a complete detach/reattach protocol exists | Can relinquish every reference to its old image while preserving or migrating explicitly supported runtime state |

`Reloadable` is a stronger promise than `Unloadable`. A module must not be called reloadable merely because its DLL can be opened and closed.

The module template defaults `MODULE_LIFETIME_POLICY` to `Unloadable`, so ordinary modules require no extra configuration. `Core`, `Reflection`, and `Launch` declare themselves `Resident`. Reflection owns the built-in type descriptors and their operation pointers, so its image must remain mapped while other modules use that metadata. The generated wrapper publishes the CMake-resolved effective policy in the API table; module authors do not duplicate that policy in C++. The manager rejects direct runtime unload of resident modules. `UnloadAllModules()` unloads non-resident modules in reverse load order but deliberately retains resident module records and native handles until process termination. `SupportsDetach()` remains a separate opt-in preflight, not proof that reattachment works: `UnloadModule(..., Detach)` still refuses to proceed because the reattachment lifecycle is not implemented.

### Suggested initial classification

- **Resident process foundation:** executable host/bootstrap, allocator and platform primitives, logging needed during teardown, and the module manager itself.
- **Resident engine runtime infrastructure:** reflection/object-runtime services that own metadata or runtime representations used by other modules. They must outlive every module they service and remain mapped through process termination.
- **Unloadable systems:** optional tools, editor panels, backends, and project modules that can fully destroy their state.
- **Reloadable systems (future):** only modules for which the runtime can prove that no executable or data reference into the old image survives detach.

The initial implementation should classify conservatively. A module should be assigned a less restrictive policy only after its ownership and dependency behavior is demonstrated by tests.

## 3. Native dependencies versus runtime dependencies

TelosEngine currently builds modules as shared libraries. The generated module CMake template also uses `target_link_libraries` for declared module dependencies.

That creates a **native dependency edge**. It is not the same thing as a dependency recorded in `FModuleManager`'s load order. A shared library can be kept mapped by the platform loader while another loaded library depends on it, even if the manager releases its own handle.

Native dependency lifetime is resolved automatically. A module's native dependencies must remain mapped at least as long as the module itself. CMake propagates `Resident` through native dependencies transitively. For example, because `Launch` is resident and natively links `Engine`, the effective policy of `Engine` and its native dependency closure is also resident. The declared policy remains unchanged; the generated runtime policy reflects the stricter effective lifetime. A module declared `Reloadable` may natively depend only on `Resident` or `Reloadable` modules; CMake rejects a native dependency on an `Unloadable` module rather than silently claiming that dependency is reloadable. This prevents the manager from logically unloading a DLL that is still required by a resident image.

For a genuinely replaceable module, avoid native links from resident code into replaceable code. Use a stable interface declared in resident headers, open the replaceable image through the module loader, and use API-only targets for compile-time header dependencies that do not require imported symbols.
This is especially important for the current graph: `Launch` links to `Engine`, `Core`, `RObject`, `Diagnostics`, and `Config`; `Engine` in turn links to several engine modules. Those links are appropriate for the current shared-library build, but they mean those modules are not independent hot-reload units merely because `FModuleManager` has a handle for each one.

The CMake dependency model keeps the common case deliberately simple:

- `PUBLIC_DEPENDENCY_MODULES` and `PRIVATE_DEPENDENCY_MODULES` remain the normal declarations. They provide the required compile/link usage requirements **and** imply runtime startup ordering.
- `RUNTIME_ONLY_DEPENDENCY_MODULES` is an optional list for modules that must be loaded first but whose symbols and headers are not consumed by this module. It contributes to boot ordering and the packaged runtime closure, but does not create a native shared-library link edge. Names use the same `Project::Module` form as normal module dependencies:
  ```cmake
  set(RUNTIME_ONLY_DEPENDENCY_MODULES
      Engine::Diagnostics
  )
  ```
- Third-party dependency lists remain native CMake link dependencies; they are not module-loader dependencies.

This is additive: existing module `Build.cmake` files need no edits. The module-creation script emits the optional list empty by default, so a new module still builds with zero additional dependency configuration. The boot graph validates names, detects cycles, checks loading phases, and includes runtime-only dependencies in the staged package closure.

Each module now also generates a `Project::ModuleAPI` CMake interface target alongside its normal `Project::Module` shared-library target. The API target carries the module's public include directories, C++20 requirement, public third-party usage requirements, and transitive public module API requirements. It does not link the module's shared library.

For the uncommon compile-only case, module authors can use:

```cmake
set(PUBLIC_INTERFACE_DEPENDENCY_MODULES
    Engine::Core
)

set(PRIVATE_INTERFACE_DEPENDENCY_MODULES
    Engine::Diagnostics
)
```

The public list is re-exported through this module's own `Project::ModuleAPI` target; the private list is visible only while compiling this module. Both resolve to the dependency's generated `Project::ModuleAPI` target and do not add runtime boot edges. If code calls symbols implemented by the dependency DLL, use the existing `PUBLIC_DEPENDENCY_MODULES` or `PRIVATE_DEPENDENCY_MODULES` instead. Those retain their existing native-link and runtime-ordering behavior. Existing public/private native dependencies also propagate their API requirements automatically.

This is still not proof of hot reload. Native module dependencies still pin their dependency images according to the platform loader. The new interface targets provide a way to avoid a native edge when a consumer genuinely needs only headers; they do not infer whether source code imports symbols, nor do they make CMake infer a module's C++ lifetime policy.

## 4. Module entry point and ABI boundary

Modules now export `TelosGetModuleAPI(uint32_t RequestedAbiVersion)`, which returns a pointer to a static `FModuleAPIV1` table when the requested ABI version is supported. The host validates the version, structure size, module name, lifetime policy, and every required function pointer before creating the module. If the export is missing or the table cannot be trusted, the manager treats the image as resident and retains it rather than guessing that it is safe to unload.

The table contains only fixed-width integers, a null-terminated module-name string, opaque instance pointers, and function pointers with an explicit platform calling convention. Lifecycle callbacks return `uint8_t` success values; exceptions are caught inside the module before returning across the boundary. The table is append-only within an ABI version. An incompatible layout or calling-contract change requires a new ABI version.

The table currently contains:
- ABI version and structure size;
- module name and CMake-generated effective lifetime policy;
- create and destroy callbacks, paired inside the owning module image;
- startup, shutdown, finalization, and detach-capability callbacks.

The lifecycle interface is an internal implementation detail, not a required module-authoring contract. For an ordinary module, CMake generates a tiny entry-point translation unit containing a default no-op implementation. The generated wrapper still performs automatic reflected-class registration and exports the same validated C ABI, but the module author writes no lifecycle class, no lifecycle overrides, and no `IMPLEMENT_MODULE` invocation.

A specialized engine module may still define an explicit `IMPLEMENT_MODULE(YourModuleClass)` entry point when it genuinely needs custom initialization or teardown. This is an advanced escape hatch, not the normal module model. For example, the object-runtime module currently needs custom initialization to install its runtime. That exceptional requirement should not leak into every game or plugin module.

The host owns a small adapter that implements the internal lifecycle interface and forwards calls through the validated function table. The manager therefore retains its existing lifecycle flow without storing or deleting a module-defined C++ object across the binary boundary. `FModuleManager::LoadModule()` returns the host-owned adapter; callers must not cast it to a module-specific implementation type.

This is a versioned C ABI boundary, not a promise that independently built binaries are universally compatible. The host and module must still agree on platform, architecture, calling convention, and the documented ABI version. No STL containers, engine containers, C++ exceptions, RTTI objects, or C++ virtual objects cross the exported table.

### Rules for any cross-image interface

- Never transfer ownership of memory unless both sides agree on who allocates and who frees it.
- Do not pass STL containers, exceptions, RTTI objects, or compiler-specific types across an independently versioned ABI.
- Catch exceptions before crossing the module boundary.
- Pair creation and destruction in the same image unless the host allocator contract explicitly permits otherwise.
- Version every exported function table and validate the version and size before calling it.
- Treat every function pointer, delegate target, vtable, custom deleter, and destructor originating in a module as a reference that prevents unloading until removed.

## 5. Engine-managed startup and modular features

Ordinary modules do not implement `IModuleInterface`. CMake generates the default ABI entry point and lifecycle adapter. When a module needs a small amount of initialization, it registers a focused startup callback instead of defining a module class:

```cpp
#include "Modules/ModuleManager.h"
#include "Modules/ModuleStartup.h"

namespace
{
    bool InitializeAudioModule(const FString& ModuleName)
    {
        // Register this module's features or engine-owned runtime contributions.
        return true;
    }

    REGISTER_MODULE_STARTUP(InitializeAudioModule)
}
```

The generated wrapper runs callbacks after its optional internal preparation hook and before automatic reflected-class registration. The callback receives the module's qualified name. A failed callback fails module startup and the normal manager cleanup path retains the DLL until its contributions can be safely removed.

This mechanism is intentionally narrow: it has no matching author-defined shutdown interface. The module manager and engine runtimes own teardown. For example, the RObject module registers its object runtime through this startup callback; it no longer defines a custom lifecycle class merely to install that runtime.

### Modular feature discovery

A module can publish one or more implementations of an interface derived from `IModularFeature`:

```cpp
class IAudioDevice : public IModularFeature
{
public:
    static const char* GetModularFeatureName()
    {
        return "AudioDevice";
    }

    virtual void SubmitAudio() = 0;
};
```

The provider implements the interface and registers it during its startup callback:

```cpp
namespace
{
    class FSDLAudioDevice final : public IAudioDevice
    {
    public:
        void SubmitAudio() override;
    };

    FSDLAudioDevice GAudioDevice;

    bool InitializeAudioModule(const FString&)
    {
        return FModuleManager::Get().RegisterModularFeature(&GAudioDevice);
    }

    REGISTER_MODULE_STARTUP(InitializeAudioModule)
}
```

A consumer discovers implementations without knowing their concrete types:

```cpp
TArray<IAudioDevice*> Devices =
    FModuleManager::Get().GetModularFeatures<IAudioDevice>();

for (IAudioDevice* Device : Devices)
{
    Device->SubmitAudio();
}
```

The interface's feature name is its registry key. It must be stable and unique for that interface contract. Multiple providers may register implementations under the same key; discovery returns all currently registered implementations.

Feature pointers are borrowed references into provider modules, not ownership handles. They may only be used while the provider remains loaded and must not be retained across unload/reload transitions. When provider shutdown begins, the manager withdraws all features owned by that module before invoking teardown stages that may eventually release the DLL. This withdrawal also happens when a later teardown stage fails: the provider image may remain mapped for retry, but new consumers can no longer discover it.

The registry does not automatically keep a provider loaded on behalf of a consumer. If a consumer requires a provider to exist, declare the appropriate module dependency or handle the feature's absence. A future lease/handle mechanism can provide stronger lifetime guarantees if a real use case requires consumers to hold feature access across asynchronous work.

## 6. Required teardown ordering

The existing manager already follows a staged teardown for ordinary destruction. The intended invariant is:

1. Stop new work from being submitted to the module.
2. Run the module's author shutdown hook while its code is mapped.
3. Stop and join module-owned threads/tasks; cancel or drain queued work.
4. Notify engine runtimes so they can destroy module-owned runtime state.
5. Unregister reflected contributions and other registrations while the code that owns their callbacks is still mapped.
6. Destroy module-owned objects while their destructors and deleters are still callable.
7. Destroy the module interface object.
8. Release the native library handle.
9. Remove runtime dependency/ownership records only when no remaining runtime state refers to the module.

The exact ordering between object destruction and metadata unregistration must respect the object runtime's needs: metadata and native operations must remain available for destructors. A failed stage must retain the library and enough manager state to retry safely. Do not mark a module unloaded merely because shutdown was attempted.

The manager currently serializes lifecycle operations and rejects runtime-list mutation during runtime callbacks. That is a deliberate constraint; this document does not imply thread-safe concurrent load/unload.

## 7. Requirements for future detach and reattach

A detach is not ordinary destruction with a different enum value. It must establish a strict boundary after which no code from the old image can execute.

Before detach:
- The module explicitly opts in.
- Every engine runtime that owns state for the module confirms it can preserve that state.
- All module-owned work is quiescent.
- All native objects that require module-defined destruction are either destroyed or converted to engine-owned representations.
- All module-originated callbacks, delegates, function pointers, vtables, custom deleters, and reflection operations are removed or replaced with inert engine-owned data.
- No active call stack, return address, thread entry point, TLS destructor, or static destructor can return into the image.

After detach:
- The old image is no longer callable.
- Preserved state contains no executable references into the old image.
- A detached record is data only; it must not invoke old module code.

Reattach must load a compatible new image, validate its ABI, register its contributions, reconcile/migrate preserved state, and only then resume module execution. Failure must leave the preserved state inert and recoverable; it must never call stale pointers from the old image.

The current `IModuleRuntime` callbacks and `SupportsDetach()` are useful foundations, but they do not yet satisfy this complete protocol. Keep detach disabled until all these conditions are implemented and tested.

## 8. The Launch module and the process host

The current `FEngineLoop` implementation lives in the `Launch` module and owns `PreInit`, `Init`, `Run`, `TickFrame`, and `Shutdown`. The executable packaging path generates a launcher stub and links the selected entry-point module.

The engine loop must not be unloaded while execution is inside its code. For example, if `FEngineLoop::Run()` is executing from the Launch image, unloading that image would invalidate the current instruction/return path. The same applies to callbacks and destructors that point into Launch.

Therefore the initial policy should keep the process host and the code that drives the outermost loop resident for the duration of the process. If later we want replaceable engine-loop implementation, move the call boundary into a permanently mapped host: the host may call one engine-loop operation, regain control after it returns, and only then consider replacing that implementation. This is an architectural option, not a claim that Unreal Engine uses this exact arrangement.

## 9. What is implemented today

The current code already provides:
- a versioned exported C function table via `TelosGetModuleAPI()`, validated before module creation;
- a versioned `FBootGraphV1` host-to-launcher contract, validated before boot modules are loaded;
- a generated `Project::ModuleAPI` interface target for public headers and transitive compile usage requirements, without a native link to the module DLL;
- optional public/private compile-only module dependency declarations that resolve to API targets and do not affect runtime boot order;
- an optional CMake runtime-only module dependency list that affects boot order and packaging without native linking;
- `MODULE_LIFETIME_POLICY` metadata with a conservative `Unloadable` default;
- transitive effective-lifetime promotion across native module dependencies;
- generated wrapper policy values shared by CMake and `FModuleManager`;
- cached policy queries through `FModuleManager::GetModuleLifetimePolicy()`;
- runtime unload rejection for `Resident` modules;
- reverse-order bulk unloading that retains resident modules until process termination;
- explicit `Resident` declarations for `Core`, `Reflection`, and `Launch`;
- CMake-generated default module entry points, with focused engine-managed startup callbacks for exceptional initialization;
- typed modular feature discovery with provider-owned registrations withdrawn when shutdown begins;
- manager-owned module records and load order;
- runtime registration through `IModuleRuntime`;
- runtime owner/serviced-module tracking;
- teardown callbacks and retry bookkeeping;
- opt-in `SupportsDetach()` preflight;
- an explicit refusal to perform detach while reattachment is incomplete;
- reverse-load-order bulk teardown.

The current code does **not** yet provide:

- ABI versions beyond the initial `FModuleAPIV1` contract;
- a complete detach/reattach implementation;
- proof that a module's native dependency closure can be physically unmapped;
- automated validation that a module has no surviving code references;
- a tested replace-binary workflow.

These gaps are intentional work items, not capabilities to assume.

## 10. Implementation sequence

1. ~~Define and validate effective module lifetime from native-link edges, without requiring duplicate dependency declarations for ordinary modules.~~ Implemented: CMake derives effective resident lifetime from native dependencies and rejects incompatible reloadable dependencies.
2. ~~Define the versioned exported API table.~~ Implemented: modules export a validated `FModuleAPIV1` table and the host forwards through a host-owned adapter. Ordinary modules now receive a CMake-generated default entry point and no longer implement a lifecycle interface.
3. ~~Remove RObject's custom lifecycle class and provide typed modular feature discovery.~~ Implemented: focused engine-managed startup callbacks install the object runtime; typed features are registered with their provider identity and withdrawn on startup failure or as shutdown begins. Cross-module discovery and cleanup across unload retries/reload are covered by the interface-lifetime test.
4. Complete lifecycle tests for dependency order, runtime ownership, failed teardown/retry, and attempts to unload resident modules.
5. Only then implement detach/reattach and a replace-binary workflow, with tests that prove old-image callbacks and objects cannot survive.

Until those steps are complete, ordinary unload is supported subject to the manager's checks; hot reload is not.


## Shared ownership and module code lifetime

TSharedPtr and TWeakPtr carry a host-managed lease for the module that created the shared allocation. MakeShared<T>() captures TELOS_CURRENT_MODULE_NAME at the allocation call site. Copies, moves, conversions, weak handles, and weak-to-strong promotion propagate that lease.

A strong handle keeps the originating module mapped while the managed object may still be destroyed. A weak handle also keeps the module mapped after the object expires, because EASTL's control block and its final deallocation path can still execute code instantiated in the originating module. The wrapper releases its lease only after resetting/destroying the underlying EASTL pointer.

Before beginning shutdown, FModuleManager closes lease acquisition for the target module and checks its outstanding lease count under the same mutex. If any lease remains, unload is rejected before module shutdown starts. Once unload has begun, new shared allocations from that module are rejected. A failed teardown keeps lease acquisition closed; the module remains mapped for a later unload retry, but it is already in its stopping lifecycle. A module must release its own shared/weak handles before requesting unload; a handle that originates in the same module also pins that module. If such a handle is held in module-owned state, clear that state while the module is still running, then retry UnloadModule.

`TSharedRef<T>` is the non-null counterpart to `TSharedPtr<T>`. Obtain one from a valid shared pointer with `ToSharedRef()`; this checked conversion does not allocate or create a second control block. A shared reference can be copied or moved, converted back to `TSharedPtr<T>`, and used wherever a weak handle is needed. It wraps the same module-aware shared handle, so it carries the originating module lease. There is intentionally no separate `MakeSharedRef<T>()` factory.\n\nMakeShared<T>() is the sole public factory for shared allocations. It creates the object and its EASTL control block inside the calling module, then captures that module's lease in the returned TSharedPtr<T>. TSharedPtr has no public raw-pointer adoption constructor: the origin of a foreign pointer's control block cannot be inferred safely. Create the shared allocation with MakeShared<T>() in the module that owns the concrete implementation, then transfer or copy the resulting wrapper across the module boundary. TWeakPtr<T>::Lock() promotes a live weak handle to TSharedPtr<T> while propagating the same lease.

This protection applies to the engine's TSharedPtr / TWeakPtr wrappers. Do not allow raw eastl::shared_ptr or eastl::weak_ptr ownership to escape these wrappers: those handles do not carry the module lease. eastl::enable_shared_from_this is likewise not a supported way to publish ownership across module boundaries; use a module-aware wrapper path instead.
