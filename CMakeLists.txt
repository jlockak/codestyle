cmake_minimum_required(VERSION 3.20)
project(CStyle VERSION 1.0.0 LANGUAGES C CXX)

option(CSTYLE_ENABLE_SANITIZERS "Enable Address/UndefinedBehavior sanitizers when supported" OFF)
option(CSTYLE_ENABLE_FUZZERS "Build fuzz regression/libFuzzer harnesses" OFF)

if(CSTYLE_ENABLE_SANITIZERS)
    include(CheckCXXSourceCompiles)
    set(_cstyle_san_sample "int main() { return 0; }")
    if(MSVC)
        set(CMAKE_REQUIRED_FLAGS "/fsanitize=address")
        check_cxx_source_compiles("${_cstyle_san_sample}" CSTYLE_HAVE_ASAN)
        set(CMAKE_REQUIRED_FLAGS "")
        if(NOT CSTYLE_HAVE_ASAN)
            message(FATAL_ERROR "CSTYLE_ENABLE_SANITIZERS=ON requested, but /fsanitize=address failed")
        endif()
        add_compile_options(/fsanitize=address /Zi)
    else()
        set(CMAKE_REQUIRED_FLAGS "-fsanitize=address,undefined -fno-omit-frame-pointer")
        check_cxx_source_compiles("${_cstyle_san_sample}" CSTYLE_HAVE_ASAN_UBSAN)
        set(CMAKE_REQUIRED_FLAGS "")
        if(NOT CSTYLE_HAVE_ASAN_UBSAN)
            message(FATAL_ERROR "CSTYLE_ENABLE_SANITIZERS=ON requested, but -fsanitize=address,undefined is not supported by ${CMAKE_CXX_COMPILER_ID}")
        endif()
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

add_library(cstyle_core
    src/core/Formatter.cpp
    src/core/Layout.cpp
    src/core/lex/Lexer.cpp
    src/core/model/LayoutModel.cpp
    src/core/model/LayoutEmit.cpp
    src/core/model/LayoutPolicy.cpp
    src/core/model/LayoutSpacing.cpp
    src/core/model/LayoutExplain.cpp
    src/core/syntax/PreprocessorScope.cpp
    src/core/syntax/MacroAnalysis.cpp
    src/core/syntax/TypeRoleAnalysis.cpp
    src/core/syntax/TemplateAngles.cpp
    src/core/syntax/LayoutAnnotate.cpp
    src/core/syntax/BraceScope.cpp
    src/core/syntax/LayoutClassify.cpp
    src/core/syntax/LayoutRegions.cpp
    src/core/render/BoundaryModel.cpp
    src/core/render/LayoutRender.cpp
    src/core/rewrite/BraceInsertion.cpp
    src/core/rewrite/StatementEnd.cpp
    src/core/rewrite/PostLayout.cpp
    src/core/rewrite/OutputValidation.cpp
    src/core/rewrite/CommentReflow.cpp
    src/core/rewrite/CommentText.cpp
)
add_library(CStyle::cstyle_core ALIAS cstyle_core)
target_include_directories(cstyle_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>)
target_compile_features(cstyle_core PUBLIC cxx_std_20)
set_target_properties(cstyle_core PROPERTIES CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)
add_executable(cstyle
    src/cli/Main.cpp
    src/cli/InputRunner.cpp
    src/cli/Options.cpp
    src/cli/Report.cpp
    src/cli/Diff.cpp
    src/cli/discovery/Discovery.cpp
    src/cli/discovery/Files.cpp
    src/cli/discovery/Ignore.cpp
    src/cli/discovery/IgnoreMatch.cpp
    src/cli/discovery/Git.cpp
    src/cli/discovery/GitProcess.cpp
    src/config/Config.cpp
    src/config/Presets.cpp
)
add_executable(CStyle::cstyle ALIAS cstyle)
target_compile_definitions(cstyle PRIVATE CSTYLE_VERSION="${PROJECT_VERSION}")
target_link_libraries(cstyle PRIVATE cstyle_core Threads::Threads)
if(WIN32)
    target_link_libraries(cstyle PRIVATE shell32)
endif()
if(MINGW)
    target_link_options(cstyle PRIVATE -static)
endif()

