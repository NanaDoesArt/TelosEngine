if(NOT DEFINED TOOL OR NOT DEFINED FIXTURE_DIRECTORY OR NOT DEFINED OUTPUT_DIRECTORY)
    message(FATAL_ERROR "TOOL, FIXTURE_DIRECTORY and OUTPUT_DIRECTORY are required.")
endif()

set(EXTERNAL_GENERATED_DIRECTORY "${OUTPUT_DIRECTORY}/ExternalGenerated")
set(BASE_GENERATED_DIRECTORY "${OUTPUT_DIRECTORY}/BaseGenerated")
set(DERIVED_GENERATED_DIRECTORY "${OUTPUT_DIRECTORY}/DerivedGenerated")
set(BASE_OUTPUT "${OUTPUT_DIRECTORY}/BaseModuleReflection.gen.cpp")
set(DERIVED_OUTPUT "${OUTPUT_DIRECTORY}/DerivedModuleReflection.gen.cpp")
file(MAKE_DIRECTORY "${OUTPUT_DIRECTORY}")

# Build an external dependency first. Its reflected class must be visible to Clang
# while parsing dependent headers, but must never be emitted into their registrations.
execute_process(
    COMMAND "${TOOL}" --module "ExternalModule"
            --output "${OUTPUT_DIRECTORY}/ExternalModuleReflection.gen.cpp"
            --generated-dir "${EXTERNAL_GENERATED_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}/.."
            --header "${FIXTURE_DIRECTORY}/External.h"
    RESULT_VARIABLE EXTERNAL_RESULT
    OUTPUT_VARIABLE EXTERNAL_STDOUT
    ERROR_VARIABLE EXTERNAL_STDERR
)
if(NOT EXTERNAL_RESULT EQUAL 0)
    message(FATAL_ERROR "External module HeaderTool pass failed (${EXTERNAL_RESULT}): ${EXTERNAL_STDERR}")
endif()

# Build the dependency module. Its own interface and the external reflected class
# are both visible to Clang, but only BaseInterface.h belongs to this pass.
execute_process(
    COMMAND "${TOOL}" --module "BaseModule" --output "${BASE_OUTPUT}"
            --generated-dir "${BASE_GENERATED_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}/.."
            --include-dir "${EXTERNAL_GENERATED_DIRECTORY}"
            --header "${FIXTURE_DIRECTORY}/BaseInterface.h"
    RESULT_VARIABLE BASE_RESULT
    OUTPUT_VARIABLE BASE_STDOUT
    ERROR_VARIABLE BASE_STDERR
)
if(NOT BASE_RESULT EQUAL 0)
    message(FATAL_ERROR "Base module HeaderTool pass failed (${BASE_RESULT}): ${BASE_STDERR}")
endif()

# Parse the dependent module with the base module's public include and generated
# directories. The only declaration of ISensor is in the dependency module.
execute_process(
    COMMAND "${TOOL}" --module "DerivedModule" --output "${DERIVED_OUTPUT}"
            --generated-dir "${DERIVED_GENERATED_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}"
            --include-dir "${FIXTURE_DIRECTORY}/.."
            --include-dir "${EXTERNAL_GENERATED_DIRECTORY}"
            --include-dir "${BASE_GENERATED_DIRECTORY}"
            --header "${FIXTURE_DIRECTORY}/DerivedDevice.h"
    RESULT_VARIABLE DERIVED_RESULT
    OUTPUT_VARIABLE DERIVED_STDOUT
    ERROR_VARIABLE DERIVED_STDERR
)
if(NOT DERIVED_RESULT EQUAL 0)
    message(FATAL_ERROR "Derived module HeaderTool pass failed (${DERIVED_RESULT}): ${DERIVED_STDERR}")
endif()

file(READ "${DERIVED_GENERATED_DIRECTORY}/DerivedDevice.generated.h" DERIVED_HEADER)
string(FIND "${DERIVED_HEADER}"
       "using InterfaceTypes = TInterfaceList<::CrossModule::ISensor>"
       INTERFACE_POSITION)
