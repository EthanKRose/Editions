cmake_minimum_required(VERSION 3.25)
project(docx_spike C CXX)
set(CMAKE_CXX_STANDARD 20)
include(FetchContent)
FetchContent_Declare(pugi URL https://github.com/zeux/pugixml/releases/download/v1.16/pugixml-1.16.tar.gz
  URL_HASH SHA256=4cee1ca4aad395170f4c7a07824f3bdd41f28316c6e1e1090a1425b278ec0b4b)
FetchContent_Declare(mz URL https://github.com/richgel999/miniz/releases/download/3.1.2/miniz-3.1.2.zip
  URL_HASH SHA256=f0446d863f9c19926ad9483c523fdc42e42b8d4a6a431d27e09d49c79a140d9a SOURCE_SUBDIR none)
FetchContent_MakeAvailable(pugi mz)
add_executable(docx_edit main.cpp ${mz_SOURCE_DIR}/miniz.c)
target_include_directories(docx_edit PRIVATE ${mz_SOURCE_DIR})
target_link_libraries(docx_edit pugixml::pugixml)
