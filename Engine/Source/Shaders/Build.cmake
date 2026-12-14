# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PostEngineInit")

# Shader compilation and program creation are built on RenderCore abstractions.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::RenderCore
)

set(PRIVATE_DEPENDENCY_MODULES
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)
