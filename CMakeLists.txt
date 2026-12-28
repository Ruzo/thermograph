cmake_minimum_required(VERSION 3.21)
project(thermograph VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test Concurrent)
find_package(SQLite3 REQUIRED)
if(NOT TARGET SQLite3::SQLite3)
  add_library(SQLite3::SQLite3 ALIAS SQLite::SQLite3)
endif()

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB thermograph_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM thermograph_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(thermograph_core STATIC ${thermograph_sources})
target_include_directories(thermograph_core PUBLIC src)
target_link_libraries(thermograph_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::Concurrent SQLite3::SQLite3)
target_compile_options(thermograph_core PUBLIC -Wall -Wextra)
target_compile_definitions(thermograph_core PUBLIC THERMOGRAPH_VERSION="${PROJECT_VERSION}")

add_executable(thermograph src/main.cpp src/resources.qrc)
target_link_libraries(thermograph PRIVATE thermograph_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(thermograph_tests tests/thermograph_tests.cpp src/resources.qrc)
target_link_libraries(thermograph_tests PRIVATE thermograph_core Qt6::Test)
add_test(NAME thermograph_tests COMMAND thermograph_tests)
set_tests_properties(thermograph_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS thermograph RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/thermograph.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/thermograph.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/thermograph)

install(FILES share/thermograph.service DESTINATION ${CMAKE_INSTALL_DATADIR}/systemd/user)
