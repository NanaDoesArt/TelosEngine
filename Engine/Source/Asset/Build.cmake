# Asset discovery and persistence sits above the object runtime.
set(LOADING_PHASE "PreDefault")
set(MODULE_LIFETIME_POLICY "Resident")

set(PUBLIC_DEPENDENCY_MODULES
    Engine::RObject
)

set(PRIVATE_DEPENDENCY_MODULES
    Engine::Serialization
)
