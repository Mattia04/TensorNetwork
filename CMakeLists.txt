cmake_minimum_required(VERSION 4.3)

# Lets clang-tidy find the macOS standard headers; ignored on Linux.
set(CMAKE_OSX_SYSROOT macosx)

project(TensorNetwork LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)   # no compiler-specific extensions

option(TN_PROFILE "Compile the TN_PROFILE_SCOPE timers in" ON)


# ---- Build flags: every target gets them ------------------------------------

if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    if (TN_PROFILE)
        message(FATAL_ERROR "TN_PROFILE needs the simulation build: timings at -O0 are meaningless.")
    endif ()

    # debug preset: no optimisation, sanitizers, all warnings
    add_compile_options(-O0 -g
            -fsanitize=address,undefined
            -fno-sanitize-recover=undefined   # abort on undefined behaviour, so the test fails
            -fno-omit-frame-pointer           # full stack traces in sanitizer reports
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
    add_link_options(-fsanitize=address,undefined)
    add_compile_definitions(
            TN_CHECKS                                             # turns TN_ASSERT on
            _LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_DEBUG   # bounds checks, clang's library
            _GLIBCXX_ASSERTIONS)                                  # bounds checks, GCC's library

    # clang-tidy from the uv environment checks every file as it compiles
    find_program(TN_CLANG_TIDY clang-tidy
            HINTS "${CMAKE_SOURCE_DIR}/analysis/.venv/bin" NO_DEFAULT_PATH REQUIRED)
    set(CMAKE_CXX_CLANG_TIDY "${TN_CLANG_TIDY}")

elseif (CMAKE_BUILD_TYPE STREQUAL "Release")
    # simulation preset: -g and frame pointers let Instruments/perf name the slow functions
    add_compile_options(-O3 -g -fno-omit-frame-pointer -Wall -Wextra -Wpedantic)
    # optimise for this machine's CPU; ARM and x86 compilers spell the flag differently
    if (CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
        add_compile_options(-mcpu=native)
    else ()
        add_compile_options(-march=native)
    endif ()

    if (TN_PROFILE)
        add_compile_definitions(TN_PROFILE)   # turns on profiling_enabled and TN_PROFILE_SCOPE
    endif ()

else ()
    message(FATAL_ERROR "CMAKE_BUILD_TYPE must be Debug or Release: configure with cmake --preset <name>.")
endif ()


# ---- Program ----------------------------------------------------------------

find_package(Threads REQUIRED)   # adds -pthread where std::thread needs it

# Everything except main(), compiled once and linked by both tn and tn_tests.
# PUBLIC: targets linking tn_core get it too; PRIVATE: only tn_core's own files.
add_library(tn_core STATIC src/profile.cpp)
target_include_directories(tn_core PUBLIC include)
target_link_libraries(tn_core PUBLIC Threads::Threads)
# profiles/ goes in the repository, whatever folder the program runs from
target_compile_definitions(tn_core PRIVATE TN_REPO_DIR="${CMAKE_SOURCE_DIR}")

add_executable(tn sim/main.cpp)
target_link_libraries(tn PRIVATE tn_core)


# ---- Tests (debug only) -----------------------------------------------------

if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    include(FetchContent)
    FetchContent_Declare(doctest
            GIT_REPOSITORY https://github.com/doctest/doctest.git
            GIT_TAG v2.5.3
            GIT_SHALLOW TRUE
            SYSTEM)   # no warnings or clang-tidy on doctest's own code
    FetchContent_MakeAvailable(doctest)

    add_executable(tn_tests
            tests/test_build_info.cpp
            tests/test_assert.cpp
            tests/test_profile.cpp)
    target_link_libraries(tn_tests PRIVATE tn_core doctest::doctest_with_main)   # doctest provides main()

    enable_testing()
    add_test(NAME tn_tests COMMAND tn_tests)
endif ()
