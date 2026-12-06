cmake_minimum_required(VERSION 3.16)
project(neutron VERSION 0.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Network Sql)
find_package(Qt6 QUIET OPTIONAL_COMPONENTS Multimedia MultimediaWidgets)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(SDL2 IMPORTED_TARGET sdl2)
endif()

add_executable(neutron
    src/main.cpp
    src/core.cpp
    src/sources.cpp
    src/artwork.cpp
    src/carousel.cpp
    src/pages.cpp
    src/gamepad.cpp
    src/sound.cpp
    src/epic.cpp
    src/startup.cpp
    src/thumbs.cpp
    src/mainwindow.cpp)
target_link_libraries(neutron PRIVATE Qt6::Widgets Qt6::Network Qt6::Sql)
if(TARGET PkgConfig::SDL2)
    target_link_libraries(neutron PRIVATE PkgConfig::SDL2)
    target_compile_definitions(neutron PRIVATE HAVE_SDL2)
else()
    message(WARNING "SDL2 not found: building without controller support")
endif()
if(TARGET Qt6::Multimedia)
    target_link_libraries(neutron PRIVATE Qt6::Multimedia)
    target_compile_definitions(neutron PRIVATE HAVE_QTMULTIMEDIA)
else()
    message(STATUS "Qt6 Multimedia not found: sounds use pw-play, paplay or aplay")
endif()
if(TARGET Qt6::Multimedia AND TARGET Qt6::MultimediaWidgets)
    target_link_libraries(neutron PRIVATE Qt6::MultimediaWidgets)
    target_compile_definitions(neutron PRIVATE HAVE_QTVIDEO)
else()
    message(STATUS "Qt6 MultimediaWidgets not found: startup video disabled")
endif()
target_compile_options(neutron PRIVATE -Wall -Wextra)

include(GNUInstallDirs)

install(
    TARGETS neutron
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(
    FILES neutron.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
)

install(
    FILES assets/neutron.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
)
