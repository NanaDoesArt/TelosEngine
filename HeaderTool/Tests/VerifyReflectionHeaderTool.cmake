if(NOT DEFINED TOOL OR NOT DEFINED FIXTURE OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "TOOL, FIXTURE and OUTPUT are required.")
endif()

get_filename_component(FIXTURE_DIRECTORY "${FIXTURE}" DIRECTORY)
set(GENERATED_DIRECTORY "${OUTPUT}.generated")

execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_Tests" --output "${OUTPUT}"
            --include-dir "${FIXTURE_DIRECTORY}" --generated-dir "${GENERATED_DIRECTORY}"
            --header "${FIXTURE}"
    RESULT_VARIABLE TOOL_RESULT
    OUTPUT_VARIABLE TOOL_STDOUT
    ERROR_VARIABLE TOOL_STDERR
)
if(NOT TOOL_RESULT EQUAL 0)
    message(FATAL_ERROR "Header tool failed (${TOOL_RESULT}): ${TOOL_STDERR}")
endif()

file(READ "${OUTPUT}" GENERATED)
string(FIND "${GENERATED}" "\\n" LITERAL_BACKSLASH_N_POSITION)
if(NOT LITERAL_BACKSLASH_N_POSITION EQUAL -1)
    message(FATAL_ERROR "Generated source contains a literal \\n instead of a line break.\\n${GENERATED}")
