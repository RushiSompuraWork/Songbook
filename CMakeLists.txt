cmake_minimum_required(VERSION 3.21)
project(songbook LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Multimedia Concurrent Sql Xml TextToSpeech Pdf Test)

# EPUB books are zip files; Qt has no public zip reader.
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB songbook_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM songbook_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(songbook_core STATIC ${songbook_sources})
target_include_directories(songbook_core PUBLIC src)
# Kokoro's interface, for the types only: the library comes with the voice.
target_include_directories(songbook_core PRIVATE third_party)
target_link_libraries(songbook_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  Qt6::Multimedia Qt6::Concurrent Qt6::Sql Qt6::Xml Qt6::TextToSpeech Qt6::Pdf PkgConfig::LIBZIP ${CMAKE_DL_LIBS})
target_compile_options(songbook_core PUBLIC -Wall -Wextra)

add_executable(songbook src/main.cpp src/resources.qrc)
target_link_libraries(songbook PRIVATE songbook_core)
# A side panel needs the Wayland layer shell; without it the card is all there is.
find_package(LayerShellQt CONFIG QUIET)
if(LayerShellQt_FOUND)
  target_link_libraries(songbook PRIVATE LayerShellQt::Interface)
  target_compile_definitions(songbook PRIVATE SONGBOOK_LAYER_SHELL)
endif()

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(songbook_tests tests/songbook_tests.cpp src/resources.qrc)
target_link_libraries(songbook_tests PRIVATE songbook_core Qt6::Network Qt6::Test)
add_test(NAME songbook_tests COMMAND songbook_tests)
set_tests_properties(songbook_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS songbook RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/songbook.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/songbook.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE CREDITS.md src/fonts/songbook-icons-LICENSE.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/songbook)
