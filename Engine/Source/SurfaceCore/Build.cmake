# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")
set(MODULE_PACKAGE_PATH "/Engine/SurfaceCore")

# Modules exposed in this module's Public/ headers (inherited by consumers)
set(PUBLIC_DEPENDENCY_MODULES
)

# Modules used only inside this module's Private/ .cpp files (hidden from consumers)
set(PRIVATE_DEPENDENCY_MODULES
        Engine::Core
)

# Optional compile-only module dependencies (public headers vs private source).
# Use these when you need another module's headers but do not import its DLL symbols.
set(PUBLIC_INTERFACE_DEPENDENCY_MODULES
)

set(PRIVATE_INTERFACE_DEPENDENCY_MODULES
)

# Move Engine::Core to PUBLIC_DEPENDENCY_MODULES as soon as a Public/ header includes a
# Core header (Object/Object.h, Delegates/Delegate.h, ...), or consumers cannot include it.

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
        RmlUi::Core
)

# Optional: modules required at startup but not linked for imported symbols.
# These modules are included in boot order and packaged runtime closure only.
set(RUNTIME_ONLY_DEPENDENCY_MODULES
)
