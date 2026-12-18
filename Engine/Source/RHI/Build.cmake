# Module Build Dependencies & Boot Stage
set(LOADING_PHASE "PreDefault")

# The common RHI owns only backend-neutral interfaces and device selection.
# Concrete implementations live in Engine::RHI_NRI and Engine::RHI_LLGL.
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
