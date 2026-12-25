# Third-party code: pinned version and SHA-256. Record each one in THIRD_PARTY.md.
include(FetchContent)

# Qt is installed, not fetched: Homebrew on macOS (on CMake's default search path), CMAKE_PREFIX_PATH elsewhere.
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets PrintSupport)

if(BUILD_TESTING)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
    # One test uses it to stand in for the input methods of macOS and Windows. The app does not need it, and Qt
    # for Linux from its installer may lack it.
    if(NOT TARGET Qt6::GuiPrivate)  # a package of its own since Qt 6.10
        set(QT_NO_PRIVATE_MODULE_WARNING ON)
        find_package(Qt6GuiPrivate 6.8 QUIET)
    endif()
    if(NOT TARGET Qt6::GuiPrivate)
        if(DEFINED ENV{CI} AND (APPLE OR WIN32))
            message(FATAL_ERROR "Qt6GuiPrivate is missing, so CI would not test what those input methods do")
        endif()
        message(STATUS "Qt6GuiPrivate not found: input_method_test runs without some of its cases")
    endif()

    # SYSTEM keeps our warnings and clang-tidy out of Catch2's headers.
    FetchContent_Declare(Catch2
        URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.16.1.tar.gz
        URL_HASH SHA256=d16bd1b8b2364918bd472cb216394acb93bde6784890df0d91bccfb3f28d777d
        SYSTEM
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(Catch2)
    include(${catch2_SOURCE_DIR}/extras/Catch.cmake)
endif()

# SPEC 4.1: grapheme breaks and categories for core. Implements Unicode 18.0.0. Static, linked PRIVATE.
# CACHE because utf8proc's old cmake_minimum_required lets its option() overwrite plain variables.
set(UTF8PROC_INSTALL OFF CACHE BOOL "" FORCE)
set(UTF8PROC_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
block()
    set(BUILD_SHARED_LIBS OFF)
    FetchContent_Declare(utf8proc
        URL https://github.com/JuliaStrings/utf8proc/archive/refs/tags/v2.12.0.tar.gz
        URL_HASH SHA256=f564011d38b2888d583d510b08e69ffa15aa117155db1b9b49ef1dfe1fa25111
        SYSTEM
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(utf8proc)
endblock()

# SPEC 8.2: XML of .docx parts. Only src/io/docx uses it and miniz. Both static, linked PRIVATE.
block()
    set(BUILD_SHARED_LIBS OFF)
    set(PUGIXML_NO_XPATH ON)
    set(PUGIXML_INSTALL OFF)
    FetchContent_Declare(pugixml
        URL https://github.com/zeux/pugixml/releases/download/v1.16/pugixml-1.16.tar.gz
        URL_HASH SHA256=4cee1ca4aad395170f4c7a07824f3bdd41f28316c6e1e1090a1425b278ec0b4b
        SYSTEM
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(pugixml)
endblock()

# SPEC 8.2: the directory of a ZIP file, deflate and CRC-32. The release is one C file without a CMakeLists.txt.
# It writes no archives and opens no files here: our writer needs a sink, and files are for the platform.
enable_language(C)
FetchContent_Declare(miniz
    URL https://github.com/richgel999/miniz/releases/download/3.1.2/miniz-3.1.2.zip
    URL_HASH SHA256=f0446d863f9c19926ad9483c523fdc42e42b8d4a6a431d27e09d49c79a140d9a)
FetchContent_MakeAvailable(miniz)
add_library(miniz STATIC EXCLUDE_FROM_ALL ${miniz_SOURCE_DIR}/miniz.c)
target_include_directories(miniz SYSTEM PUBLIC ${miniz_SOURCE_DIR})
target_compile_definitions(miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ZLIB_APIS
    MINIZ_NO_ARCHIVE_WRITING_APIS)
if(NOT MSVC)
    target_compile_options(miniz PRIVATE -w)
endif()

# SPEC 8.5: CommonMark with tables and strikethrough. Two C files of it: the parser, and the names of the HTML
# entities. SOURCE_SUBDIR has no CMakeLists.txt, so its own programs and install rules stay out.
FetchContent_Declare(md4c
    URL https://github.com/mity/md4c/archive/refs/tags/v0.6.0.tar.gz
    URL_HASH SHA256=4d151298125a81da3b2efa2e0eed8bdb7a9318569804e4fa4d7a2375ab83ef70
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(md4c)
add_library(md4c STATIC EXCLUDE_FROM_ALL ${md4c_SOURCE_DIR}/src/md4c.c ${md4c_SOURCE_DIR}/src/entity.c)
target_include_directories(md4c SYSTEM PUBLIC ${md4c_SOURCE_DIR}/src)
target_compile_definitions(md4c PRIVATE MD4C_USE_UTF8)
if(NOT MSVC)
    target_compile_options(md4c PRIVATE -w)
endif()

# After the fetched code, so only our targets run moc.
set(CMAKE_AUTOMOC ON)
