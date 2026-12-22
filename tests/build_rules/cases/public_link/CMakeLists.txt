cmake_minimum_required(VERSION 3.28)
project(rule_case LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
include(${DE_CMAKE_DIR}/Warnings.cmake)
include(${DE_CMAKE_DIR}/AddLibrary.cmake)

add_library(third::party INTERFACE IMPORTED GLOBAL)
de_add_library(de_core DIR src/core ALLOWED third::party)
target_link_libraries(de_core PUBLIC third::party)
