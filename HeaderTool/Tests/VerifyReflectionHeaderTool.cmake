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
foreach(EXPECTED
        "REGISTER_OBJECT_CLASS(Fixture::FRoot)"
        "REGISTER_OBJECT_CLASS(Fixture::Nested::FChild)"
        "REGISTER_OBJECT_CLASS(Fixture::FContainer::FNested)")
    string(FIND "${GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated source is missing '${EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

foreach(EXPECTED
        "// Reflected interface: Fixture::ISensor"
        "// Reflected interface: Fixture::Data::IInventory")
    string(FIND "${GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated source is missing '${EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

foreach(EXPECTED
        "RREFLECT_TYPE(Fixture::FVector, \"HeaderTool_Tests\")"
        "RREFLECT_TYPE_WITH_MEMBERS(Fixture::Data::FPlayerData, \"HeaderTool_Tests\", ETypeKind::Struct"
        "MakeProperty<Fixture::Data::FPlayerData, &Fixture::Data::FPlayerData::Health>")
    string(FIND "${GENERATED}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated source is missing '${EXPECTED}'.\n${GENERATED}")
    endif()
endforeach()

foreach(NOT_EXPECTED
        "REGISTER_OBJECT_CLASS(Fixture::ISensor)"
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
        "using Super = ::Fixture::FRoot"
        "using InterfaceBases = TInterfaceList<>")
    string(FIND "${GENERATED_HEADER_CONTENT}" "${EXPECTED}" POSITION)
    if(POSITION EQUAL -1)
        message(FATAL_ERROR "Generated sidecar is missing body declaration '${EXPECTED}'.\n${GENERATED_HEADER_CONTENT}")
    endif()
endforeach()
