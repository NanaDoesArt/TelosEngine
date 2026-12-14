# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# The public API exposes source compilation types only. Program creation uses
# RenderCore internally and is published to consumers through RenderCore's service.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::RenderCore
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)
