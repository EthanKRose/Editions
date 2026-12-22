cmake_minimum_required(VERSION 3.28)
project(rule_case LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
include(${DE_CMAKE_DIR}/Warnings.cmake)
include(${DE_CMAKE_DIR}/AddLibrary.cmake)

# Imported dummies stand in for third-party code, so the case needs neither Qt nor a download.
add_library(Qt6::Gui INTERFACE IMPORTED GLOBAL)
add_library(third::party INTERFACE IMPORTED GLOBAL)

de_add_library(de_core DIR src/core ALLOWED third::party)
de_add_library(de_layout DIR src/layout ALLOWED de_core)
de_add_library(de_app DIR src/app ALLOWED de_core Qt6::Gui QT_ALLOWED)

# Links added later, wrapped, or from another directory are still seen for what they are.
target_link_libraries(de_core PRIVATE $<BUILD_INTERFACE:third::party>)
target_link_libraries(de_layout INTERFACE de_core)
target_link_libraries(de_app INTERFACE Qt6::Gui)
add_subdirectory(extra)

# Headers belong to a static library too, so that AUTOMOC sees them.
get_target_property(sources de_core SOURCES)
if(NOT "${CMAKE_CURRENT_SOURCE_DIR}/src/core/thing.h" IN_LIST sources)
    message(FATAL_ERROR "de_core does not list its headers: ${sources}")
endif()
