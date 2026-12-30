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

de_add_library(de_core DIR src/core ALLOWED utf8proc)
target_link_libraries(de_core PRIVATE utf8proc)
de_add_library(de_layout DIR src/layout ALLOWED de_core)
target_link_libraries(de_layout PUBLIC de_core)
de_add_library(de_io_base DIR src/io/base ALLOWED de_core)
target_link_libraries(de_io_base PUBLIC de_core)
de_add_library(de_platform DIR src/platform ALLOWED de_core de_layout de_io_base Qt6::Gui QT_ALLOWED)
target_link_libraries(de_platform PUBLIC de_layout de_io_base PRIVATE Qt6::Gui)
de_add_library(de_io_docx DIR src/io/docx ALLOWED de_io_base pugixml miniz)
target_link_libraries(de_io_docx PUBLIC de_io_base PRIVATE pugixml miniz)
de_add_library(de_io_text DIR src/io/text ALLOWED de_io_base)
target_link_libraries(de_io_text PUBLIC de_io_base)
de_add_library(de_io_markdown DIR src/io/markdown ALLOWED de_io_base md4c)
target_link_libraries(de_io_markdown PUBLIC de_io_base PRIVATE md4c)
de_add_library(de_io_pdf DIR src/io/pdf ALLOWED de_io_base de_layout de_platform Qt6::Gui QT_ALLOWED)
target_link_libraries(de_io_pdf PUBLIC de_io_base de_layout PRIVATE de_platform Qt6::Gui)
de_add_library(de_io_rtf DIR src/io/rtf ALLOWED de_io_base)
target_link_libraries(de_io_rtf PUBLIC de_io_base)
de_add_library(de_app DIR src/app ALLOWED de_platform de_io_base de_io_docx de_io_text de_io_markdown de_io_rtf
    de_io_pdf Qt6::Widgets Qt6::PrintSupport QT_ALLOWED)
target_link_libraries(de_app PRIVATE de_platform de_io_base de_io_docx de_io_text de_io_markdown de_io_rtf
    de_io_pdf Qt6::Widgets Qt6::PrintSupport)

qt_add_executable(editions WIN32 MACOSX_BUNDLE src/app/main.cpp)
target_link_libraries(editions PRIVATE de_app Qt6::Widgets)
de_set_warnings(editions)
if(APPLE)
    set_target_properties(editions PROPERTIES OUTPUT_NAME Editions MACOSX_BUNDLE_BUNDLE_NAME Editions
        MACOSX_BUNDLE_GUI_IDENTIFIER io.github.ethankrose.editions  # never change: macOS keys user data on it
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION} MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_INFO_PLIST ${PROJECT_SOURCE_DIR}/packaging/Info.plist.in)
endif()
add_subdirectory(packaging)

