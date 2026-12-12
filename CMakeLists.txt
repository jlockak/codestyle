cmake_minimum_required(VERSION 3.20)
project(CStyle VERSION 0.6.0 LANGUAGES C CXX)

add_library(cstyle_core src/core/Lexer.cpp src/core/Formatter.cpp src/core/Layout.cpp)
target_include_directories(cstyle_core PUBLIC include)
target_compile_features(cstyle_core PUBLIC cxx_std_20)
set_target_properties(cstyle_core PROPERTIES CXX_EXTENSIONS OFF)

add_executable(cstyle src/cli/Main.cpp src/cli/Files.cpp src/config/Config.cpp)
target_compile_definitions(cstyle PRIVATE CSTYLE_VERSION="${PROJECT_VERSION}")
target_link_libraries(cstyle PRIVATE cstyle_core)
if(MINGW)
    target_link_options(cstyle PRIVATE -static)
endif()

add_custom_target(check-style
    COMMAND cstyle --check --strict --config .cstyle --recursive src include tests/LexerTest.cpp
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS cstyle
    VERBATIM)

include(GNUInstallDirs)
install(TARGETS cstyle cstyle_core)
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 3.8 COMPONENTS Interpreter REQUIRED)
    add_test(NAME cli
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/CliTest.py"
                $<TARGET_FILE:cstyle> "${CMAKE_CURRENT_SOURCE_DIR}/.cstyle")
    add_test(NAME wrapping
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/WrappingTest.py"
                $<TARGET_FILE:cstyle>)
    add_test(NAME coverage
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/CoverageTest.py"
                $<TARGET_FILE:cstyle> "${CMAKE_C_COMPILER}" "${CMAKE_CXX_COMPILER}"
                "${CMAKE_CXX_COMPILER_ID}" "${CMAKE_CXX_COMPILER_FRONTEND_VARIANT}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME preprocessor
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/PreprocessorTest.py"
                $<TARGET_FILE:cstyle> "${CMAKE_C_COMPILER}"
                "${CMAKE_CXX_COMPILER_ID}" "${CMAKE_CXX_COMPILER_FRONTEND_VARIANT}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME comment_reflow
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/CommentReflowTest.py"
                $<TARGET_FILE:cstyle>)
    add_test(NAME options
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/OptionsTest.py"
                $<TARGET_FILE:cstyle>)
    add_test(NAME range
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/RangeTest.py"
                $<TARGET_FILE:cstyle>)
    find_program(NODE_EXECUTABLE node)
    if(NODE_EXECUTABLE)
        add_test(NAME vscode_extension
            COMMAND "${NODE_EXECUTABLE}" --test "${CMAKE_CURRENT_SOURCE_DIR}/editors/vscode/test/formatter.test.js")
        set_tests_properties(vscode_extension PROPERTIES ENVIRONMENT "CSTYLE_CLI=$<TARGET_FILE:cstyle>")
    endif()
    add_executable(lexer_test tests/LexerTest.cpp)
    target_link_libraries(lexer_test PRIVATE cstyle_core)
    add_test(NAME lexer COMMAND lexer_test)
    add_test(NAME format
        COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:cstyle>
                -DFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/FormatTest.cmake)
endif()
