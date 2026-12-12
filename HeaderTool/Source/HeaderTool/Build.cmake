# Module Build Dependencies & Boot Stage
# HeaderTool's implementation is a host-side build tool. It does not depend
# on the engine runtime and is built before runtime projects need reflection.
set(LOADING_PHASE "PostEngineInit")

set(PUBLIC_DEPENDENCY_MODULES "")
set(PRIVATE_DEPENDENCY_MODULES "")
set(PUBLIC_THIRD_PARTY_DEPENDENCIES "")
set(THIRD_PARTY_DEPENDENCIES "")
