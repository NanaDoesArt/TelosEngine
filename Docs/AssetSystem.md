# Asset System

## Architecture

The asset system builds on the existing object runtime rather than introducing a
second object model.

- `RObject` supplies runtime identity, construction, Outer ownership, reflection
  class identity and object-graph serialization.
- `RAsset` is the common abstract base for persistent, addressable content. It
  lives in the `Asset` module and carries the virtual asset path.
- `RPackage` is the object-hierarchy root for a mounted content namespace.
  Content package roots are created and destroyed independently of module package
  roots, so content ownership does not imply code-module ownership.
- `FAssetRegistry` indexes asset paths, reflected class paths and package
  membership from asset file headers. It does not construct objects; it scans
  package files when mounted and can be refreshed after external changes. A scan
fails rather than silently publishing a partial index when a directory cannot be read.
- `FAssetManager` owns package mounts, synchronous asset creation, saving,
  loading, loaded-object lookup and unload policy. Asset file and directory access goes through Core's `FFileSystem`; native filesystem APIs and platform-specific atomic replacement remain inside Core.

The Asset module depends on RObject and Serialization. It owns the asset domain,
including asset identity, package persistence, discovery, references and lifetime
policy. RObject remains a generic object runtime and does not depend on Asset.
Config does not construct or deserialize assets; it supplies the project root
that Engine uses to locate the project's content directory.

## Runtime package mounting

During `REngine::Init`, Engine mounts the selected project's `Content/`
directory as `/Game`. The project root comes from Config's normal executable
layout or the `--ProjectDir` / `TELOS_PROJECT_DIR` override. Runtime executable
packages stage the project's `Content/` beside the executable, alongside
`Config/` and cooked `Assets/Shaders/`. This makes paths such as
`/Game/Materials/Surface` available without application-specific mount code.

Engine unmounts the package it owns during shutdown, after releasing GPU
resources created from its texture and static-mesh assets. A package mounted
by another system is not claimed or automatically unmounted by Engine.
Tools and applications can still mount additional, non-overlapping package
namespaces explicitly through `FAssetManager`.

## Identity

Three identities have different responsibilities:

- `RObject::UniqueID` identifies a live object in the current process.
- `RObject::PersistentID` identifies a serialized object instance across saves.
- `RAsset::GetAssetPath()` identifies addressable content, for example
  `/Game/Characters/Hero`.

A package descriptor (`.tpackage`) persists the content `RPackage` object's
PersistentID. Object-graph records use Outer PersistentIDs when restoring
referenced subobjects, so the package root must retain its identity across runs.

## Package layout

Mounted virtual package roots must not overlap. A mounted directory contains
one package descriptor and one file per addressable asset:

```text
Content/
  .tpackage
  Characters/
    Hero.tasset
  Materials/
    HeroMaterial.tasset
```

The corresponding virtual paths are `/Game/Characters/Hero` and
`/Game/Materials/HeroMaterial`. Asset files use one current envelope schema. Each file stores its tag,
format version, virtual asset path and reflected class path, followed by the
RObject object-graph record. The current payload includes authored material
parameters and render state, plus CPU-side texture and static-mesh source data.
The registry and loader require an exact match with the current asset format
version; unsupported versions are rejected rather than migrated.

The registry reads the envelope only; loading then uses the object runtime's
graph serializer. Use `RefreshPackage()` after external tools add, remove or
replace asset files. Refresh currently requires the package's asset objects to
be unloaded.

Current package and asset envelopes are versioned independently. The object
graph payload has its own internal format version; incompatible development
payloads are rejected rather than migrated. GPU handles and other device-owned
resources must not be serialized as asset payload.

## Basic usage

The runtime Engine mounts the project's `Content/` directory as `/Game`
automatically. Tools and applications that need an additional package can mount
it explicitly once the object runtime and asset classes are registered:

```cpp
FString Error;
if (!FAssetManager::Get().MountPackage("/Game", ContentDirectory, &Error))
{
    // Handle Error.
}

RExampleAsset* Asset =
    FAssetManager::Get().CreateAsset<RExampleAsset>("/Game/Examples/First", &Error);
if (!Asset)
{
    // Handle Error.
}

// Populate the asset, then persist it.
Asset->SetValue(42);
if (!FAssetManager::Get().SaveAsset(Asset, &Error))
{
    // Handle Error.
}

// The registry can enumerate indexed metadata without loading assets.
const TArray<FAssetData> Assets =
    FAssetManager::Get().GetAssetRegistry().GetAssetsInPackage("/Game");

// Loading is synchronous and returns the already-loaded instance when possible.
RExampleAsset* Loaded =
    FAssetManager::Get().LoadAsset<RExampleAsset>("/Game/Examples/First", &Error);
```

The generic `RAsset` class is abstract. Creation requires a concrete reflected
subclass. The example methods and class above are illustrative.

## Serialization contract

