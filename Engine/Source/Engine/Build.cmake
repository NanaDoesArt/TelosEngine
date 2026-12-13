# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")
set(MODULE_PACKAGE_PATH "/Engine/Engine")

set(PUBLIC_DEPENDENCY_MODULES
    # Modules exposed publicly via headers
        Engine::Core
        Engine::RObject
        Engine::Surface
)

set(PRIVATE_DEPENDENCY_MODULES
    # Configuration is consumed by the default engine, not exposed through Engine's public API.
        Engine::Config
)

set(THIRD_PARTY_DEPENDENCIES
    # External libraries fetched in Project/Dependencies.cmake
)
