cmake_minimum_required(VERSION 3.16)
project(umu-bigpicture VERSION 0.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Network)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(SDL2 IMPORTED_TARGET sdl2)
endif()

add_executable(umu-bigpicture
    src/main.cpp
    src/core.cpp
    src/sources.cpp
    src/artwork.cpp
    src/carousel.cpp
    src/pages.cpp
    src/gamepad.cpp
    src/mainwindow.cpp)
target_link_libraries(umu-bigpicture PRIVATE Qt6::Widgets Qt6::Network)
if(TARGET PkgConfig::SDL2)
    target_link_libraries(umu-bigpicture PRIVATE PkgConfig::SDL2)
    target_compile_definitions(umu-bigpicture PRIVATE HAVE_SDL2)
else()
    message(WARNING "SDL2 not found: building without controller support")
endif()
target_compile_options(umu-bigpicture PRIVATE -Wall -Wextra)

install(TARGETS umu-bigpicture RUNTIME DESTINATION bin)