endif()
foreach(EXPECTED
        "REGISTER_OBJECT_CLASS(Fixture::FRoot)"
        "REGISTER_OBJECT_CLASS(Fixture::FDevice)"
        "REGISTER_OBJECT_CLASS(Fixture::FOuterWithNested)"
        "REGISTER_OBJECT_CLASS(Fixture::FOuterWithNested::FNestedObject)"
        "REGISTER_OBJECT_CLASS(Fixture::Nested::FChild)"
        "REGISTER_OBJECT_CLASS(Fixture::FContainer::FNested)")
    string(FIND "${GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated source is missing '${EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

foreach(EXPECTED
        "// Reflected interface: Fixture::ISensor"
        "// Reflected interface: Fixture::IAdvancedSensor"
        "// Reflected interface: Fixture::Data::IInventory")
    string(FIND "${GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated source is missing '${EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

foreach(EXPECTED
        "RREFLECT_TYPE_WITH_MEMBERS(Fixture::FVector, \"HeaderTool_Tests\", ETypeKind::Struct"
        "MakeProperty<Fixture::FVector, &Fixture::FVector::X>"
        "MakeFunction<Fixture::FVector, &Fixture::FVector::Length>"
        "RREFLECT_TYPE_WITH_MEMBERS(Fixture::Data::FPlayerData, \"HeaderTool_Tests\", ETypeKind::Struct"
        "MakeProperty<Fixture::Data::FPlayerData, &Fixture::Data::FPlayerData::Health>"
        "TClassReflection<Fixture::FRoot>::AddProperty"
        "TClassReflection<Fixture::FRoot>::AddFunction"
        "TGeneratedReflectionAccess<Fixture::FRoot>"
        "GetMember_0()"
        "GetMember_1()"
        "TGeneratedReflectionAccess<Fixture::Data::FPrivatePlayerData>"
        "MakeProperty<Fixture::FRoot, &Fixture::FRoot::PrivateValue>"
        "MakeOwnedFunction<Fixture::FRoot, &Fixture::FRoot::GetPrivateValue>"
        "MakeProperty<Fixture::Data::FPrivatePlayerData, &Fixture::Data::FPrivatePlayerData::Secret>"
        "MakeFunction<Fixture::Data::FPrivatePlayerData, &Fixture::Data::FPrivatePlayerData::ReadSecret>"
        "MakeOwnedOverloadFunction<Fixture::FRoot, static_cast<int (Fixture::FRoot::*)(int) const>"
        "MakeOwnedOverloadFunction<Fixture::FRoot, static_cast<float (Fixture::FRoot::*)(float) const>")
    string(FIND "${GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated source is missing '${EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

foreach(NOT_EXPECTED
        "REGISTER_OBJECT_CLASS(Fixture::ISensor)"
        "REGISTER_OBJECT_CLASS(Fixture::IAdvancedSensor)"
        "REGISTER_OBJECT_CLASS(Fixture::Data::IInventory)"
        "RREFLECT_TYPE(Fixture::ISensor"
        "RREFLECT_TYPE(Fixture::Data::IInventory")
    string(FIND "${GENERATED}" "${NOT_EXPECTED}" POSITION)
    if(NOT POSITION EQUAL -1)
        message(FATAL_ERROR "Interface declaration was incorrectly emitted as a class or struct: '${NOT_EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

string(FIND "${GENERATED}" "FakeComment" COMMENT_POSITION)
if(NOT COMMENT_POSITION EQUAL -1)
    message(FATAL_ERROR "Clang AST discovery emitted a declaration from a comment.")
endif()

set(GENERATED_HEADER "${GENERATED_DIRECTORY}/ReflectionFixture.generated.h")
if(NOT EXISTS "${GENERATED_HEADER}")
    message(FATAL_ERROR "Missing generated sidecar: ${GENERATED_HEADER}")
endif()
file(READ "${GENERATED_HEADER}" GENERATED_HEADER_CONTENT)
string(FIND "${GENERATED_HEADER_CONTENT}" "#define GENERATED()" GENERATED_MACRO_POSITION)
if(GENERATED_MACRO_POSITION EQUAL -1)
    message(FATAL_ERROR "Generated sidecar does not define GENERATED().")
endif()

foreach(EXPECTED
        "using ThisClass = ::Fixture::FRoot"
        "using ThisClass = ::Fixture::FOuterWithNested"
        "using ThisClass = ::Fixture::FOuterWithNested::FNestedObject"
        "using Super = ::Fixture::FRoot"
        "using Super = ::RObject"
        "using InterfaceBases = TInterfaceList<>"
        "using InterfaceBases = TInterfaceList<::Fixture::ISensor>"
        "using InterfaceTypes = TInterfaceList<::Fixture::ISensor>"
        "friend struct TGeneratedReflectionAccess<ThisClass>"
        "friend struct TGeneratedReflectionAccess<::Fixture::Data::FPrivatePlayerData>")
    string(FIND "${GENERATED_HEADER_CONTENT}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated sidecar is missing body declaration '${EXPECTED}'.\n${GENERATED_HEADER_CONTENT}")
    endif()
endforeach()

# Ordinary module headers must not be sent through Clang. Deliberately
# malformed C++ is safe here because the file has no reflection declarations;
# this guards the inexpensive candidate filter against regressing to one AST
# frontend invocation per header.
set(PLAIN_HEADER_DIRECTORY "${OUTPUT}.plain")
set(PLAIN_HEADER "${PLAIN_HEADER_DIRECTORY}/Unrelated.h")
file(MAKE_DIRECTORY "${PLAIN_HEADER_DIRECTORY}")
file(WRITE "${PLAIN_HEADER}" [=[
#define RCLASS()
#define RSTRUCT()
#define RINTERFACE()
// RCLASS() class FCommentOnly {};
/* RSTRUCT() struct FCommentOnly {}; */
constexpr auto Text = u8R"tag(" RCLASS() RSTRUCT() )tag";
struct FUnrelated { this is intentionally not valid C++;
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_PlainHeaderTests"
            --output "${PLAIN_HEADER_DIRECTORY}/ModuleReflection.cpp"
            --generated-dir "${PLAIN_HEADER_DIRECTORY}/Generated"
            --header "${PLAIN_HEADER}"
    RESULT_VARIABLE PLAIN_HEADER_RESULT
    OUTPUT_VARIABLE PLAIN_HEADER_STDOUT
    ERROR_VARIABLE PLAIN_HEADER_STDERR
)
if(NOT PLAIN_HEADER_RESULT EQUAL 0)
    message(FATAL_ERROR
        "HeaderTool attempted to parse a header with no reflection declarations: ${PLAIN_HEADER_STDERR}")
endif()

# Multiple candidate headers sharing an include must be parsed in one
# Clang translation unit. The pragma message is emitted once per frontend;
# seeing it once proves the shared dependency was preprocessed only once.
set(BATCH_DIRECTORY "${OUTPUT}.batch")
file(MAKE_DIRECTORY "${BATCH_DIRECTORY}")
file(WRITE "${BATCH_DIRECTORY}/SharedDependency.h" [=[
#pragma once
#pragma message("TELOS_HEADERTOOL_SHARED_INCLUDE_SENTINEL")
struct FSharedDependency { int Value = 0; };
]=])
file(WRITE "${BATCH_DIRECTORY}/First.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#include "SharedDependency.h"
RSTRUCT \
() struct FBatchFirst { FSharedDependency Shared; };
]=])
file(WRITE "${BATCH_DIRECTORY}/Second.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#include "SharedDependency.h"
RSTRUCT() struct FBatchSecond { FSharedDependency Shared; };
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_BatchTests"
            --output "${BATCH_DIRECTORY}/ModuleReflection.cpp"
            --generated-dir "${BATCH_DIRECTORY}/Generated"
            --include-dir "${BATCH_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${BATCH_DIRECTORY}/First.h"
            --header "${BATCH_DIRECTORY}/Second.h"
    RESULT_VARIABLE BATCH_RESULT
    OUTPUT_VARIABLE BATCH_STDOUT
    ERROR_VARIABLE BATCH_STDERR
)
if(NOT BATCH_RESULT EQUAL 0)
    message(FATAL_ERROR "Batched HeaderTool parse failed: ${BATCH_STDERR}")
endif()
string(REGEX MATCHALL "warning: TELOS_HEADERTOOL_SHARED_INCLUDE_SENTINEL" BATCH_SENTINELS "${BATCH_STDERR}")
list(LENGTH BATCH_SENTINELS BATCH_SENTINEL_COUNT)
if(NOT BATCH_SENTINEL_COUNT EQUAL 1)
    message(FATAL_ERROR
        "Expected shared dependency to be preprocessed once, observed ${BATCH_SENTINEL_COUNT} times.\n${BATCH_STDERR}")
endif()
file(READ "${BATCH_DIRECTORY}/ModuleReflection.cpp" BATCH_GENERATED)
foreach(EXPECTED "FBatchFirst" "FBatchSecond")
    string(FIND "${BATCH_GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Batched reflection output is missing ${EXPECTED}.\n${BATCH_GENERATED}")
    endif()
endforeach()

# A macro defined by one candidate header must not affect another
# candidate header. Normal module source files compile independently, so
# batched discovery must fall back to isolated parsing when a candidate
# changes the preprocessor environment.
set(MACRO_ISOLATION_DIRECTORY "${OUTPUT}.macro-isolation")
file(MAKE_DIRECTORY "${MACRO_ISOLATION_DIRECTORY}")
file(WRITE "${MACRO_ISOLATION_DIRECTORY}/DefinesMacro.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#define TELOS_HEADER_LOCAL_SWITCH 1
RSTRUCT() struct FMacroDefiningType {};
]=])
file(WRITE "${MACRO_ISOLATION_DIRECTORY}/UsesMacro.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#ifdef TELOS_HEADER_LOCAL_SWITCH
RSTRUCT() struct FShouldNotBeDiscovered {};
#endif
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_MacroIsolationTests"
            --output "${MACRO_ISOLATION_DIRECTORY}/ModuleReflection.cpp"
            --generated-dir "${MACRO_ISOLATION_DIRECTORY}/Generated"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${MACRO_ISOLATION_DIRECTORY}/DefinesMacro.h"
            --header "${MACRO_ISOLATION_DIRECTORY}/UsesMacro.h"
    RESULT_VARIABLE MACRO_ISOLATION_RESULT
    OUTPUT_VARIABLE MACRO_ISOLATION_STDOUT
    ERROR_VARIABLE MACRO_ISOLATION_STDERR
)
if(NOT MACRO_ISOLATION_RESULT EQUAL 0)
    message(FATAL_ERROR
        "HeaderTool macro-isolation regression failed: ${MACRO_ISOLATION_STDERR}")
endif()
file(READ "${MACRO_ISOLATION_DIRECTORY}/ModuleReflection.cpp" MACRO_ISOLATION_GENERATED)
string(FIND "${MACRO_ISOLATION_GENERATED}" "FMacroDefiningType" MACRO_DEFINER_POSITION)
if(MACRO_DEFINER_POSITION EQUAL -1)
    message(FATAL_ERROR "HeaderTool failed to discover the type in the macro-defining header.")
endif()
string(FIND "${MACRO_ISOLATION_GENERATED}" "FShouldNotBeDiscovered" MACRO_LEAK_POSITION)
if(NOT MACRO_LEAK_POSITION EQUAL -1)
    message(FATAL_ERROR
        "A macro defined by one candidate header leaked into another candidate header.\n${MACRO_ISOLATION_GENERATED}")
endif()

# Verify that sidecars are removed when a header stops participating in
# reflection, including outputs left by an earlier generation pass.
set(LIFECYCLE_DIRECTORY "${OUTPUT}.lifecycle")
set(LIFECYCLE_GENERATED_DIRECTORY "${LIFECYCLE_DIRECTORY}/Generated")
set(LIFECYCLE_HEADER "${LIFECYCLE_DIRECTORY}/Lifecycle.h")
set(LIFECYCLE_OUTPUT "${LIFECYCLE_DIRECTORY}/ModuleReflection.cpp")
file(MAKE_DIRECTORY "${LIFECYCLE_DIRECTORY}")
file(WRITE "${LIFECYCLE_HEADER}" [=[
#pragma once
#include "ReflectionAnnotations.h"
#include "Lifecycle.generated.h"
RSTRUCT() struct FLifecycleReflected { GENERATED() };
]=])

execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_LifecycleTests"
            --output "${LIFECYCLE_OUTPUT}"
            --generated-dir "${LIFECYCLE_GENERATED_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${LIFECYCLE_HEADER}"
    RESULT_VARIABLE LIFECYCLE_CREATE_RESULT
    OUTPUT_VARIABLE LIFECYCLE_CREATE_STDOUT
    ERROR_VARIABLE LIFECYCLE_CREATE_STDERR
)
if(NOT LIFECYCLE_CREATE_RESULT EQUAL 0)
    message(FATAL_ERROR
        "Header tool failed to create lifecycle fixture sidecar: ${LIFECYCLE_CREATE_STDERR}")
endif()

set(LIFECYCLE_SIDECAR "${LIFECYCLE_GENERATED_DIRECTORY}/Lifecycle.generated.h")
if(NOT EXISTS "${LIFECYCLE_SIDECAR}")
    message(FATAL_ERROR "Header tool did not create lifecycle fixture sidecar.")
endif()

# A failed parse must leave the last successfully published source and
# sidecar untouched rather than replacing the sidecar with bootstrap contents.
file(READ "${LIFECYCLE_OUTPUT}" LIFECYCLE_PREVIOUS_OUTPUT)
file(READ "${LIFECYCLE_SIDECAR}" LIFECYCLE_PREVIOUS_SIDECAR)
file(WRITE "${LIFECYCLE_HEADER}" [=[
#pragma once
#include "ReflectionAnnotations.h"
#include "Lifecycle.generated.h"
RSTRUCT() struct FLifecycleReflected { GENERATED() ;
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_LifecycleTests"
            --output "${LIFECYCLE_OUTPUT}"
            --generated-dir "${LIFECYCLE_GENERATED_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${LIFECYCLE_HEADER}"
    RESULT_VARIABLE LIFECYCLE_FAILURE_RESULT
    OUTPUT_VARIABLE LIFECYCLE_FAILURE_STDOUT
    ERROR_VARIABLE LIFECYCLE_FAILURE_STDERR
)
if(LIFECYCLE_FAILURE_RESULT EQUAL 0)
    message(FATAL_ERROR "HeaderTool unexpectedly accepted a malformed lifecycle header.")
endif()
file(READ "${LIFECYCLE_OUTPUT}" LIFECYCLE_OUTPUT_AFTER_FAILURE)
file(READ "${LIFECYCLE_SIDECAR}" LIFECYCLE_SIDECAR_AFTER_FAILURE)
if(NOT LIFECYCLE_OUTPUT_AFTER_FAILURE STREQUAL LIFECYCLE_PREVIOUS_OUTPUT)
    message(FATAL_ERROR "HeaderTool changed the published registration source after a parse failure.")
endif()
if(NOT LIFECYCLE_SIDECAR_AFTER_FAILURE STREQUAL LIFECYCLE_PREVIOUS_SIDECAR)
    message(FATAL_ERROR "HeaderTool changed the published sidecar after a parse failure.")
endif()

# Keep the header in the explicit input list, but remove its generated include
# and reflected declaration. Its old sidecar must no longer survive the pass.
file(WRITE "${LIFECYCLE_HEADER}" [=[
#pragma once
struct FPlainLifecycleFixture {};
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_LifecycleTests"
            --output "${LIFECYCLE_OUTPUT}"
            --generated-dir "${LIFECYCLE_GENERATED_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${LIFECYCLE_HEADER}"
    RESULT_VARIABLE LIFECYCLE_REMOVE_RESULT
    OUTPUT_VARIABLE LIFECYCLE_REMOVE_STDOUT
    ERROR_VARIABLE LIFECYCLE_REMOVE_STDERR
)
if(NOT LIFECYCLE_REMOVE_RESULT EQUAL 0)
    message(FATAL_ERROR
        "Header tool failed while reconciling lifecycle fixture: ${LIFECYCLE_REMOVE_STDERR}")
endif()
if(EXISTS "${LIFECYCLE_SIDECAR}")
    message(FATAL_ERROR
        "HeaderTool left a stale generated sidecar after its header stopped participating: ${LIFECYCLE_SIDECAR}")
endif()

# Also verify cleanup when a formerly reflected header is removed from the
# module's explicit reflection input list entirely (for example, after deletion
# or a Build.cmake source-list change).
file(WRITE "${LIFECYCLE_HEADER}" [=[
#pragma once
#include "ReflectionAnnotations.h"
#include "Lifecycle.generated.h"
RSTRUCT() struct FLifecycleReflected { GENERATED() };
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_LifecycleTests"
            --output "${LIFECYCLE_OUTPUT}"
            --generated-dir "${LIFECYCLE_GENERATED_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${LIFECYCLE_HEADER}"
    RESULT_VARIABLE LIFECYCLE_RECREATE_RESULT
    OUTPUT_VARIABLE LIFECYCLE_RECREATE_STDOUT
    ERROR_VARIABLE LIFECYCLE_RECREATE_STDERR
)
if(NOT LIFECYCLE_RECREATE_RESULT EQUAL 0)
    message(FATAL_ERROR
        "Header tool failed to recreate lifecycle fixture sidecar: ${LIFECYCLE_RECREATE_STDERR}")
endif()
if(NOT EXISTS "${LIFECYCLE_SIDECAR}")
    message(FATAL_ERROR "Header tool did not recreate lifecycle fixture sidecar.")
endif()

execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_LifecycleTests"
            --output "${LIFECYCLE_OUTPUT}"
            --generated-dir "${LIFECYCLE_GENERATED_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
    RESULT_VARIABLE LIFECYCLE_DROP_RESULT
    OUTPUT_VARIABLE LIFECYCLE_DROP_STDOUT
    ERROR_VARIABLE LIFECYCLE_DROP_STDERR
)
if(NOT LIFECYCLE_DROP_RESULT EQUAL 0)
    message(FATAL_ERROR
        "Header tool failed after lifecycle header left the input list: ${LIFECYCLE_DROP_STDERR}")
endif()
if(EXISTS "${LIFECYCLE_SIDECAR}")
    message(FATAL_ERROR
        "HeaderTool left a stale sidecar after its header left the explicit input list: ${LIFECYCLE_SIDECAR}")
endif()
file(READ "${LIFECYCLE_OUTPUT}" LIFECYCLE_EMPTY_OUTPUT)
string(FIND "${LIFECYCLE_EMPTY_OUTPUT}" "FLifecycleReflected" LIFECYCLE_STALE_REGISTRATION)
if(NOT LIFECYCLE_STALE_REGISTRATION EQUAL -1)
    message(FATAL_ERROR
        "HeaderTool retained a registration after its header left the explicit input list.")
endif()

find_program(CLANGXX_EXECUTABLE NAMES clang++-18 clang++)
if(CLANGXX_EXECUTABLE)
    execute_process(
        COMMAND "${CLANGXX_EXECUTABLE}" -std=c++20 -fsyntax-only
                "-I${FIXTURE_DIRECTORY}" "-I${GENERATED_DIRECTORY}" "${FIXTURE}"
        RESULT_VARIABLE FIXTURE_COMPILE_RESULT
        OUTPUT_VARIABLE FIXTURE_COMPILE_STDOUT
        ERROR_VARIABLE FIXTURE_COMPILE_STDERR
    )
    if(NOT FIXTURE_COMPILE_RESULT EQUAL 0)
        message(FATAL_ERROR "Generated sidecar did not compile: ${FIXTURE_COMPILE_STDERR}")
    endif()

    set(COMPILE_STUB_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/CompileStubs")
    execute_process(
        COMMAND "${CLANGXX_EXECUTABLE}" -std=c++20 -fsyntax-only
                "-I${COMPILE_STUB_DIRECTORY}" "-I${FIXTURE_DIRECTORY}"
                "-I${GENERATED_DIRECTORY}" "${OUTPUT}"
        RESULT_VARIABLE GENERATED_SOURCE_COMPILE_RESULT
        OUTPUT_VARIABLE GENERATED_SOURCE_COMPILE_STDOUT
        ERROR_VARIABLE GENERATED_SOURCE_COMPILE_STDERR
    )
    if(NOT GENERATED_SOURCE_COMPILE_RESULT EQUAL 0)
        message(FATAL_ERROR
            "Generated module registration source did not compile: ${GENERATED_SOURCE_COMPILE_STDERR}")
    endif()
endif()
