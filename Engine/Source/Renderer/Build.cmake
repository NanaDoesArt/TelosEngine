# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# Renderer is a renderer-layer module: it describes scene rendering in RenderCore
# terms and does not depend on Surface, Engine, or a backend.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::RenderCore
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::Config
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)
