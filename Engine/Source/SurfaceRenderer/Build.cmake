# Surface draw-list renderer implementation. The public contract lives in SurfaceCore.
# This backend owns no reflected types or RObject package.
set(LOADING_PHASE "PreDefault")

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
