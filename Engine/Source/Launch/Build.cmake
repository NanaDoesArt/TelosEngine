# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")
set(MODULE_LIFETIME_POLICY "Resident")
set(MODULE_PACKAGE_PATH "/Engine/Launch")

set(PUBLIC_DEPENDENCY_MODULES
    # Modules exposed publicly via headers
        Engine::Engine
)

set(PRIVATE_DEPENDENCY_MODULES
    # Hide internal engine wrapper dependencies securely
        Engine::Core
        Engine::RObject
        Engine::Diagnostics
        Engine::Config
)

set(THIRD_PARTY_DEPENDENCIES
    # External libraries fetched in Project/Dependencies.cmake
)
