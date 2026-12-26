# World packages

## Runtime worlds and saved maps

`RWorld` is a live runtime object owned by `REngine`. It is not an `RAsset`: a world owns runtime execution state, subsystems and renderer registrations whose lifetime is different from addressable content assets.

A saved map is a dedicated `.tmap` package. The package stores a versioned file header and one `RWorld` object graph. The Engine's world-package manager loads that graph into a new live `RWorld` context and rebuilds its runtime state. The map package does not use the `.tasset` registry or make a world an asset.

A package path such as `/Project/Maps/Main` maps to:

```text
<Project>/Content/Maps/Main.tmap
```

## Saving and loading

The Engine exposes:

```cpp
RWorld* World = Engine.LoadWorldPackage(
    "/Project/Maps/Main",
    EWorldContextType::Editor,
    nullptr,
    &Error);

if (!Engine.SaveWorldPackage(World, &Error))
{
    // Handle the save error.
}
```

The first save of a newly created world supplies a package path explicitly:

```cpp
Engine.SaveWorldPackage(World, "/Project/Maps/Main", &Error);
```

Subsequent saves can use the path retained by the world's `FWorldContext`. Saving writes to a sibling temporary destination and atomically publishes the completed file. Paths are constrained beneath the project's `Content/` directory and existing symlink components are rejected.

## Authored data and runtime state

The map graph contains:

- The world's persistent `WObject` instances.
- Each object's root scene component and explicitly tracked components, including nested components.
- Component-relative transforms and scene attachment parent references.
- Camera and light settings.
- Static-mesh and material asset paths.
- The configured `WGameRule` class identity.

Runtime IDs, tick queues, camera/light lookup arrays, renderer scene registrations, GPU buffers, shader programs, textures and resolved material snapshots are not serialized. They are rebuilt after object-graph loading.

Placed objects participate in serialization only when their owning classes implement their authored `Serialize(FArchive&)` payload correctly. The engine's serialization system deliberately does not infer payload serialization from `RPROPERTY` declarations.

Static meshes and materials are external project assets. A map stores their virtual asset paths; it does not embed their asset payloads. Those assets must already be saved and loadable from the mounted project content package.

## Startup map

`RDefaultEngine` supports an optional `StartupWorldPackage` setting in the `[/Engine/Engine.RDefaultEngine]` configuration section. When set, the default Engine replaces its bootstrap empty Game World with the specified map before creating the main scene viewport.

## Current limitations

- Loading the same map a second time in one process is rejected. The object graph loader restores persistent IDs, so editor-to-PIE duplication requires a distinct cloning path that remaps every object identity and internal reference. That is not implemented yet.
- `PlayInEditor` and `Preview` worlds cannot be saved as authored map packages.
- Engine-generated primitive meshes currently have no asset path. A map that references one of these transient meshes cannot be saved; use an addressable `RStaticMesh` asset until the primitive library has a persistent asset representation.
- Custom primitive components that create GPU geometry or shader state directly must provide an asset-backed reconstruction and serialization path. The base `WPrimitiveComponent` rejects saving transient render resources rather than silently producing an incomplete map.
- Map format versioning currently rejects unsupported versions. No migration framework or editor dirty-state/document workflow is included yet.