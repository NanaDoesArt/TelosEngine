# Engine-owned dependency package recipes.
#
# This file is included only when explicitly producing dependency packages.
# Keep upstream-specific target names and public header locations here rather
# than teaching the generic workspace or package producer about mimalloc.
include("${CMAKE_SOURCE_DIR}/Templates/DependencyPackageProducer.cmake")

if(NOT TARGET mimalloc-static)
    message(FATAL_ERROR "[Telos Package] mimalloc package recipe requires the resolved mimalloc-static target.")
endif()
if(NOT mimalloc_SOURCE_DIR OR NOT IS_DIRECTORY "${mimalloc_SOURCE_DIR}/include")
    message(FATAL_ERROR "[Telos Package] Could not locate the pinned mimalloc public include directory.")
endif()

telos_install_dependency_package(mimalloc
    VERSION 2.1.7
    TARGETS mimalloc-static
    INCLUDE_DIRECTORIES "${mimalloc_SOURCE_DIR}/include"
    COMPONENT MimallocPackage
)
