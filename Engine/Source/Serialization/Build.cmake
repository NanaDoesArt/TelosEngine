# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# Archive interfaces expose Core containers and strings to consumers.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
)

set(PRIVATE_DEPENDENCY_MODULES
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
)
