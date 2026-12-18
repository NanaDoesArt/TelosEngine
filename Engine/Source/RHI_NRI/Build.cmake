# Module Build Dependencies & Boot Stage
set(LOADING_PHASE "PreDefault")

set(PUBLIC_DEPENDENCY_MODULES
)

set(PRIVATE_DEPENDENCY_MODULES
        Engine::RHI
)

set(PUBLIC_THIRD_PARTY_DEPENDENCIES
)

# NRI remains private to its provider module.
set(THIRD_PARTY_DEPENDENCIES
        NRI::NRI
)
