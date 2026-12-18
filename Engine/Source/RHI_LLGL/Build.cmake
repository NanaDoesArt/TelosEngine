# Module Build Dependencies & Boot Stage
set(LOADING_PHASE "PreDefault")

set(PUBLIC_DEPENDENCY_MODULES
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::RHI
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

# LLGL and enabled platform renderers remain private to this provider.
set(THIRD_PARTY_DEPENDENCIES
        LLGL::LLGL
)

foreach(_llgl_renderer IN ITEMS LLGL_OpenGL LLGL_OpenGLES3 LLGL_Metal)
    if(TARGET ${_llgl_renderer})
        list(APPEND THIRD_PARTY_DEPENDENCIES ${_llgl_renderer})
    endif()
endforeach()
