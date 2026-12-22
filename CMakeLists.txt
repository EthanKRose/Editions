cmake_minimum_required(VERSION 3.28)
project(Editions VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # read by the tidy target

include(CTest)
include(cmake/Warnings.cmake)
include(cmake/Dependencies.cmake)
include(cmake/AddLibrary.cmake)

de_add_library(de_core DIR src/core)

if(BUILD_TESTING)
    add_executable(de_core_tests tests/unit/core/units_test.cpp)
    target_link_libraries(de_core_tests PRIVATE de_core Catch2::Catch2WithMain)
    de_set_warnings(de_core_tests)
    catch_discover_tests(de_core_tests EXTRA_ARGS --rng-seed=1)  # one token: a list arrives joined by ";"

    add_subdirectory(tests/build_rules)
endif()

include(cmake/Lint.cmake)
