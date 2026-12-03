# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# Public serialization APIs expose Core containers and Reflection type metadata.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::Reflection
)

set(PRIVATE_DEPENDENCY_MODULES
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)
