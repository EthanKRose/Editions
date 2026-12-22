# The dependency rules of docs/SPEC.md section 9. Include Warnings.cmake first.
include_guard(GLOBAL)

# de_add_library(<name> DIR <dir> [ALLOWED <targets...>] [QT_ALLOWED])
# Creates the library for <dir>: INTERFACE while it holds only headers, STATIC once it has .cpp files.
# Configuring fails if it links anything outside ALLOWED, a Qt target without QT_ALLOWED, or third-party
# code other than PRIVATE. Building it first runs the include scan of src/.
# Not checked: LINK_OPTIONS, INTERFACE_LINK_LIBRARIES_DIRECT and targets made without de_add_library.
function(de_add_library name)
    cmake_parse_arguments(PARSE_ARGV 1 arg "QT_ALLOWED" "DIR" "ALLOWED")
    set(dir "${CMAKE_CURRENT_SOURCE_DIR}/${arg_DIR}")
    if(NOT arg_DIR OR NOT IS_DIRECTORY "${dir}" OR arg_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "de_add_library(${name}): bad DIR or unknown argument")
    endif()

    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${dir}/*.cpp")
    list(FILTER sources EXCLUDE REGEX "/main\\.cpp$")  # belongs to the executable (SPEC 9)
    if(sources)
        file(GLOB_RECURSE headers CONFIGURE_DEPENDS "${dir}/*.h")  # AUTOMOC needs Q_OBJECT headers listed
        add_library(${name} STATIC ${sources} ${headers})
        target_include_directories(${name} PUBLIC "${PROJECT_SOURCE_DIR}/src")
        de_set_warnings(${name})
    else()
        add_library(${name} INTERFACE)
        target_include_directories(${name} INTERFACE "${PROJECT_SOURCE_DIR}/src")
    endif()

    _de_add_include_scan()
    add_dependencies(${name} de_check_includes)

    set_target_properties(${name} PROPERTIES DE_ALLOWED "${arg_ALLOWED}" DE_QT_ALLOWED ${arg_QT_ALLOWED})
    # Deferred, so that links added later in any directory are seen too.
    cmake_language(EVAL CODE
        "cmake_language(DEFER DIRECTORY [[${CMAKE_SOURCE_DIR}]] CALL _de_check_links ${name})")
endfunction()

# One scan of all of src/ for the whole build, so directories without a library are covered as well.
function(_de_add_include_scan)
    if(TARGET de_check_includes)
        return()
    endif()
    set(script "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CheckIncludes.cmake")
    set(stamp "${CMAKE_BINARY_DIR}/de_check_includes.stamp")
    file(GLOB_RECURSE files CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/src/*")
    # The list is rewritten only when it changes: a file moved in with an old timestamp still rescans.
    file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/de_check_includes.files" CONTENT "${files}" @ONLY)
    add_custom_command(OUTPUT "${stamp}"
        COMMAND ${CMAKE_COMMAND} "-DROOT=${PROJECT_SOURCE_DIR}" "-DSTAMP=${stamp}" -P "${script}"
        DEPENDS ${files} "${CMAKE_BINARY_DIR}/de_check_includes.files" "${script}"
        COMMENT "Checking include rules"
        VERBATIM)
    add_custom_target(de_check_includes ALL DEPENDS "${stamp}")
endfunction()

function(_de_check_links name)
    get_target_property(type ${name} TYPE)
    get_target_property(allowed ${name} DE_ALLOWED)
    get_target_property(qtAllowed ${name} DE_QT_ALLOWED)
    foreach(property LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
        get_target_property(items ${name} ${property})
        if(NOT items)
            continue()
        endif()
        foreach(raw IN LISTS items)
            if(raw MATCHES "^::@")  # CMake's marker around links added from another directory
                continue()
            endif()
            string(REGEX REPLACE "\\$<(LINK_ONLY|BUILD_INTERFACE):" "" item "${raw}")
            string(REGEX REPLACE ">+$" "" item "${item}")
            if(item MATCHES "\\$<")  # an expression we do not unwrap: keep it whole for the message
                set(item "${raw}")
            endif()
            set(problem "")
            if(NOT item IN_LIST allowed)
                set(problem "must not link ${item}")
            elseif(item MATCHES "^Qt[0-9]*(::|[A-Z])" AND NOT qtAllowed)
                set(problem "must not link ${item} without QT_ALLOWED")
            elseif(type STREQUAL "STATIC_LIBRARY" AND property STREQUAL "INTERFACE_LINK_LIBRARIES"
                   AND NOT item MATCHES "^de_" AND NOT raw MATCHES "^\\$<LINK_ONLY:")
                set(problem "must link ${item} PRIVATE")
            endif()
            if(problem)
                message(SEND_ERROR "Dependency rule:\n  ${name} ${problem}")
            endif()
        endforeach()
    endforeach()
endfunction()
