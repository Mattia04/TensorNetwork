cmake_minimum_required(VERSION 4.3)

set(CMAKE_OSX_SYSROOT macosx)   # lets clang-tidy find the standard headers on macOS (ignored on Linux)

project(TensorNetwork LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)   # fail instead of falling back to an older standard
set(CMAKE_CXX_EXTENSIONS OFF)         # -std=c++23, not -std=gnu++23: no compiler-specific extensions

# Options below apply to every target defined after them.
if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    # debug preset: no optimisation, sanitizers, all warnings
    add_compile_options(-O0 -g
            -fsanitize=address,undefined       # memory errors and undefined behaviour
            -fno-sanitize-recover=undefined    # abort on the first UB, so tests fail
            -fno-omit-frame-pointer            # full stack traces in sanitizer reports
            -Wall
            -Wextra
            -Wpedantic
            -Wconversion
            -Wsign-conversion
            -Wshadow
            -Wold-style-cast
            -Wnon-virtual-dtor
            -Woverloaded-virtual
            -Wnull-dereference
            -Wdouble-promotion)

    add_link_options(-fsanitize=address,undefined)   # links the sanitizer runtimes

    add_compile_definitions(TN_CHECKS                             # enables TN_ASSERT
            _LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_DEBUG   # bounds checks in libc++ (clang)
            _GLIBCXX_ASSERTIONS)                                  # bounds checks in libstdc++ (GCC)

    # clang-tidy from the uv environment runs on every file; configure fails if it is missing
    find_program(TN_CLANG_TIDY clang-tidy
            HINTS "${CMAKE_SOURCE_DIR}/analysis/.venv/bin"
            NO_DEFAULT_PATH
            REQUIRED)
    set(CMAKE_CXX_CLANG_TIDY "${TN_CLANG_TIDY}")

elseif (CMAKE_BUILD_TYPE STREQUAL "Release")
    # simulation preset: full optimisation for this CPU, symbols kept for profilers
    add_compile_options(-O3 -g -fno-omit-frame-pointer)
    if (CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
        add_compile_options(-mcpu=native)    # ARM spelling
    else ()
        add_compile_options(-march=native)   # x86 spelling
    endif ()
endif ()

add_executable(tn sim/main.cpp)   # the simulation program

target_include_directories(tn PRIVATE include)

if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    include(FetchContent)
    FetchContent_Declare(doctest
            GIT_REPOSITORY https://github.com/doctest/doctest.git
            GIT_TAG v2.5.3
            GIT_SHALLOW TRUE    # only that version
            SYSTEM)             # system headers: no warnings, no clang-tidy
    FetchContent_MakeAvailable(doctest)

    enable_testing()

    add_executable(tn_tests
            tests/test_build_info.cpp
            tests/test_assert.cpp)

    target_include_directories(tn_tests PRIVATE include)
    target_link_libraries(tn_tests PRIVATE doctest::doctest_with_main)

    add_test(NAME tn_tests COMMAND tn_tests)
endif ()
