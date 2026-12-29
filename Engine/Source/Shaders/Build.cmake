# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# Engine::Shaders owns compilation, reflection, backend target selection, and the runtime provider.
# ShaderCooker and runtime shader creation both call the same compiler API.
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
