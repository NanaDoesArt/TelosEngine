# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# Surface's public API exposes Core types, the platform-neutral Application window, and
# the render target/viewport types its windows present.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::Application
        Engine::RenderCore
        Engine::SurfaceCore
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::Config
        Engine::SurfaceRenderer
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)
