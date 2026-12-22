# Third-party code: pinned version and SHA-256. Record each one in THIRD_PARTY.md.
include(FetchContent)

# Qt is installed, not fetched: Homebrew on macOS (on CMake's default search path), CMAKE_PREFIX_PATH elsewhere.
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)

if(BUILD_TESTING)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)

    # SYSTEM keeps our warnings and clang-tidy out of Catch2's headers.
    FetchContent_Declare(Catch2
        URL https://github.com/catchorg/Catch2/archive/refs/tags/v3.16.1.tar.gz
        URL_HASH SHA256=d16bd1b8b2364918bd472cb216394acb93bde6784890df0d91bccfb3f28d777d
        SYSTEM
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(Catch2)
    include(${catch2_SOURCE_DIR}/extras/Catch.cmake)
endif()

# After the fetched code, so only our targets run moc.
set(CMAKE_AUTOMOC ON)
