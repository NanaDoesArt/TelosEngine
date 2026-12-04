#pragma once

// Base type for interfaces published through the modular feature registry.
// Feature interfaces should derive from this type and provide a stable,
// module-independent name through GetModularFeatureName().
//
// A returned feature pointer is borrowed. It is valid only while its provider
// module remains loaded. Do not retain it across module unload/reload.
class IModularFeature
{
public:
    virtual ~IModularFeature() = default;
};
