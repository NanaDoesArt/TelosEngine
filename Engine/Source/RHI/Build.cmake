# Module Build Dependencies & Boot Stage
# Loading Phases: PreDefault, Default, PostEngineInit
set(LOADING_PHASE "PreDefault")

# Modules exposed in this module's Public/ headers (inherited by consumers)
set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
        Engine::Reflection
)

# Modules used only inside this module's Private/ .cpp files (hidden from consumers)
set(PRIVATE_DEPENDENCY_MODULES
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

# Graphics implementations are private to the RHI module.
# LLGL owns the GL-family/Metal paths; NRI owns Vulkan/Direct3D.
set(THIRD_PARTY_DEPENDENCIES
        LLGL::LLGL
        NRI::NRI
)

# LLGL builds platform-specific renderer libraries alongside its core target.
# Link only the renderers enabled by the dependency configuration on this host.
foreach(_llgl_renderer IN ITEMS
        LLGL_OpenGL
        LLGL_OpenGLES3
        LLGL_Metal
        LLGL_WebGL)
    if(TARGET ${_llgl_renderer})
        list(APPEND THIRD_PARTY_DEPENDENCIES ${_llgl_renderer})
    endif()
endforeach()
