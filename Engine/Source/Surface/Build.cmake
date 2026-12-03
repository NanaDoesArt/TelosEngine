# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# Surface's public API exposes Core types and the platform-neutral Application window.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::Application
)

set(PRIVATE_DEPENDENCY_MODULES
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
        RmlUi::Core
)
