cmake_minimum_required(VERSION 3.22.1)
project(dancewithsams LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SHARED_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../Windows/src")

add_library(dancewithsams SHARED
    "${SHARED_SRC_DIR}/core/game.cpp"
    gles_renderer.cpp
    aaudio_synth.cpp
    native_bridge.cpp
)

target_include_directories(dancewithsams PRIVATE
    "${SHARED_SRC_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(dancewithsams
    GLESv3
    EGL
    aaudio
    log
    android
)
