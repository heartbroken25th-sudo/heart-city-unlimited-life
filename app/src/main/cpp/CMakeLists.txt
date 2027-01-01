cmake_minimum_required(VERSION 3.22.1)

project("native_renderer" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(native_renderer SHARED
    native-renderer.cpp
)

target_include_directories(native_renderer PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(native_renderer
    GLESv3
    EGL
    log
)
