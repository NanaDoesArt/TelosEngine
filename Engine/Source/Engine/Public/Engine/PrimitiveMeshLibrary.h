#pragma once

#include "EngineAPI.h"

#include <cstdint>

class REngine;
class RStaticMesh;

enum class EPrimitiveMeshType : uint8_t
{
    Cube = 0,
    Plane = 1,
    Sphere = 2,
    Cylinder = 3,
    Cone = 4,
    Capsule = 5
};

// Lazily creates and caches engine-owned unit primitive meshes. The returned
// RStaticMesh assets are transient children of the owning REngine and share
// their CPU geometry and GPU resources across every World using that Engine.
class Engine_API FPrimitiveMeshLibrary
{
public:
    explicit FPrimitiveMeshLibrary(REngine& InEngine);

    RStaticMesh* Get(EPrimitiveMeshType Type);
    bool FindType(const RStaticMesh* Mesh, EPrimitiveMeshType& OutType) const;

    RStaticMesh* Cube() { return Get(EPrimitiveMeshType::Cube); }
    RStaticMesh* Plane() { return Get(EPrimitiveMeshType::Plane); }
    RStaticMesh* Sphere() { return Get(EPrimitiveMeshType::Sphere); }
    RStaticMesh* Cylinder() { return Get(EPrimitiveMeshType::Cylinder); }
    RStaticMesh* Cone() { return Get(EPrimitiveMeshType::Cone); }
    RStaticMesh* Capsule() { return Get(EPrimitiveMeshType::Capsule); }

    // Called by REngine after all Worlds and initialized mesh GPU resources
    // have been released during shutdown.
    void Reset();

private:
    RStaticMesh* Create(EPrimitiveMeshType Type);

    REngine* Engine = nullptr;
    RStaticMesh* CachedMeshes[6] = {};
};
