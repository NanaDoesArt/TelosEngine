# Surface draw-list renderer implementation. The public contract lives in SurfaceCore.
set(LOADING_PHASE "PreDefault")
set(MODULE_PACKAGE_PATH "/Engine/SurfaceRenderer")

set(PUBLIC_DEPENDENCY_MODULES
        Engine::SurfaceCore
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::RenderCore
        Engine::Config
)

set(PUBLIC_INTERFACE_DEPENDENCY_MODULES
)

set(PRIVATE_INTERFACE_DEPENDENCY_MODULES
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)

set(RUNTIME_ONLY_DEPENDENCY_MODULES
)
