# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit)
set(LOADING_PHASE "PreDefault")

# Core is in the Public/ headers, so it is a public dependency: FWindowDefinition carries an
# FString, and every caller of FApplication::CreateWindow() needs Core's include paths too.
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
)

set(PRIVATE_DEPENDENCY_MODULES
)


set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
        SDL3::SDL3
)