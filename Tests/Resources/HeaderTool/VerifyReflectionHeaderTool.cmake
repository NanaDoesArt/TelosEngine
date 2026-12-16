if(NOT DEFINED TOOL OR NOT DEFINED FIXTURE OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "TOOL, FIXTURE and OUTPUT are required.")
endif()

get_filename_component(FIXTURE_DIRECTORY "${FIXTURE}" DIRECTORY)
set(GENERATED_DIRECTORY "${OUTPUT}.generated")

set(DEPENDENCY_FILE "${OUTPUT}.d")
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_Tests" --output "${OUTPUT}"
            --include-dir "${FIXTURE_DIRECTORY}" --generated-dir "${GENERATED_DIRECTORY}"
            --dependency-file "${DEPENDENCY_FILE}" --dependency-target "${OUTPUT}"
            --header "${FIXTURE}"
    RESULT_VARIABLE TOOL_RESULT
    OUTPUT_VARIABLE TOOL_STDOUT
    ERROR_VARIABLE TOOL_STDERR
)
if(NOT TOOL_RESULT EQUAL 0)
    message(FATAL_ERROR "Header tool failed (${TOOL_RESULT}): ${TOOL_STDERR}")
endif()

# The depfile must carry the target and every real header Clang opened during
# discovery, including transitive includes, so the build reruns on shared
# header edits. Intermediate bootstrap sidecars must not leak into it.
if(NOT EXISTS "${DEPENDENCY_FILE}")
    message(FATAL_ERROR "Header tool did not write the dependency file: ${DEPENDENCY_FILE}")
endif()
file(READ "${DEPENDENCY_FILE}" DEPENDENCY_CONTENT)
foreach(EXPECTED_DEPENDENCY "${OUTPUT}" "ReflectionAnnotations.h" "ReflectionFixture.h")
    string(FIND "${DEPENDENCY_CONTENT}" "${EXPECTED_DEPENDENCY}" DEPENDENCY_POSITION)
    if(DEPENDENCY_POSITION EQUAL -1)
        message(FATAL_ERROR
            "Dependency file is missing '${EXPECTED_DEPENDENCY}'.\n${DEPENDENCY_CONTENT}")
    endif()
endforeach()
string(FIND "${DEPENDENCY_CONTENT}" ".HeaderToolStaging" STAGING_DEPENDENCY_POSITION)
if(NOT STAGING_DEPENDENCY_POSITION EQUAL -1)
    message(FATAL_ERROR
        "Dependency file leaked an intermediate staging sidecar.\n${DEPENDENCY_CONTENT}")
endif()

file(READ "${OUTPUT}" GENERATED)
string(FIND "${GENERATED}" "\\n" LITERAL_BACKSLASH_N_POSITION)
if(NOT LITERAL_BACKSLASH_N_POSITION EQUAL -1)
    message(FATAL_ERROR "Generated source contains a literal \\n instead of a line break.\n${GENERATED}")
