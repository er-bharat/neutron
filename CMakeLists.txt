cmake_minimum_required(VERSION 3.16)
project(umu-bigpicture VERSION 0.3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Network)

add_executable(umu-bigpicture
    src/main.cpp
    src/core.cpp
    src/sources.cpp
    src/artwork.cpp
    src/carousel.cpp
    src/pages.cpp
    src/mainwindow.cpp)
target_link_libraries(umu-bigpicture PRIVATE Qt6::Widgets Qt6::Network)
target_compile_options(umu-bigpicture PRIVATE -Wall -Wextra)

install(TARGETS umu-bigpicture RUNTIME DESTINATION bin)
