cmake_minimum_required(VERSION 3.28)
project(rule_case LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
include(${DE_CMAKE_DIR}/Warnings.cmake)
include(${DE_CMAKE_DIR}/AddLibrary.cmake)

de_add_library(de_app DIR src/app QT_ALLOWED)
