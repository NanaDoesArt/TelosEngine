# Apply the small CMake-only integration patch required by the pinned LLGL source.
# The engine uses only LLGL's C++ API; C99, C#, and Go wrappers are disabled.
if(NOT DEFINED LLGL_SOURCE_DIR OR NOT IS_DIRECTORY "${LLGL_SOURCE_DIR}")
    message(FATAL_ERROR "[Telos] LLGL patch received an invalid source directory: '${LLGL_SOURCE_DIR}'.")
endif()

set(_llgl_cmake "${LLGL_SOURCE_DIR}/CMakeLists.txt")
if(NOT EXISTS "${_llgl_cmake}")
    message(FATAL_ERROR "[Telos] LLGL source is missing its top-level CMakeLists.txt.")
endif()

file(READ "${_llgl_cmake}" _llgl_cmake_content)
set(_unpatched_declaration "project(LLGL LANGUAGES C CXX CSharp)")
set(_patched_declaration "project(LLGL LANGUAGES C CXX)")
string(FIND "${_llgl_cmake_content}" "${_unpatched_declaration}" _unpatched_index)

if(NOT _unpatched_index EQUAL -1)
    string(REPLACE "${_unpatched_declaration}" "${_patched_declaration}"
        _llgl_cmake_content "${_llgl_cmake_content}")
    file(WRITE "${_llgl_cmake}" "${_llgl_cmake_content}")
    message(STATUS "[Telos] Patched LLGL to configure as a C/C++-only dependency.")
else()
    string(FIND "${_llgl_cmake_content}" "${_patched_declaration}" _patched_index)
    if(_patched_index EQUAL -1)
        message(FATAL_ERROR
            "[Telos] The pinned LLGL CMake project no longer matches the expected CSharp declaration. "
            "Review the dependency patch before updating LLGL.")
    endif()
    message(STATUS "[Telos] LLGL CMake project is already C/C++-only.")
endif()
