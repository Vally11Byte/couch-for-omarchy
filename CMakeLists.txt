cmake_minimum_required(VERSION 3.21)
# The version of the latest release, raised with each new tag.
project(couch VERSION 0.2.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Network Svg DBus Sql Concurrent Test)
# The panel over apps is a layer-shell surface.
find_package(LayerShellQt REQUIRED)

qt_standard_project_setup(REQUIRES 6.5)

# Everything but main.cpp, shared by Couch and its tests.
file(GLOB COUCH_SOURCES CONFIGURE_DEPENDS
    src/*.cpp src/*.h src/tv/*.cpp src/tv/*.h src/watching/*.cpp src/watching/*.h)
list(REMOVE_ITEM COUCH_SOURCES ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(couchcore STATIC ${COUCH_SOURCES})
target_include_directories(couchcore PUBLIC src
    # Couch's own updates; bin/build writes couch_version.h into the build.
    ${CMAKE_BINARY_DIR})
# A build without bin/build (a package's) has no couch_version.h, and is
# this version.
target_compile_definitions(couchcore PUBLIC COUCH_PROJECT_VERSION="${PROJECT_VERSION}")
target_link_libraries(couchcore PUBLIC
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Svg
    Qt6::DBus Qt6::Sql Qt6::Concurrent LayerShellQt::Interface)

# The quick voice commands of every language, part of the library so that the
# tests have them too.
qt_add_resources(couchcore voice PREFIX / BASE src FILES src/voice-commands.txt)

qt_add_executable(couch src/main.cpp)
target_link_libraries(couch PRIVATE couchcore)

# The screens, compiled ahead of time and served from qrc:/ as before. The
# module only carries them: "import Couch" stays the types main.cpp registers.
file(GLOB COUCH_QML RELATIVE ${CMAKE_SOURCE_DIR} CONFIGURE_DEPENDS src/*.qml)
foreach(file ${COUCH_QML})
    get_filename_component(name ${file} NAME)
    set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()
qt_add_qml_module(couch
    URI CouchScreens
    VERSION 1.0
    RESOURCE_PREFIX /
    NO_RESOURCE_TARGET_PATH
    NO_LINT
    QML_FILES ${COUCH_QML})

# Icons and every language's catalog: a new file in either folder is in.
file(GLOB COUCH_ASSETS RELATIVE ${CMAKE_SOURCE_DIR}/src CONFIGURE_DEPENDS src/icons/*.svg src/i18n/*.json)
list(TRANSFORM COUCH_ASSETS PREPEND src/ OUTPUT_VARIABLE COUCH_ASSET_FILES)
qt_add_resources(couch assets PREFIX / BASE src FILES ${COUCH_ASSET_FILES})

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(couchcore PRIVATE -Wall -Wextra)
    target_compile_options(couch PRIVATE -Wall -Wextra)
endif()

# ctest runs them offscreen, from bin/test or a package's check(). A GTK
# platform theme can still try to reach the desktop there, so none.
enable_testing()
add_executable(couch_tests tests/couch_tests.cpp)
target_link_libraries(couch_tests PRIVATE couchcore Qt6::Test)
target_compile_definitions(couch_tests PRIVATE SRCDIR="${CMAKE_SOURCE_DIR}/tests"
    COUCH_BINARY="$<TARGET_FILE:couch>")
add_dependencies(couch_tests couch)
add_test(NAME couch_tests COMMAND couch_tests)
set_tests_properties(couch_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORMTHEME=")

# What a package installs under /usr: the command, its launcher and icon,
# and the udev rules for mouse mode (/dev/uinput) and an HDMI-CEC adapter.
# bin/install does the same for one user from a checkout.
include(GNUInstallDirs)
install(TARGETS couch RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/couch.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/couch.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES data/70-couch-uinput.rules data/70-couch-cec.rules
    DESTINATION lib/udev/rules.d)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/couch)