add_custom_target(check-style
    COMMAND cstyle --check --strict --config .cstyle --recursive src tests/LexerTest.cpp
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    DEPENDS cstyle
    VERBATIM)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS cstyle cstyle_core EXPORT CStyleTargets
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}")
install(EXPORT CStyleTargets
    FILE CStyleTargets.cmake
    NAMESPACE CStyle::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/CStyle")

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CStyleConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/CStyleConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/CStyle")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/CStyleConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/CStyleConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/CStyleConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/CStyle")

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
    add_test(NAME include_sort
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/IncludeSortTest.py"
                $<TARGET_FILE:cstyle>)
    add_test(NAME selection
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/SelectionTest.py"
                $<TARGET_FILE:cstyle>)
    add_test(NAME git
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/GitTest.py"
                $<TARGET_FILE:cstyle>)
    add_test(NAME report
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/ReportTest.py"
                $<TARGET_FILE:cstyle>)
    add_test(NAME adoption
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/AdoptionTest.py"
                $<TARGET_FILE:cstyle> "${CMAKE_BINARY_DIR}" "${CMAKE_C_COMPILER}" "${CMAKE_CXX_COMPILER}" "$<CONFIG>")
    add_test(NAME parallel
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/ParallelTest.py"
                $<TARGET_FILE:cstyle>)
    add_test(NAME preset_matrix
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/PresetMatrixTest.py"
                $<TARGET_FILE:cstyle> "${CMAKE_C_COMPILER}" "${CMAKE_CXX_COMPILER}"
                "${CMAKE_C_COMPILER_ID}" "${CMAKE_C_SIMULATE_ID}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME property
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/PropertyTest.py"
                $<TARGET_FILE:cstyle> "${CMAKE_C_COMPILER}" "${CMAKE_CXX_COMPILER}"
                "${CMAKE_C_COMPILER_ID}" "${CMAKE_C_SIMULATE_ID}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME release_candidate
        COMMAND Python3::Interpreter "${CMAKE_CURRENT_SOURCE_DIR}/tests/ReleaseCandidateTest.py"
                "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_BINARY_DIR}"
                "$<CONFIG>" "${CMAKE_C_COMPILER}" "${CMAKE_CXX_COMPILER}")
    option(CSTYLE_REQUIRE_EDITOR_TESTS "Fail configure if Node.js for editor tests is unavailable" OFF)
    find_program(NODE_EXECUTABLE node)
    if(NODE_EXECUTABLE)
        add_test(NAME vscode_extension
            COMMAND "${NODE_EXECUTABLE}" --test "${CMAKE_CURRENT_SOURCE_DIR}/editors/vscode/test/formatter.test.js")
        set_tests_properties(vscode_extension PROPERTIES ENVIRONMENT "CSTYLE_CLI=$<TARGET_FILE:cstyle>")
    elseif(CSTYLE_REQUIRE_EDITOR_TESTS)
        message(FATAL_ERROR "Node.js is required when CSTYLE_REQUIRE_EDITOR_TESTS=ON")
    else()
        message(WARNING "Node.js not found; skipping vscode_extension test")
    endif()
    add_executable(lexer_test tests/LexerTest.cpp)
    target_link_libraries(lexer_test PRIVATE cstyle_core)
    add_test(NAME lexer COMMAND lexer_test)
    add_test(NAME format
        COMMAND ${CMAKE_COMMAND} -DCLI=$<TARGET_FILE:cstyle>
                -DFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/FormatTest.cmake)
endif()

if(CSTYLE_ENABLE_FUZZERS)
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_FLAGS "-fsanitize=fuzzer")
    check_cxx_source_compiles(
        "#include <cstddef>\n#include <cstdint>\nextern \"C\" int LLVMFuzzerTestOneInput(const std::uint8_t*, std::size_t) { return 0; }\n"
        CSTYLE_HAVE_LIBFUZZER
    )
    set(CMAKE_REQUIRED_FLAGS "")
    foreach(_fuzz_name IN ITEMS lexer config formatter range)
        add_executable(fuzz_${_fuzz_name} tests/fuzz/fuzz_${_fuzz_name}.cpp)
        target_link_libraries(fuzz_${_fuzz_name} PRIVATE cstyle_core)
        target_include_directories(fuzz_${_fuzz_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
        if(_fuzz_name STREQUAL "config" OR _fuzz_name STREQUAL "formatter" OR _fuzz_name STREQUAL "range")
            target_sources(fuzz_${_fuzz_name} PRIVATE src/config/Config.cpp src/config/Presets.cpp)
        endif()
        if(CSTYLE_HAVE_LIBFUZZER)
            target_compile_definitions(fuzz_${_fuzz_name} PRIVATE CSTYLE_USE_LIBFUZZER=1)
            target_compile_options(fuzz_${_fuzz_name} PRIVATE -fsanitize=fuzzer)
            target_link_options(fuzz_${_fuzz_name} PRIVATE -fsanitize=fuzzer)
        endif()
        if(BUILD_TESTING)
            if(CSTYLE_HAVE_LIBFUZZER)
                add_test(NAME fuzz_${_fuzz_name}_seeds
                    COMMAND fuzz_${_fuzz_name} -runs=0 "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/corpus/${_fuzz_name}")
            else()
                add_test(NAME fuzz_${_fuzz_name}_seeds
                    COMMAND fuzz_${_fuzz_name} "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/corpus/${_fuzz_name}")
            endif()
        endif()
    endforeach()
endif()
