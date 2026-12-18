# Patch the pinned NRI v192 D3D12 compatibility declarations.
# Some Windows SDKs define the OMM structs while omitting the older alignment
# macro that NRI uses as a proxy for their presence. The active C++ toolchain
# detects the native declarations; the corresponding target definition then
# prevents NRI's fallback structs from colliding with the SDK declarations.
if(NOT DEFINED NRI_SOURCE_DIR OR NOT IS_DIRECTORY "${NRI_SOURCE_DIR}")
    message(FATAL_ERROR "[Telos] NRI patch received an invalid source directory: '${NRI_SOURCE_DIR}'.")
endif()

set(_nri_shared_d3d12 "${NRI_SOURCE_DIR}/Source/D3D12/SharedD3D12.h")
if(NOT EXISTS "${_nri_shared_d3d12}")
    message(FATAL_ERROR "[Telos] NRI source is missing Source/D3D12/SharedD3D12.h.")
endif()

file(READ "${_nri_shared_d3d12}" _nri_content)
set(_unpatched_guard "#ifndef D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT")
set(_patched_guard "#if !defined(D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_BYTE_ALIGNMENT) && !defined(TELOS_NRI_HAS_NATIVE_D3D12_OMM_TYPES)")
string(FIND "${_nri_content}" "${_unpatched_guard}" _unpatched_index)

if(NOT _unpatched_index EQUAL -1)
    string(REPLACE "${_unpatched_guard}" "${_patched_guard}" _nri_content "${_nri_content}")
    file(WRITE "${_nri_shared_d3d12}" "${_nri_content}")
    message(STATUS "[Telos] Patched NRI's D3D12 OMM fallback guard for Windows SDK compatibility.")
else()
    string(FIND "${_nri_content}" "${_patched_guard}" _patched_index)
    if(_patched_index EQUAL -1)
        message(FATAL_ERROR
            "[Telos] The pinned NRI D3D12 OMM guard changed. Review the dependency patch before updating NRI.")
    endif()
    message(STATUS "[Telos] NRI D3D12 OMM fallback guard is already patched.")
endif()
