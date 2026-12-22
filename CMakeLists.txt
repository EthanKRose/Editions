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
de_add_library(de_app DIR src/app ALLOWED Qt6::Widgets QT_ALLOWED)
target_link_libraries(de_app PRIVATE Qt6::Widgets)

qt_add_executable(editions WIN32 MACOSX_BUNDLE src/app/main.cpp)
target_link_libraries(editions PRIVATE de_app Qt6::Widgets)
de_set_warnings(editions)
if(APPLE)
    set_target_properties(editions PROPERTIES OUTPUT_NAME Editions MACOSX_BUNDLE_BUNDLE_NAME Editions
        MACOSX_BUNDLE_GUI_IDENTIFIER io.github.ethankrose.editions)  # never change: macOS keys user data on it
endif()

if(BUILD_TESTING)
    add_executable(de_core_tests tests/unit/core/units_test.cpp)
    target_link_libraries(de_core_tests PRIVATE de_core Catch2::Catch2WithMain)
    de_set_warnings(de_core_tests)
    catch_discover_tests(de_core_tests EXTRA_ARGS --rng-seed=1)  # one token: a list arrives joined by ";"

    add_executable(main_window_test tests/ui/main_window_test.cpp)
    target_link_libraries(main_window_test PRIVATE de_app Qt6::Widgets Qt6::Test)
    de_set_warnings(main_window_test)
    add_test(NAME ui_main_window COMMAND main_window_test)
    # Without the second variable, Windows sends Qt's test output to the debugger and CTest shows nothing.
    set(ui_test_environment QT_QPA_PLATFORM=offscreen QT_FORCE_STDERR_LOGGING=1)
    if(WIN32)  # the offscreen platform does not look for the system's fonts there
        file(TO_CMAKE_PATH "$ENV{SystemRoot}/Fonts" windows_fonts)
        list(APPEND ui_test_environment "QT_QPA_FONTDIR=${windows_fonts}")
    endif()
    # Starts the real program. Qt loads the probe into it, which closes the window it finds.
    qt_add_plugin(startup_probe PLUGIN_TYPE generic CLASS_NAME StartupProbe tests/ui/startup_probe.cpp)
    set_target_properties(startup_probe PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/test_plugins/generic)
    target_link_libraries(startup_probe PRIVATE Qt6::Gui)
    de_set_warnings(startup_probe)
    add_test(NAME ui_editions_starts
        COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:editions> "-DEXPECT=window shown: Editions" -DEXIT=zero
            -P ${PROJECT_SOURCE_DIR}/tests/expect_run.cmake)

    set_tests_properties(ui_main_window ui_editions_starts
        PROPERTIES ENVIRONMENT "${ui_test_environment}" RUN_SERIAL ON)  # their timers dislike a loaded machine
    set_property(TEST ui_editions_starts APPEND PROPERTY ENVIRONMENT
        QT_PLUGIN_PATH=${PROJECT_BINARY_DIR}/test_plugins QT_QPA_GENERIC_PLUGINS=startup_probe)

    if(DE_SANITIZE)  # proof that the sanitizers are active: each tiny program must be caught
        foreach(probe IN ITEMS "heap_overflow=heap-buffer-overflow" "signed_overflow=signed integer overflow")
            string(REGEX MATCH "^([^=]+)=(.*)$" unused "${probe}")
            set(name ${CMAKE_MATCH_1})
            set(report "${CMAKE_MATCH_2}")
            add_executable(${name} tests/sanitizers/${name}.cpp)
            add_test(NAME sanitizer.${name}
                COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:${name}> "-DEXPECT=${report}" -DEXIT=nonzero
                    -P ${PROJECT_SOURCE_DIR}/tests/expect_run.cmake)
        endforeach()
    endif()

    add_subdirectory(tests/build_rules)
endif()

include(cmake/Lint.cmake)
if(BUILD_TESTING)
    add_dependencies(tidy main_window_test_autogen startup_probe_autogen)  # clang-tidy reads the .moc the test includes
endif()