if(BUILD_TESTING)
    add_executable(de_core_tests tests/support/debug_reports.cpp
        tests/unit/core/anchor_test.cpp
        tests/unit/core/block_list_test.cpp
        tests/unit/core/cell_selection_test.cpp
        tests/unit/core/commands_random_test.cpp
        tests/unit/core/columns_test.cpp
        tests/unit/core/comments_test.cpp
        tests/unit/core/contents_test.cpp
        tests/unit/core/default_document_test.cpp
        tests/unit/core/document_test.cpp
        tests/unit/core/editor_random_test.cpp
        tests/unit/core/editor_test.cpp
        tests/unit/core/equality_test.cpp
        tests/unit/core/field_values_test.cpp
        tests/unit/core/fields_test.cpp
        tests/unit/core/format_commands_test.cpp
        tests/unit/core/format_copy_test.cpp
        tests/unit/core/graphemes_test.cpp
        tests/unit/core/find_test.cpp
        tests/unit/core/image_layout_test.cpp
        tests/unit/core/images_test.cpp
        tests/unit/core/letter_case_test.cpp
        tests/unit/core/legal_text_test.cpp
        tests/unit/core/list_labels_test.cpp
        tests/unit/core/long_documents_test.cpp
        tests/unit/core/mapping_test.cpp
        tests/unit/core/merge_cells_test.cpp
        tests/unit/core/merged_rows_test.cpp
        tests/unit/core/notes_test.cpp
        tests/unit/core/outline_test.cpp
        tests/unit/core/paste_cells_test.cpp
        tests/unit/core/paste_random_test.cpp
        tests/unit/core/paste_test.cpp
        tests/unit/core/plain_text_test.cpp
        tests/unit/core/resolve_ranges_test.cpp
        tests/unit/core/resolve_tables_test.cpp
        tests/unit/core/resolve_test.cpp
        tests/unit/core/resolver_test.cpp
        tests/unit/core/result_test.cpp
        tests/unit/core/revisions_paste_test.cpp
        tests/unit/core/revisions_random_test.cpp
        tests/unit/core/revisions_sequences_random_test.cpp
        tests/unit/core/revisions_tables_test.cpp
        tests/unit/core/revisions_test.cpp
        tests/unit/core/sections_test.cpp
        tests/unit/core/slice_test.cpp
        tests/unit/core/step_blocks_test.cpp
        tests/unit/core/step_random_test.cpp
        tests/unit/core/step_test.cpp
        tests/unit/core/table_commands_random_test.cpp
        tests/unit/core/table_commands_test.cpp
        tests/unit/core/styles_test.cpp
        tests/unit/core/table_format_test.cpp
        tests/unit/core/table_repair_test.cpp
        tests/unit/core/table_style_test.cpp
        tests/unit/core/text_commands_test.cpp
        tests/unit/core/units_test.cpp
        tests/unit/core/validate_random_test.cpp
        tests/unit/core/validate_test.cpp
        tests/unit/core/validate_touched_test.cpp)
    target_include_directories(de_core_tests PRIVATE tests)  # support/build.h
    # utf8proc: the grapheme property test compares against a plain walk from the start of the text.
    target_link_libraries(de_core_tests PRIVATE de_core utf8proc Catch2::Catch2WithMain)
    target_compile_definitions(de_core_tests PRIVATE DE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures")
    de_set_warnings(de_core_tests)
    # one token: a list arrives joined by ";". The timeout catches a grapheme walk that turns quadratic.
    catch_discover_tests(de_core_tests EXTRA_ARGS --rng-seed=1 PROPERTIES TIMEOUT 120)

    # std::getenv, in each test program that uses the generator
    set_source_files_properties(tests/property/generator.cpp PROPERTIES
        COMPILE_DEFINITIONS $<$<CXX_COMPILER_ID:MSVC>:_CRT_SECURE_NO_WARNINGS>)

    add_executable(de_layout_tests tests/support/debug_reports.cpp
        tests/property/edit_commands.cpp
        tests/property/find_commands.cpp
        tests/property/generator.cpp
        tests/property/layout_commands.cpp
        tests/property/start_document.cpp
        tests/support/golden.cpp
        tests/unit/layout/cell_borders_random_test.cpp
        tests/unit/layout/column_limits_test.cpp
        tests/unit/layout/columns_test.cpp
        tests/unit/layout/derived_data_test.cpp
        tests/unit/layout/fake_shaper_test.cpp
        tests/unit/layout/flow_cache_test.cpp
        tests/unit/layout/floats_limits_test.cpp
        tests/unit/layout/floats_random_test.cpp
        tests/unit/layout/floats_test.cpp
        tests/unit/layout/geometry_columns_test.cpp
        tests/unit/layout/geometry_floats_test.cpp
        tests/unit/layout/geometry_header_test.cpp
        tests/unit/layout/geometry_notes_test.cpp
        tests/unit/layout/geometry_table_test.cpp
        tests/unit/layout/geometry_test.cpp
        tests/unit/layout/golden_test.cpp
        tests/unit/layout/headers_test.cpp
        tests/unit/layout/inline_content_cache_test.cpp
        tests/unit/layout/inline_content_random_test.cpp
        tests/unit/layout/inline_content_test.cpp
        tests/unit/layout/layout_job_random_test.cpp
        tests/unit/layout/layout_job_test.cpp
        tests/unit/layout/line_breaker_test.cpp
        tests/unit/layout/line_floats_test.cpp
        tests/unit/layout/line_golden_test.cpp
        tests/unit/layout/main.cpp
        tests/unit/layout/mixed_random_test.cpp
        tests/unit/layout/notes_limits_test.cpp
        tests/unit/layout/notes_merged_test.cpp
        tests/unit/layout/notes_test.cpp
        tests/unit/layout/offset_map_test.cpp
        tests/unit/layout/page_builder_test.cpp
        tests/unit/layout/page_golden_test.cpp
        tests/unit/layout/page_numbers_test.cpp
        tests/unit/layout/page_random_test.cpp
        tests/unit/layout/sections_test.cpp
        tests/unit/layout/shaped_store_test.cpp
        tests/unit/layout/table_merged_test.cpp
        tests/unit/layout/table_test.cpp
        tests/unit/layout/table_widths_test.cpp)
    target_include_directories(de_layout_tests PRIVATE tests)
    target_link_libraries(de_layout_tests PRIVATE de_layout Catch2::Catch2)
    target_compile_definitions(de_layout_tests PRIVATE DE_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden")
    de_set_warnings(de_layout_tests)
    if(DE_SANITIZE)
        target_compile_definitions(de_layout_tests PRIVATE DE_BOUNDS_RANDOM_LAYOUT)
    endif()
    # 300: with a sanitizer, the random documents of one test take about two minutes.
    catch_discover_tests(de_layout_tests TEST_PREFIX "layout: " PROPERTIES TIMEOUT 300)

    add_executable(de_platform_tests tests/platform/background_job_test.cpp tests/platform/file_service_test.cpp
        tests/platform/geometry_test.cpp tests/platform/image_decoder_test.cpp tests/platform/image_parts_test.cpp
        tests/platform/float_painter_test.cpp tests/platform/image_painter_test.cpp tests/platform/lines_test.cpp tests/platform/main.cpp tests/platform/page_painter_test.cpp
        tests/platform/table_painter_test.cpp
        tests/platform/shaping_hostile_test.cpp tests/platform/shaping_paths_test.cpp
        tests/platform/shaping_test.cpp tests/platform/symbol_fonts_test.cpp tests/support/golden.cpp)
    target_include_directories(de_platform_tests PRIVATE tests)
    target_link_libraries(de_platform_tests PRIVATE de_platform Qt6::Gui Catch2::Catch2)
    target_compile_definitions(de_platform_tests PRIVATE DE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures"
        DE_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden")
    de_set_warnings(de_platform_tests)
    # The debug run on Windows takes up to 110 s for 100,000 letters that change direction; quadratic time takes hours.
    catch_discover_tests(de_platform_tests TEST_PREFIX "platform: " PROPERTIES TIMEOUT 400)

    # Apart from the others, for the thread sanitizer.
    add_executable(image_store_test tests/platform/image_store_test.cpp)
    target_include_directories(image_store_test PRIVATE tests)
    target_link_libraries(image_store_test PRIVATE de_platform Qt6::Gui Catch2::Catch2)
    de_set_warnings(image_store_test)
    catch_discover_tests(image_store_test TEST_PREFIX "platform: store of " PROPERTIES TIMEOUT 300)
    if(APPLE)  # offscreen draws with CoreText there; Linux and offscreen on Windows with FreeType
        add_test(NAME platform_freetype COMMAND de_platform_tests "paint: *")
        set_tests_properties(platform_freetype PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=cocoa:fontengine=freetype)
        # as in main.cpp: large letters from images
        add_test(NAME platform_large_glyphs COMMAND de_platform_tests "paint: *")
        set_tests_properties(platform_large_glyphs PROPERTIES ENVIRONMENT QT_MAX_CACHED_GLYPH_SIZE=256)
    endif()
    if(WIN32)  # offscreen shapes with FreeType there, but the app with DirectWrite
        foreach(part RANGE 3)
            add_test(NAME platform_directwrite_${part}
                     COMMAND de_platform_tests --shard-count 4 --shard-index ${part})
            set_tests_properties(platform_directwrite_${part} PROPERTIES
                ENVIRONMENT QT_QPA_PLATFORM=windows TIMEOUT 600)
        endforeach()
    endif()

    add_executable(de_io_tests tests/support/debug_reports.cpp
        tests/fuzz/fuzz_entries.cpp
        tests/fuzz/seeds.cpp
        tests/unit/io/byte_stream_test.cpp
        tests/unit/io/docx_check_test.cpp
        tests/unit/io/docx_comments_test.cpp
        tests/unit/io/docx_damage_test.cpp
        tests/unit/io/docx_deleted_test.cpp
        tests/unit/io/docx_deleted_parts_test.cpp
        tests/unit/io/docx_fields_test.cpp
        tests/unit/io/docx_files_test.cpp
        tests/unit/io/docx_images_test.cpp
        tests/unit/io/docx_limits_test.cpp
        tests/unit/io/docx_links_test.cpp
        tests/unit/io/docx_mixed_test.cpp
        tests/unit/io/docx_notes_test.cpp
        tests/unit/io/docx_numbering_test.cpp
        tests/unit/io/docx_order_test.cpp
        tests/unit/io/docx_picture_layout_test.cpp
        tests/unit/io/docx_preserve_test.cpp
        tests/unit/io/docx_properties_test.cpp
        tests/unit/io/docx_revisions_test.cpp
        tests/unit/io/docx_sections_test.cpp
        tests/unit/io/docx_silent_test.cpp
        tests/unit/io/docx_styles_test.cpp
        tests/unit/io/docx_tables_test.cpp
        tests/unit/io/docx_text_test.cpp
        tests/unit/io/docx_unknown_test.cpp
        tests/unit/io/docx_law_test.cpp
        tests/unit/io/docx_writer_cases_test.cpp
        tests/unit/io/docx_writer_test.cpp
        tests/property/edit_commands.cpp
        tests/property/find_commands.cpp
        tests/property/generator.cpp
        tests/property/layout_commands.cpp
        tests/property/start_document.cpp
        tests/unit/io/file_format_test.cpp
        tests/unit/io/loss_report_test.cpp
        tests/unit/io/markdown_kept_test.cpp
        tests/unit/io/markdown_law_test.cpp
        tests/unit/io/markdown_reader_test.cpp
        tests/unit/io/markdown_writer_test.cpp
        tests/unit/io/mutation_test.cpp
        tests/unit/io/opc_package_test.cpp
        tests/unit/io/part_name_test.cpp
        tests/unit/io/prop_draft_test.cpp
        tests/unit/io/rtf_files_test.cpp
        tests/unit/io/rtf_hostile_test.cpp
        tests/unit/io/rtf_law_test.cpp
        tests/unit/io/rtf_reader_test.cpp
        tests/unit/io/rtf_writer_test.cpp
        tests/unit/io/text_file_test.cpp
        tests/unit/io/unicode_test.cpp
        tests/unit/io/xml_test.cpp
        tests/unit/io/xml_writer_test.cpp
        tests/unit/io/zip_test.cpp)
    target_include_directories(de_io_tests PRIVATE tests)
    target_compile_definitions(de_io_tests PRIVATE DE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures"
        DE_PROPERTY_SEQUENCES=$<IF:$<CONFIG:Debug>,200,2000>)
    target_link_libraries(de_io_tests PRIVATE de_layout de_io_docx de_io_text de_io_markdown de_io_rtf Catch2::Catch2WithMain)
    de_set_warnings(de_io_tests)
    catch_discover_tests(de_io_tests TEST_PREFIX "io: " EXTRA_ARGS --rng-seed=1 PROPERTIES TIMEOUT 300)

    # It has its own operator new.
    add_executable(rtf_memory_test tests/unit/io/rtf_memory_test.cpp)
    target_include_directories(rtf_memory_test PRIVATE tests)
    target_compile_definitions(rtf_memory_test PRIVATE DE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures")
    target_link_libraries(rtf_memory_test PRIVATE de_io_rtf de_io_markdown Catch2::Catch2WithMain)
    de_set_warnings(rtf_memory_test)
    catch_discover_tests(rtf_memory_test TEST_PREFIX "io: " PROPERTIES TIMEOUT 120)

    # With a QGuiApplication and the bundled fonts, as the tests of the painter.
    add_executable(de_io_pdf_tests tests/unit/io/pdf_exporter_test.cpp tests/platform/main.cpp tests/support/golden.cpp)
    target_include_directories(de_io_pdf_tests PRIVATE tests)
    target_link_libraries(de_io_pdf_tests PRIVATE de_io_pdf de_platform Qt6::Gui Catch2::Catch2)
    target_compile_definitions(de_io_pdf_tests PRIVATE DE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures"
        DE_GOLDEN_DIR="${PROJECT_SOURCE_DIR}/tests/golden")
    de_set_warnings(de_io_pdf_tests)
    catch_discover_tests(de_io_pdf_tests TEST_PREFIX "io: " PROPERTIES TIMEOUT 120)

    # Each target is a test of the preset "fuzz" too, which runs it for a while on the seeds from the fixtures.
    if(DE_FUZZ)
        set(DE_FUZZ_SECONDS 60 CACHE STRING "How long the preset fuzz runs each target")
        math(EXPR fuzz_timeout "${DE_FUZZ_SECONDS} + 120")
        set(fuzz_folder ${PROJECT_BINARY_DIR}/fuzz)
        file(MAKE_DIRECTORY ${fuzz_folder}/failures)
        add_executable(fuzz_seeds tests/fuzz/write_seeds.cpp tests/fuzz/seeds.cpp)
        target_include_directories(fuzz_seeds PRIVATE tests)
        target_link_libraries(fuzz_seeds PRIVATE de_io_docx)
        target_compile_definitions(fuzz_seeds PRIVATE DE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures")
        de_set_warnings(fuzz_seeds)
        add_test(NAME fuzz_seeds COMMAND fuzz_seeds ${fuzz_folder}/corpus)
        set_tests_properties(fuzz_seeds PROPERTIES FIXTURES_SETUP fuzz_seeds)
        add_custom_target(fuzz DEPENDS fuzz_seeds)
        foreach(target IN ITEMS zip description xml docx text markdown rtf)
            add_executable(fuzz_${target} tests/fuzz/fuzz_main.cpp tests/fuzz/fuzz_entries.cpp)
            target_include_directories(fuzz_${target} PRIVATE tests)
            target_compile_definitions(fuzz_${target} PRIVATE DE_FUZZ_ENTRY=${target})
            target_link_libraries(fuzz_${target} PRIVATE de_io_docx de_io_text de_io_markdown de_io_rtf)
            target_link_options(fuzz_${target} PRIVATE -fsanitize=fuzzer)
            de_set_warnings(fuzz_${target})
            add_dependencies(fuzz fuzz_${target})
            # An input that takes 25 s is a fault too: the limits of the targets are small.
            add_test(NAME fuzz_${target} COMMAND fuzz_${target} -max_total_time=${DE_FUZZ_SECONDS}
                -rss_limit_mb=1024 -timeout=25 -print_final_stats=1
                -artifact_prefix=${fuzz_folder}/failures/${target}- ${fuzz_folder}/corpus/${target})
            set_tests_properties(fuzz_${target} PROPERTIES FIXTURES_REQUIRED fuzz_seeds TIMEOUT ${fuzz_timeout})
        endforeach()
    endif()

    # Random edits. The sequences are shared out among several test cases, so that CTest runs them in parallel.
    add_executable(de_property_tests
        tests/property/edit_commands.cpp
        tests/property/find_commands.cpp
        tests/property/generator.cpp
        tests/property/layout_commands.cpp
        tests/property/generator_test.cpp
        tests/property/revision_laws_test.cpp
        tests/property/start_document.cpp
        tests/property/undo_test.cpp)
    target_include_directories(de_property_tests PRIVATE tests)
    target_link_libraries(de_property_tests PRIVATE de_core Catch2::Catch2WithMain)
    target_compile_definitions(de_property_tests PRIVATE
        DE_PROPERTY_SEQUENCES=$<IF:$<CONFIG:Debug>,200,2000>)
    de_set_warnings(de_property_tests)
    # With abort_on_error, Catch2 still prints the seed after a sanitizer report.
    catch_discover_tests(de_property_tests TEST_PREFIX "property: " EXTRA_ARGS --rng-seed=1
        PROPERTIES TIMEOUT 600 ENVIRONMENT "ASAN_OPTIONS=abort_on_error=1")

    # Reading the wrong side of a Result aborts, so each way of doing it needs its own program. Assertions
    # exist in Debug only; result_test.cpp covers the other builds.
    foreach(side IN ITEMS 1 2 3 4 5)
        add_executable(result_wrong_side_${side} tests/unit/core/result_wrong_side.cpp)
        target_link_libraries(result_wrong_side_${side} PRIVATE de_core)
        target_compile_definitions(result_wrong_side_${side} PRIVATE WRONG_SIDE=${side})
        de_set_warnings(result_wrong_side_${side})
        if(CMAKE_BUILD_TYPE STREQUAL "Debug")
            add_test(NAME core.result_wrong_side_${side}_asserts
                COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:result_wrong_side_${side}> -DEXPECT=Assertion
                    -DEXIT=nonzero -P ${PROJECT_SOURCE_DIR}/tests/expect_run.cmake)
        endif()
    endforeach()

    # An assertion, so there is something to see in Debug only.
    add_executable(editor_destroyed_in_callback tests/unit/core/editor_destroyed_in_callback.cpp)
    target_include_directories(editor_destroyed_in_callback PRIVATE tests)
    target_link_libraries(editor_destroyed_in_callback PRIVATE de_core)
    de_set_warnings(editor_destroyed_in_callback)
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_test(NAME core.editor_destroyed_in_callback_asserts
            COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:editor_destroyed_in_callback> -DEXPECT=Assertion
                -DEXIT=nonzero -P ${PROJECT_SOURCE_DIR}/tests/expect_run.cmake)
    endif()

    add_executable(layout_controller_test tests/ui/layout_controller_test.cpp)
    target_include_directories(layout_controller_test PRIVATE tests)
    target_link_libraries(layout_controller_test PRIVATE de_app de_layout Qt6::Core Catch2::Catch2)
    de_set_warnings(layout_controller_test)
    catch_discover_tests(layout_controller_test TEST_PREFIX "ui: " PROPERTIES TIMEOUT 120)

    foreach(name IN ITEMS main_window page_canvas editing input_method clipboard images toolbar
                          format_dialogs lists find_bar floats tables layout_commands headers notes moves files text_files recovery crash actions)
        add_executable(${name}_test tests/ui/${name}_test.cpp tests/ui/window_test.h tests/ui/editing.h tests/ui/controls.h)
        target_include_directories(${name}_test PRIVATE tests)
        # PrintSupport: they set a printer that writes files.
        target_link_libraries(${name}_test PRIVATE de_app de_platform Qt6::Widgets Qt6::PrintSupport Qt6::Test)
        de_set_warnings(${name}_test)
        if(NOT name STREQUAL "actions")
            add_test(NAME ui_${name} COMMAND ${name}_test)
            list(APPEND ui_tests ui_${name})
        endif()
        list(APPEND ui_autogen ${name}_test_autogen)
    endforeach()
    target_sources(actions_test PRIVATE tests/ui/action_cases.h tests/ui/saved.h)
    target_link_libraries(actions_test PRIVATE de_io_docx Catch2::Catch2)
    target_sources(moves_test PRIVATE tests/ui/saved.h)
    target_link_libraries(moves_test PRIVATE de_io_docx Catch2::Catch2)
    target_compile_definitions(files_test PRIVATE DE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures")
    # The app itself, which works in a folder of the test and is killed there.
    add_executable(crash_app tests/ui/crash_app.cpp tests/ui/window_test.h)
    target_include_directories(crash_app PRIVATE tests)
    target_link_libraries(crash_app PRIVATE de_app de_platform Qt6::Widgets Qt6::PrintSupport Qt6::Test)
    de_set_warnings(crash_app)
    list(APPEND ui_autogen crash_app_autogen)
    target_compile_definitions(crash_test PRIVATE DE_CRASH_APP="$<TARGET_FILE:crash_app>")
    add_dependencies(crash_test crash_app)
    if(TARGET Qt6::GuiPrivate)  # to stand in for an input method, and for other desktops
        foreach(name IN ITEMS input_method main_window)
            target_link_libraries(${name}_test PRIVATE Qt6::GuiPrivate)
            target_compile_definitions(${name}_test PRIVATE DE_HAS_GUI_PRIVATE)
        endforeach()
    endif()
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
        COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:editions> "-DEXPECT=locale C, images on one thread: yes, window shown: Untitled" -DEXIT=zero
            -P ${PROJECT_SOURCE_DIR}/tests/expect_run.cmake)

    add_test(NAME ui_editions_opens_a_file
        COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:editions> -DARGUMENT=${PROJECT_SOURCE_DIR}/tests/fixtures/docx/garden.docx
            "-DEXPECT=window shown: garden.docx" -DEXIT=zero -P ${PROJECT_SOURCE_DIR}/tests/expect_run.cmake)

    set_tests_properties(${ui_tests} ui_editions_starts ui_editions_opens_a_file
        PROPERTIES ENVIRONMENT "${ui_test_environment}" RUN_SERIAL ON)  # their timers dislike a loaded machine
    # About a thousand small windows, by key and by mouse, and files of what the actions made. No timer
    # matters here, so the parts run beside each other.
    foreach(part RANGE 5)
        add_test(NAME ui_actions_${part} COMMAND actions_test)
        set_tests_properties(ui_actions_${part}
            PROPERTIES ENVIRONMENT "${ui_test_environment};DE_PARTS=6;DE_PART=${part}")
    endforeach()
    # Windows often scales by 150%, and then widgets can begin between two pixels.
    foreach(name IN ITEMS page_canvas editing images floats toolbar find_bar tables headers notes moves)
        add_test(NAME ui_${name}_at_150 COMMAND ${name}_test)
        set_tests_properties(ui_${name}_at_150
            PROPERTIES ENVIRONMENT "${ui_test_environment};QT_SCALE_FACTOR=1.5" RUN_SERIAL ON)
    endforeach()
    foreach(percent IN ITEMS 125 175)  # where the edges of pictures and the corners of pages are rounded
        math(EXPR hundredths "${percent} - 100")
        foreach(name IN ITEMS page_canvas images tables headers)
            add_test(NAME ui_${name}_at_${percent} COMMAND ${name}_test)
            set_tests_properties(ui_${name}_at_${percent} PROPERTIES
                ENVIRONMENT "${ui_test_environment};QT_SCALE_FACTOR=1.${hundredths}" RUN_SERIAL ON)
        endforeach()
    endforeach()
    # In a foreign language, because the app must shape text the same in all. (macOS has its own setting.)
    set_property(TEST ui_editions_opens_a_file APPEND PROPERTY ENVIRONMENT DE_PROBE_TITLE=garden)
    set_property(TEST ui_editions_starts ui_editions_opens_a_file APPEND PROPERTY ENVIRONMENT LC_ALL=de_DE.UTF-8 LANG=de_DE.UTF-8
        QT_PLUGIN_PATH=${PROJECT_BINARY_DIR}/test_plugins QT_QPA_GENERIC_PLUGINS=startup_probe)

    # What a person waits for, in Release. No test, because the times of a debug build say nothing; CI runs it.
    add_executable(editions_bench tests/perf/editions_bench.cpp)
    target_include_directories(editions_bench PRIVATE tests)
    target_link_libraries(editions_bench PRIVATE de_app de_platform de_io_docx Qt6::Widgets)
    target_compile_definitions(editions_bench PRIVATE DE_FIXTURE_DIR="${PROJECT_SOURCE_DIR}/tests/fixtures")
    de_set_warnings(editions_bench)

    # Proof that the sanitizers are active: each tiny program must be caught.
    set(probes)
    if(DE_SANITIZE)
        set(probes "heap_overflow=heap-buffer-overflow" "signed_overflow=signed integer overflow")
    elseif(DE_SANITIZE_THREADS)
        set(probes "data_race=data race")
    endif()
    foreach(probe IN LISTS probes)
        string(REGEX MATCH "^([^=]+)=(.*)$" unused "${probe}")
        set(name ${CMAKE_MATCH_1})
        set(report "${CMAKE_MATCH_2}")
        add_executable(${name} tests/sanitizers/${name}.cpp)
        add_test(NAME sanitizer.${name}
            COMMAND ${CMAKE_COMMAND} -DPROGRAM=$<TARGET_FILE:${name}> "-DEXPECT=${report}" -DEXIT=nonzero
                -P ${PROJECT_SOURCE_DIR}/tests/expect_run.cmake)
    endforeach()

    add_subdirectory(tests/build_rules)
endif()

include(cmake/Lint.cmake)
if(BUILD_TESTING)
    add_dependencies(tidy ${ui_autogen} startup_probe_autogen)  # clang-tidy reads the .moc the test includes
endif()
