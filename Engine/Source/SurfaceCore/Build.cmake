# SurfaceCore exposes backend-independent surface-content contracts.
# It deliberately does not register an RObject package or depend on RObject.
set(LOADING_PHASE "PreDefault")

set(PUBLIC_DEPENDENCY_MODULES
        Engine::Core
)

set(PRIVATE_DEPENDENCY_MODULES
)

set(PUBLIC_INTERFACE_DEPENDENCY_MODULES
)

set(PRIVATE_INTERFACE_DEPENDENCY_MODULES
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

set(THIRD_PARTY_DEPENDENCIES
        RmlUi::Core
)

set(RUNTIME_ONLY_DEPENDENCY_MODULES
)
