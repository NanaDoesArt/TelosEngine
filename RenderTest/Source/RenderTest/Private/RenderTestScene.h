#pragma once

class FRenderDevice;
class RWorld;

// Builds the free-fly camera and reference triangle used by the render test project.
// Kept out of RDefaultEngine so ordinary applications start with an empty world.
bool CreateRenderTestScene(RWorld& World, FRenderDevice& Device);