if(INTERFACE_POSITION EQUAL -1)
    message(FATAL_ERROR
        "Dependent class did not inherit its interface metadata from the dependency module.\n${DERIVED_HEADER}")
endif()

string(FIND "${DERIVED_HEADER}" "using Super = ::RObject" SUPER_POSITION)
if(SUPER_POSITION EQUAL -1)
    message(FATAL_ERROR "Dependent class has an incorrect object superclass.\n${DERIVED_HEADER}")
endif()

file(READ "${DERIVED_OUTPUT}" DERIVED_SOURCE)
string(FIND "${DERIVED_SOURCE}" "REGISTER_OBJECT_CLASS(CrossModule::WSensor)" REGISTRATION_POSITION)
if(REGISTRATION_POSITION EQUAL -1)
    message(FATAL_ERROR "Dependent module registration source omitted WSensor.\n${DERIVED_SOURCE}")
endif()


# Included reflected declarations are semantic dependencies, not generation inputs.
foreach(GENERATED_SOURCE "${BASE_OUTPUT}" "${DERIVED_OUTPUT}")
    file(READ "${GENERATED_SOURCE}" GENERATED_CONTENT)
    string(FIND "${GENERATED_CONTENT}" "CrossModule::FExternalDevice" EXTERNAL_REGISTRATION_POSITION)
    if(NOT EXTERNAL_REGISTRATION_POSITION EQUAL -1)
        message(FATAL_ERROR
            "A dependent module emitted an external module's reflected class: ${GENERATED_SOURCE}\n${GENERATED_CONTENT}")
    endif()
endforeach()

if(EXISTS "${BASE_GENERATED_DIRECTORY}/External.generated.h" OR
   EXISTS "${DERIVED_GENERATED_DIRECTORY}/External.generated.h")
    message(FATAL_ERROR "A dependent module generated a sidecar for an external header.")
endif()

find_program(CLANGXX_EXECUTABLE NAMES clang++-18 clang++)
if(CLANGXX_EXECUTABLE)
    execute_process(
        COMMAND "${CLANGXX_EXECUTABLE}" -std=c++20 -fsyntax-only
                "-I${FIXTURE_DIRECTORY}" "-I${FIXTURE_DIRECTORY}/.." "-I${EXTERNAL_GENERATED_DIRECTORY}" "-I${BASE_GENERATED_DIRECTORY}"
                "-I${DERIVED_GENERATED_DIRECTORY}"
                "${FIXTURE_DIRECTORY}/DerivedDevice.h"
        RESULT_VARIABLE HEADER_COMPILE_RESULT
        OUTPUT_VARIABLE HEADER_COMPILE_STDOUT
        ERROR_VARIABLE HEADER_COMPILE_STDERR
    )
    if(NOT HEADER_COMPILE_RESULT EQUAL 0)
        message(FATAL_ERROR "Cross-module generated sidecars did not compile: ${HEADER_COMPILE_STDERR}")
    endif()

    set(COMPILE_STUB_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}/CompileStubs")
    execute_process(
        COMMAND "${CLANGXX_EXECUTABLE}" -std=c++20 -fsyntax-only
                "-I${COMPILE_STUB_DIRECTORY}" "-I${FIXTURE_DIRECTORY}" "-I${FIXTURE_DIRECTORY}/.."
                "-I${EXTERNAL_GENERATED_DIRECTORY}" "-I${BASE_GENERATED_DIRECTORY}" "-I${DERIVED_GENERATED_DIRECTORY}"
                "${DERIVED_OUTPUT}"
        RESULT_VARIABLE SOURCE_COMPILE_RESULT
        OUTPUT_VARIABLE SOURCE_COMPILE_STDOUT
        ERROR_VARIABLE SOURCE_COMPILE_STDERR
    )
    if(NOT SOURCE_COMPILE_RESULT EQUAL 0)
        message(FATAL_ERROR
            "Cross-module generated registration source did not compile: ${SOURCE_COMPILE_STDERR}")
    endif()
endif()
