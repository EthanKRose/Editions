cmake_minimum_required(VERSION 3.28)
project(rule_case LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
include(${DE_CMAKE_DIR}/Warnings.cmake)
include(${DE_CMAKE_DIR}/AddLibrary.cmake)

add_library(Qt6::Gui INTERFACE IMPORTED GLOBAL)
de_add_library(de_app DIR src/app ALLOWED Qt6::Gui)
target_link_libraries(de_app INTERFACE Qt6::Gui)