Reflected object properties are serialized by default. When an object graph is
saved, `RObject::Serialize` walks the object's dynamic class and every reflected
base class and serializes each class's declared `RPROPERTY` values. This includes
supported primitives, enums, structs, arrays, maps and engine-object references.
Reference properties are encoded as graph identities; their targets must belong
to the same object graph and Outer-owned tree.

`RPROPERTY(Transient)` excludes a property from persistent object-graph data,
including asset and map files. Transient properties are still copied by the
in-memory duplication path unless they are also marked
`RPROPERTY(Transient, DuplicateTransient)` or otherwise carry
`DuplicateTransient`. The latter flag excludes a property from duplication but
does not exclude it from ordinary persistent serialization. A property without
either flag is included in both operations. `Config` remains a separate
configuration-file mechanism; it does not control object-graph serialization.

Most asset classes therefore need no custom serializer for reflected fields:

```cpp
RCLASS()
class RExampleAsset : public RAsset
{
    GENERATED()

public:
    RPROPERTY()
    int32_t Value = 0;

    RPROPERTY()
    FAssetReference Material;
};
```

A custom value struct can provide `bool Serialize(FArchive&)`. Its reflected
registration detects that method and invokes it for the value payload instead of
walking the struct's properties. The custom method owns the complete value layout;
set type metadata `Version=2` (or the next version) when changing that layout.
Custom value serializers must not hide engine-object references: references that
belong to an object graph must remain reflected engine-object reference properties
so graph discovery can include and remap their targets.

An `RObject::Serialize(FArchive&)` override remains the escape hatch for non-reflected
object data. It must call `Super::Serialize(Ar)` exactly once. Do not manually write
a reflected property again after the base call; that would duplicate data already
written by the automatic property serializer. A non-reflected field can still be
handled with the archive operators:

```cpp
void RExampleAsset::Serialize(FArchive& Ar)
{
    Super::Serialize(Ar);
    Ar << CustomPayload;
}
```

Reflected struct and class fields are stored by reflected property name, a resolved
type signature, and a bounded payload length. Reordering is harmless; unknown stored
fields are skipped, and newly added fields retain their constructor/default value.
A property rename can be bridged with `RPROPERTY(FormerName=OldName)`. Same-name
type changes are rejected. Ordinary reflected structs accept older field sets by
name; higher stored schema versions are rejected. An opaque custom value serializer
requires an exact schema-version match. A custom payload schema mismatch is rejected; this format currently has no custom-payload migration callback. Integer fields
use canonical little-endian widths: short=16-bit, int=32-bit, long/long long=64-bit,
and wchar_t=32-bit with range checks on load.

A standalone developer regression runner is available through the optional
`SerializationTests` build tool. Configure with `TELOS_ENGINE_DEVELOPER=ON`,
then build `run-serialization-tests` to exercise reflected nested values, arrays, maps, custom struct serializers, enums with
platform-sized underlying types, unknown/removed and missing fields, malformed
field headers, and fixed-width `long`/`wchar_t` encoding.

Object-graph discovery uses the same property filtering policy as serialization,
including nested struct and container members, and traverses references declared
on base classes. Merely creating an `RObject` child with the asset as its Outer
does not add it to the graph. A subobject that must survive save/load must be
reachable through a non-transient reflected object-reference property (or be a
named default subobject) and must serialize its own payload.

## Material assets and runtime resolution

A base material references a shader asset and stores named defaults:

```cpp
RMaterial* Material =
    FAssetManager::Get().CreateAsset<RMaterial>(
        "/Game/Materials/Surface", &Error);
Material->SetShaderPath("/Game/Shaders/Surface");

Material->SetFloatParameter("Roughness", 0.35f);
const float BaseColor[4] = { 0.8f, 0.4f, 0.2f, 1.0f };
Material->SetColorParameter("BaseColor", BaseColor);
Material->SetTextureParameter(
    "AlbedoTexture", "/Game/Textures/Albedo");
```

A material instance references its parent by asset path and stores only its own
overrides. Resolution first loads and pins the complete dependency closure, then
walks to the base material, applies its defaults, and applies each instance from
parent to child. The temporary dependency pins are released after the resolved
RenderCore state has retained the GPU texture resources it needs. Uniform values
are checked against the compiled program's reflected type and upload size
before submission. Texture values reference `RTexture2D` assets; serialized
CPU pixels are used to build RenderCore resources for the active Engine device.

Pipeline state is serialized on the base material. An instance may optionally
replace the complete pipeline state. GPU objects and compiled shader programs
are derived runtime data and are never written into `.tasset` files.

## Asset references

Use an ordinary RObject reference when another object is part of the same
serialized object graph and shares the appropriate ownership/lifetime. Use
`FAssetReference` for a dependency on another independently addressable asset:

```cpp
RPROPERTY()
FAssetReference Material;
```

An `FAssetReference` stores only a virtual path. It does not add the target to
the referring asset's object graph, pin its lifetime or load it implicitly.
Calling `Material.Load<RMaterialAsset>()` resolves and synchronously loads it.
This keeps separately addressable assets independently saveable and unloadable.

