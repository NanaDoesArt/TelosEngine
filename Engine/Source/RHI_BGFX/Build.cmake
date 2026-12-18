# Module Build Dependencies & Boot Stage
set(LOADING_PHASE "PreDefault")
set(MODULE_LIFETIME_POLICY "Resident")

# BGFX is a backend implementation detail. Only its adapter module links it.
set(PRIVATE_DEPENDENCY_MODULES
        Engine::Core
        Engine::RHI
)

set(THIRD_PARTY_DEPENDENCIES
        bgfx
)
