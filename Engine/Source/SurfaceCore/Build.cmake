# SurfaceCore exposes engine-facing UI contracts. RmlUi itself stays private.
set(LOADING_PHASE "PreDefault")
set(MODULE_PACKAGE_PATH "/Engine/SurfaceCore")

set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::Application
        Engine::RenderCore
)

set(PRIVATE_DEPENDENCY_MODULES
)

set(PUBLIC_INTERFACE_DEPENDENCY_MODULES
)

set(PRIVATE_INTERFACE_DEPENDENCY_MODULES
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
        RmlUi::Core
)

set(RUNTIME_ONLY_DEPENDENCY_MODULES
)
