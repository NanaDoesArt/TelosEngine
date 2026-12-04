# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "Default")

set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::RObject
        Engine::Serialization
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)
