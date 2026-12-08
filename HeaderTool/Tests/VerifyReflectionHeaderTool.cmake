if(NOT DEFINED TOOL OR NOT DEFINED FIXTURE OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "TOOL, FIXTURE and OUTPUT are required.")
endif()

execute_process(
    COMMAND "${TOOL}" --module "HeaderTool_Tests" --output "${OUTPUT}" --header "${FIXTURE}"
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

string(FIND "${GENERATED}" "FakeComment" COMMENT_POSITION)
if(NOT COMMENT_POSITION EQUAL -1)
    message(FATAL_ERROR "Clang AST discovery emitted a declaration from a comment.")
endif()
