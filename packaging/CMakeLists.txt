# What a user installs: a disk image, a Windows installer and a Debian package.
# `cmake --workflow --preset package` makes the one of this system in build/package. Qt goes in as libraries of its
# own, never linked statically, so that a user can replace it. Only what CI builds is for others: with a Qt that is not from the Qt
# installer, libraries go in that packaging/licenses does not know.

set(CPACK_PACKAGE_NAME Editions)
set(CPACK_PACKAGE_VENDOR "Ethan Rose")
set(CPACK_PACKAGE_CONTACT "Ethan Rose (https://github.com/EthanKRose/Editions)")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Word processor for .docx documents")
set(CPACK_PACKAGE_HOMEPAGE_URL https://github.com/EthanKRose/Editions)
set(CPACK_VERBATIM_VARIABLES ON)

# ---- The app, with Qt ----

if(APPLE)
    set(licenses Editions.app/Contents/Resources/licenses)
    install(TARGETS editions BUNDLE DESTINATION .)
elseif(WIN32)
    set(licenses licenses)
    install(TARGETS editions RUNTIME DESTINATION bin)
else()
    # A folder of its own, as other programs have another Qt.
    set(folder lib/editions)
    set(licenses ${folder}/licenses)
    set_target_properties(editions PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    install(TARGETS editions RUNTIME DESTINATION ${folder}/bin)
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/qt.conf "[Paths]\nPrefix = ..\n")
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/qt.conf DESTINATION ${folder}/bin)
    install(FILES editions.desktop DESTINATION share/applications)
    install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION share/doc/editions RENAME copyright)
    install(CODE [[
        file(MAKE_DIRECTORY "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin")
        file(CREATE_LINK ../lib/editions/bin/editions "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin/editions" SYMBOLIC)
    ]])
endif()

# Before Qt, because on macOS the signature that comes with it covers them.
install(FILES licenses/Qt.txt licenses/LGPL-3.0.txt licenses/GPL-3.0.txt DESTINATION ${licenses})
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION ${licenses} RENAME Editions.txt)
file(GLOB fetched LIST_DIRECTORIES true ${FETCHCONTENT_BASE_DIR}/*-src)
list(FILTER fetched EXCLUDE REGEX "/catch2-src$") # tests only
foreach(source IN LISTS fetched)
    file(GLOB text ${source}/LICENSE*)
    list(LENGTH text count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "One license file expected in ${source}: ${text}")
    endif()
    cmake_path(GET source FILENAME name)
    string(REPLACE "-src" ".txt" name ${name})
    install(FILES ${text} DESTINATION ${licenses} RENAME ${name})
endforeach()

if(APPLE OR WIN32)
    # The tools of Qt copy the libraries and plugins, and on macOS sign the app ad hoc: without a name, but Apple
    # silicon starts nothing that has no signature. We ship no translations yet, and nothing that draws with
    # Direct3D or OpenGL.
    set(tool_options)
    if(WIN32)
        set(tool_options DEPLOY_TOOL_OPTIONS --no-opengl-sw --no-system-d3d-compiler --no-system-dxc-compiler)
    endif()
    qt_generate_deploy_app_script(TARGET editions OUTPUT_SCRIPT deploy_script
        NO_TRANSLATIONS NO_COMPILER_RUNTIME ${tool_options})
    install(SCRIPT ${deploy_script})
else()
    # Qt's tool would take every plugin there is, also those for devices without a desktop. A missing library shows
    # in CI, where the package is installed on a system without Qt.
    set(qt ${QT6_INSTALL_PREFIX})
    foreach(library IN ITEMS Qt6Core Qt6DBus Qt6Gui Qt6PrintSupport Qt6WaylandClient Qt6Widgets Qt6XcbQpa
                             icudata icui18n icuuc)
        set(version 6)
        if(library MATCHES "^icu")
            set(version 73)
        endif()
        file(REAL_PATH ${qt}/${QT6_INSTALL_LIBS}/lib${library}.so.${version} file)
        install(FILES ${file} DESTINATION ${folder}/lib RENAME lib${library}.so.${version} OPTIONAL)
    endforeach()
    foreach(plugin IN ITEMS imageformats/libqgif imageformats/libqico imageformats/libqjpeg
                            platforminputcontexts/libcomposeplatforminputcontextplugin
                            platforminputcontexts/libibusplatforminputcontextplugin
                            platforms/libqwayland platforms/libqxcb platformthemes/libqxdgdesktopportal
                            printsupport/libcupsprintersupport wayland-decoration-client/libbradient
                            wayland-shell-integration/libxdg-shell)
        cmake_path(GET plugin PARENT_PATH kind)
        install(FILES ${qt}/${QT6_INSTALL_PLUGINS}/${plugin}.so DESTINATION ${folder}/plugins/${kind} OPTIONAL)
    endforeach()
    install(FILES licenses/ICU.txt DESTINATION ${licenses})
endif()

# ---- The package ----

string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" processor)
if(APPLE)
    set(CPACK_GENERATOR DragNDrop)
    set(CPACK_PACKAGE_FILE_NAME Editions-${PROJECT_VERSION}-macos-${processor})
elseif(WIN32)
    # What the compiler of Microsoft needs, from its folder of files that may be passed on.
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION bin)
    include(InstallRequiredSystemLibraries)

    set(CPACK_GENERATOR INNOSETUP) # Inno Setup 6, which the runners of GitHub have
    set(CPACK_PACKAGE_FILE_NAME Editions-${PROJECT_VERSION}-windows-x64)
    set(CPACK_PACKAGE_INSTALL_DIRECTORY Editions)
    set(CPACK_PACKAGE_EXECUTABLES editions Editions)
    set(CPACK_INNOSETUP_PROGRAM_MENU_FOLDER .)
    set(CPACK_INNOSETUP_IGNORE_LICENSE_PAGE ON) # there is nothing to agree to
    set(CPACK_INNOSETUP_USE_MODERN_WIZARD ON)
    set(CPACK_INNOSETUP_SETUP_AppId io.github.ethankrose.editions) # never change: updates find the old one by it
    set(CPACK_INNOSETUP_SETUP_PrivilegesRequired lowest) # for this user only, so no password is needed
    set(CPACK_INNOSETUP_SETUP_ChangesAssociations ON)
    set(CPACK_INNOSETUP_EXTRA_SCRIPTS ${CMAKE_CURRENT_SOURCE_DIR}/open_with.iss)
else()
    set(CPACK_GENERATOR DEB)
    set(CPACK_PACKAGE_FILE_NAME Editions-${PROJECT_VERSION}-linux-${processor})
    set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
    set(CPACK_DEBIAN_PACKAGE_NAME editions)
    set(CPACK_DEBIAN_PACKAGE_SECTION editors)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON) # finds the packages with the libraries that are not in this one
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS ${qt}/${QT6_INSTALL_LIBS})
endif()
include(CPack)