An asset's serialized object-reference graph must remain within its own
Outer-owned object tree. Hard references outside that tree are rejected at save
time; use `FAssetReference` for separately addressable content. Individual
unload refuses to destroy an asset while any registered live object outside its
owned tree has a reflected hard reference into that tree. This includes runtime
world objects, editor objects, class default objects, default subobjects and
pending-destroy objects that remain allocated behind shared pins. Unload and unmount also
refuse while any object in the target tree is pinned by `TSharedObjectPtr`.
A runtime object that needs to keep an asset alive should hold a shared object
handle; a raw object pointer does not pin lifetime.

## Persistence and filesystem invariants

Version-4 object graphs are self-contained ownership trees. Saving a referenced
subobject also includes its Outer ancestors up to the graph root. Loading validates
that every non-root record's Outer chain reaches the root before constructing any
objects, then constructs records parent-first with their recorded Outer already
assigned. Constructors and `PostConstruct()` therefore observe the intended
ownership hierarchy. Reflected object references must resolve inside the graph;
the loader does not fall back to unrelated live objects for missing graph
identities. This prevents process-state-dependent loads and incomplete or
misattached asset hierarchies.

Asset file paths are checked by Core against the canonical mounted directory.
Existing symbolic-link components are rejected for descriptor, create, save and
load paths. Recursive registry scans also skip symbolic links. Core atomic writes
reserve a unique sibling temporary directory before writing and publish the
completed file by rename, avoiding collisions between concurrent writers.

These checks defend against ordinary pre-existing symlink/path mistakes. They are
not a security boundary against a hostile process concurrently replacing directory
components between validation and file access; race-free directory-handle-relative
I/O remains a future hardening task.

## Regression scenarios

The following cases should be covered by automated tests when an engine test
harness is introduced:

- Save and reload an asset whose reflected reference points to a nested child
  whose Outer parent is not itself referenced.
- Save and reload cyclic reflected references between objects in one asset tree.
- Round-trip reflected scalar, enum, struct, array and map properties declared on
  both a derived class and its reflected base classes without custom serializers.
- Verify `Transient` is omitted from persistent asset/map graphs but retained
  during duplication, while `DuplicateTransient` is omitted from duplication.
- Verify transient references nested in reflected structs and containers are not
  pulled into a persistent object graph.
- Reject a graph with a hard reference outside the asset-owned tree, including
  references declared on base classes.
- Reject a graph whose serialized Outer chain is missing, cyclic or disconnected
  from its root, without leaving partially constructed objects registered.
- Reject create, save and load paths that traverse an existing symbolic link
  outside the mounted directory.
- Ensure registry scans do not index symbolic-link files or directories.
- Run concurrent atomic writes to the same destination and verify that the
  published file is one complete payload, never a mixture or truncated temporary.
- Verify package remounting preserves the package PersistentID and that malformed
  or truncated descriptors/assets fail without corrupting the registry.

## Threading and current scope

The object registry and its handles follow the existing game-thread contract.
Package mounting, registry refresh, asset creation, save, load and unload must
currently run on that thread. Loading is synchronous.

The current foundation includes package mounting, persistent package identity,
metadata scanning, per-asset files, object-graph persistence, path-backed
references and conservative unload checks. Each asset can declare its
path-backed dependencies through `RAsset::GatherAssetDependencies`.
`FAssetManager::LoadDependencyClosure` loads the transitive closure and returns
`TSharedObjectPtr` pins for the root and dependencies. The caller controls the
pin lifetime and must release the closure on the Game Thread. Dependency loading
remains synchronous; an asynchronous scheduler and background loading are not
implemented.

The Engine material layer serializes named scalar/vector defaults and texture
asset references on `RMaterial` and `RMaterialInstance`. Material instances
resolve their parent first, then apply child overrides. `FMaterialResolver`
loads the referenced shader and texture assets on the Game Thread and produces
the backend-neutral RenderCore material snapshot consumed by the renderers.

`RTexture2D` serializes CPU-side pixel data and creates a device resource on
demand. The Engine retains object-aware pins for texture and static-mesh assets
whose GPU resources it initializes, releases those resources during shutdown,
and only then drops the pins. This prevents an asset from being unloaded while
the Engine still needs to tear down its device-owned resource. The current
texture asset
accepts uncompressed BGRA8/RGBA8/RGBA8-sRGB/RGBA16F/RGBA32F pixel payloads;
image-file import, mip generation, streaming and multi-device resource variants
are not implemented.

`RStaticMesh` serializes its vertex layout, CPU vertex/index bytes, index
format, counts and local bounds. Its RenderCore vertex/index buffers are derived
resources and can be rebuilt for the active Engine device. Static mesh components
hold object-aware asset references, so the mesh remains alive while assigned.
Mesh importers, skeletal meshes, LODs, mesh streaming and multi-device resources
are not implemented.

The Asset module does not yet include asset import pipelines, editor/content
browser integration, asset renaming/deletion, or a general asynchronous loading
and dependency-scheduling system.
