#pragma once

class RMaterialInterface;
class RStaticMesh;
class RWorld;

// Builds the free-fly camera and the authored-asset reference triangle used by
// the render test project. The mesh and material are loaded from /Game assets.
bool CreateRenderTestScene(
    RWorld& World,
    RStaticMesh& ReferenceMesh,
    RMaterialInterface& Material);
