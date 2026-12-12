function(check input expected language)
    execute_process(COMMAND "${CLI}" --stdin --language "${language}"
        INPUT_FILE "${FIXTURES}/${input}"
        OUTPUT_FILE "${CMAKE_CURRENT_BINARY_DIR}/format-output"
        ERROR_VARIABLE diagnostic RESULT_VARIABLE status)
    if(NOT status EQUAL 0 OR NOT diagnostic STREQUAL "")
        message(FATAL_ERROR "${input} failed (${status}): ${diagnostic}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
        "${CMAKE_CURRENT_BINARY_DIR}/format-output" "${FIXTURES}/${expected}"
        RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "${input} differs from ${expected}")
    endif()
endfunction()

check(add-1.cpp add.expected cpp)
check(add-2.cpp add.expected cpp)
check(add-3.cpp add.expected cpp)
check(add.expected add.expected cpp)
check(pointer.c pointer.expected c)
check(pointer.expected pointer.expected c)
check(reference.cpp reference.expected cpp)
check(reference.expected reference.expected cpp)
check(exclusions.cpp exclusions.expected cpp)
check(exclusions.expected exclusions.expected cpp)
check(protected.cpp protected.expected cpp)
check(protected.expected protected.expected cpp)

foreach(input malformed.cpp incomplete.cpp splice.c)
    execute_process(COMMAND "${CLI}" --stdin --language cpp
        INPUT_FILE "${FIXTURES}/${input}"
        OUTPUT_FILE "${CMAKE_CURRENT_BINARY_DIR}/format-output"
        ERROR_VARIABLE diagnostic RESULT_VARIABLE status)
    if(NOT status EQUAL 3 OR diagnostic STREQUAL "")
        message(FATAL_ERROR "Expected safety failure for ${input}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E compare_files
        "${CMAKE_CURRENT_BINARY_DIR}/format-output" "${FIXTURES}/${input}"
        RESULT_VARIABLE status)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "Refused input ${input} was modified")
    endif()
endforeach()
