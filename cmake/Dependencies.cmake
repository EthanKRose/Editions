# Third-party code: pinned version and SHA-256. Record each one in THIRD_PARTY.md.
include(FetchContent)

# Qt is installed, not fetched: Homebrew on macOS (on CMake's default search path), CMAKE_PREFIX_PATH elsewhere.
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)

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

# After the fetched code, so only our targets run moc.
set(CMAKE_AUTOMOC ON)
