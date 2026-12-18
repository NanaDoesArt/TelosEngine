# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")
set(MODULE_PACKAGE_PATH "/Engine/Engine")

set(PUBLIC_DEPENDENCY_MODULES
    # Modules exposed publicly via headers
        Engine::Core
        Engine::Application
        Engine::RObject
        Engine::Surface
        Engine::RenderCore
        Engine::RHI
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::Renderer
        Engine::Shaders
        # Providers must start before Engine creates the active RHI device.
        Engine::RHI_NRI
        Engine::RHI_LLGL
)

set(THIRD_PARTY_DEPENDENCIES
    # External libraries fetched in Project/Dependencies.cmake
)
