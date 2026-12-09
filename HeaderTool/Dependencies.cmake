# Host-side semantic C++ reflection parsing.
# LLVM/Clang are build dependencies of the HeaderTool project only; runtime
# modules and packaged applications do not link against these libraries.
find_package(LLVM REQUIRED CONFIG)
find_package(Clang REQUIRED CONFIG)

# The host executable is a project-owned build target, separate from the
# runtime HeaderTool module and packaged HeaderTool application.
add_subdirectory(Tool)
