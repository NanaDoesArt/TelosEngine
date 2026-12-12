# Copy runtime DLLs reported by CMake for the reflection header tool.
# TARGET_RUNTIME_DLLS can legitimately be empty when LLVM/Clang are linked
# statically or their imported targets do not expose runtime DLL locations.
if(NOT TELOS_RUNTIME_DLLS)
    return()
endif()

string(REPLACE "|" ";" _telos_runtime_dlls "${TELOS_RUNTIME_DLLS}")
foreach(_telos_dll IN LISTS _telos_runtime_dlls)
    if(NOT EXISTS "${_telos_dll}")
        message(FATAL_ERROR
            "[Telos] Reflection header tool runtime DLL does not exist: ${_telos_dll}")
    endif()

    get_filename_component(_telos_dll_name "${_telos_dll}" NAME)
    file(COPY_FILE
        "${_telos_dll}"
        "${TELOS_RUNTIME_DLL_DEST}/${_telos_dll_name}"
        ONLY_IF_DIFFERENT)
endforeach()
