# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# Shaders publishes the runtime shader-program provider through its public API.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::RenderCore
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::RHI
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
        spirv-cross-glsl
)
