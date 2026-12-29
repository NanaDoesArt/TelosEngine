# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")
set(MODULE_PACKAGE_PATH "/RenderTest/RenderTest")

set(PUBLIC_DEPENDENCY_MODULES
    Engine::Engine
    Engine::RenderCore
)

set(PRIVATE_DEPENDENCY_MODULES
    Engine::Config
    Engine::RHI
    Engine::Surface
    Engine::SurfaceCore
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)
