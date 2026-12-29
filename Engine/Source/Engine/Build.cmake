# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")
set(MODULE_PACKAGE_PATH "/Engine/Engine")

set(PUBLIC_DEPENDENCY_MODULES
    # Modules exposed publicly via headers
        Engine::Core
        Engine::Application
        Engine::RObject
        Engine::Asset
        Engine::Surface
        Engine::RenderCore
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::Config
        Engine::SurfaceCore
        Engine::Renderer
        Engine::Shaders
)

set(THIRD_PARTY_DEPENDENCIES
    # External libraries fetched in Project/Dependencies.cmake
)
