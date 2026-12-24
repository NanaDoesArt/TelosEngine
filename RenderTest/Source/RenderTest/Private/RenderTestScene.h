#pragma once

class RMaterialInterface;
class RStaticMesh;
class RWorld;

// Builds the free-fly camera and authored reference triangle. The reference
// triangle uses a vertex-color-only material; the small benchmark grid has its
// own textured material.
bool CreateRenderTestScene(
    RWorld& World,
    RStaticMesh& ReferenceMesh,
    RMaterialInterface& Material,
    bool bCreateReferenceTriangle = true);