endif()
foreach(EXPECTED
        "REGISTER_OBJECT_CLASS(Fixture::FRoot)"
        "REGISTER_OBJECT_CLASS(Fixture::FDevice)"
        "REGISTER_OBJECT_CLASS(Fixture::FZOrderingBase)"
        "REGISTER_OBJECT_CLASS(Fixture::FAOrderingDerived)"
        "REGISTER_OBJECT_CLASS(Fixture::FCommentBase)"
        "REGISTER_OBJECT_CLASS(Fixture::FCommentDerived)"
        "REGISTER_OBJECT_CLASS(Fixture::FOuterWithNested)"
        "REGISTER_OBJECT_CLASS(Fixture::FOuterWithNested::FNestedObject)"
        "REGISTER_OBJECT_CLASS(Fixture::Nested::FChild)"
        "REGISTER_OBJECT_CLASS(Fixture::FContainer::FNested)")
    string(FIND "${GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated source is missing '${EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

# Registration order must follow reflected inheritance, not lexical class-name
# order. FChild sorts before FRoot, and FCommentDerived must follow FCommentBase.
string(FIND "${GENERATED}" "REGISTER_OBJECT_CLASS(Fixture::FRoot)" ROOT_POSITION)
string(FIND "${GENERATED}" "REGISTER_OBJECT_CLASS(Fixture::Nested::FChild)" CHILD_POSITION)
if(ROOT_POSITION GREATER_EQUAL CHILD_POSITION)
    message(FATAL_ERROR
        "Derived class Fixture::Nested::FChild was registered before its base Fixture::FRoot.\n${GENERATED}")
endif()
string(FIND "${GENERATED}" "REGISTER_OBJECT_CLASS(Fixture::FZOrderingBase)" ORDERING_BASE_POSITION)
string(FIND "${GENERATED}" "REGISTER_OBJECT_CLASS(Fixture::FAOrderingDerived)" ORDERING_DERIVED_POSITION)
if(ORDERING_BASE_POSITION GREATER_EQUAL ORDERING_DERIVED_POSITION)
    message(FATAL_ERROR
        "Derived class Fixture::FAOrderingDerived was registered before its base Fixture::FZOrderingBase.\n${GENERATED}")
endif()
string(FIND "${GENERATED}" "REGISTER_OBJECT_CLASS(Fixture::FCommentBase)" COMMENT_BASE_POSITION)
string(FIND "${GENERATED}" "REGISTER_OBJECT_CLASS(Fixture::FCommentDerived)" COMMENT_DERIVED_POSITION)
if(COMMENT_BASE_POSITION GREATER_EQUAL COMMENT_DERIVED_POSITION)
    message(FATAL_ERROR
        "Derived class Fixture::FCommentDerived was registered before its base Fixture::FCommentBase.\n${GENERATED}")
endif()

foreach(EXPECTED
        "// Reflected interface: Fixture::ISensor"
        "// Reflected interface: Fixture::IAdvancedSensor"
        "// Reflected interface: Fixture::ICommentSensor"
        "// Reflected interface: Fixture::Data::IInventory")
    string(FIND "${GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated source is missing '${EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

foreach(EXPECTED
        "RegisterReflectedTypeWithMetadata<Fixture::FVector>(FString(\"HeaderTool_Tests\"), ETypeKind::Struct"
        "MakeProperty<Fixture::FVector, &Fixture::FVector::X>"
        "MakeFunction<Fixture::FVector, &Fixture::FVector::Length>"
        "SetMetadata(MakeMetadata"
        "TClassReflection<Fixture::FRoot>::SetMetadata(MakeMetadata({FMetadataEntry{FString(\"Config\"), FString(\"Game\")}, FMetadataEntry{FString(\"Transient\"), FString(\"\")}}))"
        "RegisterReflectedTypeWithMetadata<Fixture::FVector>(FString(\"HeaderTool_Tests\"), ETypeKind::Struct, \"Fixture::FVector\", MakeMetadata({FMetadataEntry{FString(\"Config\"), FString(\"Game\")}, FMetadataEntry{FString(\"Transient\"), FString(\"\")}})"
        "WithMetadata(MakeProperty<Fixture::FVector, &Fixture::FVector::X>"
        "BlueprintCallable"
        "CallInEditor"
        "Transient"
        "Config"
        "RegisterReflectedTypeWithMetadata<Fixture::Data::FPlayerData>(FString(\"HeaderTool_Tests\"), ETypeKind::Struct"
        "MakeProperty<Fixture::Data::FPlayerData, &Fixture::Data::FPlayerData::Health>"
        "RegisterReflectedTypeWithMetadata<Fixture::FCommentStruct>(FString(\"HeaderTool_Tests\"), ETypeKind::Struct"
        "MakeProperty<Fixture::FCommentStruct, &Fixture::FCommentStruct::Value>"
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
        "using Super = ::Fixture::FCommentBase"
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

# A macro defined in a shared header that only one candidate includes must not
# leak into another candidate. The candidate that does not include the defining
# header has to be reparsed in isolation.
set(SHARED_LEAK_DIRECTORY "${OUTPUT}.shared-leak")
file(MAKE_DIRECTORY "${SHARED_LEAK_DIRECTORY}")
file(WRITE "${SHARED_LEAK_DIRECTORY}/SharedSwitches.h" [=[
#pragma once
#define TELOS_SHARED_LEAK_SWITCH 1
]=])
file(WRITE "${SHARED_LEAK_DIRECTORY}/IncludesSwitch.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#include "SharedSwitches.h"
RSTRUCT() struct FSharedLeakDefiner {};
]=])
file(WRITE "${SHARED_LEAK_DIRECTORY}/UsesSwitch.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#ifdef TELOS_SHARED_LEAK_SWITCH
RSTRUCT() struct FSharedLeakVictim {};
#endif
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_SharedLeakTests"
            --output "${SHARED_LEAK_DIRECTORY}/ModuleReflection.cpp"
            --generated-dir "${SHARED_LEAK_DIRECTORY}/Generated"
            --include-dir "${SHARED_LEAK_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${SHARED_LEAK_DIRECTORY}/IncludesSwitch.h"
            --header "${SHARED_LEAK_DIRECTORY}/UsesSwitch.h"
    RESULT_VARIABLE SHARED_LEAK_RESULT
    OUTPUT_VARIABLE SHARED_LEAK_STDOUT
    ERROR_VARIABLE SHARED_LEAK_STDERR
)
if(NOT SHARED_LEAK_RESULT EQUAL 0)
    message(FATAL_ERROR
        "HeaderTool shared-include isolation failed: ${SHARED_LEAK_STDERR}")
endif()
file(READ "${SHARED_LEAK_DIRECTORY}/ModuleReflection.cpp" SHARED_LEAK_GENERATED)
string(FIND "${SHARED_LEAK_GENERATED}" "FSharedLeakDefiner" SHARED_LEAK_DEFINER_POSITION)
if(SHARED_LEAK_DEFINER_POSITION EQUAL -1)
    message(FATAL_ERROR "HeaderTool missed the type in the macro-defining include tree.")
endif()
string(FIND "${SHARED_LEAK_GENERATED}" "FSharedLeakVictim" SHARED_LEAK_VICTIM_POSITION)
if(NOT SHARED_LEAK_VICTIM_POSITION EQUAL -1)
    message(FATAL_ERROR
        "A macro from a shared header leaked into a candidate that did not include it.\n${SHARED_LEAK_GENERATED}")
endif()

# Reflection macros reached through user-defined aliases must still be found.
# Both function-like (`ALIAS() RSTRUCT()`) and object-like (`ALIAS RSTRUCT()`)
# aliases are legal preprocessor forms.
set(ALIAS_DIRECTORY "${OUTPUT}.aliases")
file(MAKE_DIRECTORY "${ALIAS_DIRECTORY}")
file(WRITE "${ALIAS_DIRECTORY}/AliasFixture.h" [=[
#pragma once
#include "ReflectionAnnotations.h"

#define TELOS_TEST_ALIAS_STRUCT() RSTRUCT()
TELOS_TEST_ALIAS_STRUCT() struct FAliasFunctionLike
{
    RPROPERTY() int Value = 0;
};

#define TELOS_TEST_ALIAS_OBJECT RSTRUCT()
TELOS_TEST_ALIAS_OBJECT struct FAliasObjectLike
{
    RPROPERTY() int Value = 0;
};
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_AliasTests"
            --output "${ALIAS_DIRECTORY}/ModuleReflection.cpp"
            --generated-dir "${ALIAS_DIRECTORY}/Generated"
            --include-dir "${ALIAS_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${ALIAS_DIRECTORY}/AliasFixture.h"
    RESULT_VARIABLE ALIAS_RESULT
    OUTPUT_VARIABLE ALIAS_STDOUT
    ERROR_VARIABLE ALIAS_STDERR
)
if(NOT ALIAS_RESULT EQUAL 0)
    message(FATAL_ERROR "HeaderTool alias discovery failed: ${ALIAS_STDERR}")
endif()
file(READ "${ALIAS_DIRECTORY}/ModuleReflection.cpp" ALIAS_GENERATED)
foreach(EXPECTED
        "RegisterReflectedTypeWithMetadata<FAliasFunctionLike>"
        "MakeProperty<FAliasFunctionLike, &FAliasFunctionLike::Value>"
        "RegisterReflectedTypeWithMetadata<FAliasObjectLike>"
        "MakeProperty<FAliasObjectLike, &FAliasObjectLike::Value>")
    string(FIND "${ALIAS_GENERATED}" "${EXPECTED}" ALIAS_POSITION)
    if(ALIAS_POSITION EQUAL -1)
        message(FATAL_ERROR
            "Alias reflection output is missing '${EXPECTED}'.\n${ALIAS_GENERATED}")
    endif()
endforeach()

# Two reflected headers that include the same sidecar basename cannot share a
# flat generated directory because GENERATED() cannot tell which header
# included it. The tool must reject the module with both offending paths.
set(COLLISION_DIRECTORY "${OUTPUT}.collision")
file(MAKE_DIRECTORY "${COLLISION_DIRECTORY}/First")
file(MAKE_DIRECTORY "${COLLISION_DIRECTORY}/Second")
file(WRITE "${COLLISION_DIRECTORY}/First/Collision.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#include "Collision.generated.h"
RSTRUCT() struct FFirstCollision { GENERATED() };
]=])
file(WRITE "${COLLISION_DIRECTORY}/Second/Collision.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#include "Collision.generated.h"
RSTRUCT() struct FSecondCollision { GENERATED() };
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_CollisionTests"
            --output "${COLLISION_DIRECTORY}/ModuleReflection.cpp"
            --generated-dir "${COLLISION_DIRECTORY}/Generated"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${COLLISION_DIRECTORY}/First/Collision.h"
            --header "${COLLISION_DIRECTORY}/Second/Collision.h"
    RESULT_VARIABLE COLLISION_RESULT
    OUTPUT_VARIABLE COLLISION_STDOUT
    ERROR_VARIABLE COLLISION_STDERR
)
if(COLLISION_RESULT EQUAL 0)
    message(FATAL_ERROR "HeaderTool accepted colliding generated sidecar basenames.")
endif()
string(FIND "${COLLISION_STDERR}" "collision" COLLISION_MESSAGE_POSITION)
if(COLLISION_MESSAGE_POSITION EQUAL -1)
    message(FATAL_ERROR
        "Sidecar collision diagnostic did not name the conflict.\n${COLLISION_STDERR}")
endif()

# Unsupported member shapes and declaration contexts must be rejected by the
# header tool with a specific diagnostic, not left for the generated C++ to
# fail on later with an unrelated compiler error.
function(expect_reflection_failure CASE_NAME SOURCE_BODY EXPECTED_MESSAGE)
    set(CASE_DIRECTORY "${OUTPUT}.failure-${CASE_NAME}")
    file(MAKE_DIRECTORY "${CASE_DIRECTORY}")
    file(WRITE "${CASE_DIRECTORY}/Case.h"
        "#pragma once\n#include \"ReflectionAnnotations.h\"\n${SOURCE_BODY}\n")
    execute_process(
        COMMAND "${TOOL}" --module "HeaderTool_Failure_${CASE_NAME}"
                --output "${CASE_DIRECTORY}/ModuleReflection.cpp"
                --generated-dir "${CASE_DIRECTORY}/Generated"
                --include-dir "${FIXTURE_DIRECTORY}"
                --header "${CASE_DIRECTORY}/Case.h"
        RESULT_VARIABLE CASE_RESULT
        OUTPUT_VARIABLE CASE_STDOUT
        ERROR_VARIABLE CASE_STDERR
    )
    if(CASE_RESULT EQUAL 0)
        message(FATAL_ERROR
            "HeaderTool accepted unsupported case '${CASE_NAME}'.\n${CASE_STDOUT}")
    endif()
    string(FIND "${CASE_STDERR}" "${EXPECTED_MESSAGE}" CASE_MESSAGE_POSITION)
    if(CASE_MESSAGE_POSITION EQUAL -1)
        message(FATAL_ERROR
            "Case '${CASE_NAME}' did not report '${EXPECTED_MESSAGE}'.\n${CASE_STDERR}")
    endif()
endfunction()

expect_reflection_failure("bitfield"
    "RSTRUCT() struct FBitfieldBad { RPROPERTY() int Value : 3; };"
    "bit-field")
expect_reflection_failure("reference"
    "RSTRUCT() struct FReferenceBad { RPROPERTY() int& Value; };"
    "reference")
expect_reflection_failure("volatile"
    "RSTRUCT() struct FVolatileBad { RPROPERTY() volatile int Value; };"
    "volatile")
expect_reflection_failure("variadic"
    "RSTRUCT() struct FVariadicBad { RFUNCTION() void Call(int Count, ...); };"
    "variadic")
expect_reflection_failure("ref-qualified"
    "RSTRUCT() struct FRefQualifiedBad { RFUNCTION() void Call() &; };"
    "ref-qualified")
expect_reflection_failure("template"
    "template <typename T> RSTRUCT() struct FTemplateBad {};"
    "template")
expect_reflection_failure("local"
    "inline void FLocalFunction() { RSTRUCT() struct FLocalBad {}; }"
    "inside a function")
expect_reflection_failure("anonymous-namespace"
    "namespace { RSTRUCT() struct FAnonymousNamespaceBad {}; }"
    "anonymous namespace")


# Alias classification must follow the active preprocessor definition, not
# whichever textual definition the include-graph scanner encountered first.
set(ACTIVE_ALIAS_DIRECTORY "${OUTPUT}.active-aliases")
file(MAKE_DIRECTORY "${ACTIVE_ALIAS_DIRECTORY}")
file(WRITE "${ACTIVE_ALIAS_DIRECTORY}/ActiveAliases.h" [=[
#pragma once
#include "ReflectionAnnotations.h"

#if 0
#define TELOS_ACTIVE_ALIAS() RCLASS()
#endif
#define TELOS_ACTIVE_ALIAS() RSTRUCT()
TELOS_ACTIVE_ALIAS() struct FActiveStructAlias {};

#undef TELOS_ACTIVE_ALIAS
#define TELOS_ACTIVE_ALIAS() RCLASS()
#undef TELOS_ACTIVE_ALIAS
#define TELOS_ACTIVE_ALIAS() RSTRUCT()
TELOS_ACTIVE_ALIAS() struct FRedefinedStructAlias {};

#undef TELOS_ACTIVE_ALIAS
#define TELOS_NOT_A_REFLECTION_MACRO()
#define TELOS_ACTIVE_ALIAS() TELOS_NOT_A_REFLECTION_MACRO()
TELOS_ACTIVE_ALIAS() struct FInactiveReflectionAlias {};

#undef RSTRUCT
#define RSTRUCT() TELOS_NOT_A_REFLECTION_MACRO()
RSTRUCT() struct FInactivePrimitiveReflection {};
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_ActiveAliasTests"
            --output "${ACTIVE_ALIAS_DIRECTORY}/ModuleReflection.cpp"
            --generated-dir "${ACTIVE_ALIAS_DIRECTORY}/Generated"
            --include-dir "${ACTIVE_ALIAS_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${ACTIVE_ALIAS_DIRECTORY}/ActiveAliases.h"
    RESULT_VARIABLE ACTIVE_ALIAS_RESULT
    OUTPUT_VARIABLE ACTIVE_ALIAS_STDOUT
    ERROR_VARIABLE ACTIVE_ALIAS_STDERR
)
if(NOT ACTIVE_ALIAS_RESULT EQUAL 0)
    message(FATAL_ERROR
        "HeaderTool active alias resolution failed: ${ACTIVE_ALIAS_STDERR}")
endif()
file(READ "${ACTIVE_ALIAS_DIRECTORY}/ModuleReflection.cpp" ACTIVE_ALIAS_GENERATED)
foreach(EXPECTED "FActiveStructAlias" "FRedefinedStructAlias")
    string(FIND "${ACTIVE_ALIAS_GENERATED}" "${EXPECTED}" ACTIVE_ALIAS_POSITION)
    if(ACTIVE_ALIAS_POSITION EQUAL -1)
        message(FATAL_ERROR
            "Active struct alias '${EXPECTED}' was not reflected.\n${ACTIVE_ALIAS_GENERATED}")
    endif()
endforeach()
foreach(EXPECTED_KIND
        "RegisterReflectedTypeWithMetadata<FActiveStructAlias>"
        "ETypeKind::Struct, \"FActiveStructAlias\""
        "RegisterReflectedTypeWithMetadata<FRedefinedStructAlias>"
        "ETypeKind::Struct, \"FRedefinedStructAlias\"")
    string(FIND "${ACTIVE_ALIAS_GENERATED}" "${EXPECTED_KIND}" ACTIVE_ALIAS_KIND_POSITION)
    if(ACTIVE_ALIAS_KIND_POSITION EQUAL -1)
        message(FATAL_ERROR
            "Active alias was classified using an inactive macro definition; missing '${EXPECTED_KIND}'.\n${ACTIVE_ALIAS_GENERATED}")
    endif()
endforeach()
foreach(UNEXPECTED "FInactiveReflectionAlias" "FInactivePrimitiveReflection")
    string(FIND "${ACTIVE_ALIAS_GENERATED}" "${UNEXPECTED}" ACTIVE_ALIAS_POSITION)
    if(NOT ACTIVE_ALIAS_POSITION EQUAL -1)
        message(FATAL_ERROR
            "Inactive/non-reflection alias '${UNEXPECTED}' was incorrectly reflected.\n${ACTIVE_ALIAS_GENERATED}")
    endif()
endforeach()


# Stateful pragmas are translation-unit state just like macro mutations.
# An unbalanced pack push in one candidate must not alter a later candidate.
set(PRAGMA_DIRECTORY "${OUTPUT}.pragma-isolation")
file(MAKE_DIRECTORY "${PRAGMA_DIRECTORY}")
file(WRITE "${PRAGMA_DIRECTORY}/PackedCandidate.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
#pragma pack(push, 1)
RSTRUCT() struct FPackedCandidate
{
    char Byte;
    int Value;
};
]=])
file(WRITE "${PRAGMA_DIRECTORY}/NormalCandidate.h" [=[
#pragma once
#include "ReflectionAnnotations.h"
RSTRUCT() struct FNormalCandidate
{
    char Byte;
    int Value;
};
static_assert(alignof(FNormalCandidate) == alignof(int),
              "packing state leaked from another candidate header");
]=])
execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_PragmaIsolationTests"
            --output "${PRAGMA_DIRECTORY}/ModuleReflection.cpp"
            --generated-dir "${PRAGMA_DIRECTORY}/Generated"
            --include-dir "${PRAGMA_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --header "${PRAGMA_DIRECTORY}/PackedCandidate.h"
            --header "${PRAGMA_DIRECTORY}/NormalCandidate.h"
    RESULT_VARIABLE PRAGMA_RESULT
    OUTPUT_VARIABLE PRAGMA_STDOUT
    ERROR_VARIABLE PRAGMA_STDERR
)
if(NOT PRAGMA_RESULT EQUAL 0)
    message(FATAL_ERROR
        "HeaderTool did not isolate stateful pragma effects: ${PRAGMA_STDERR}")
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
