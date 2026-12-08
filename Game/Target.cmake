# Mandatory Project Target Descriptor
set(TARGET_TYPE "EXECUTABLE") # Options: EXECUTABLE or LIBRARY
set(ENTRY_POINT_MODULE "Engine::Launch") # Automatically compiled into the executable; owns main().

# Optional additional modules compiled directly into this executable.
# Baking a module also bakes its native dependents to avoid duplicate shared copies.
set(BAKED_IN_MODULES "")
