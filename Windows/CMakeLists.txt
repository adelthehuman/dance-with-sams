cmake_minimum_required(VERSION 3.20)
project(DanceWithSams LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(dws_core STATIC
    src/core/game.cpp
)
target_include_directories(dws_core PUBLIC src)

add_executable(DanceWithSams WIN32
    src/render/renderer.cpp
    src/ui/audio.cpp
    src/ui/input.cpp
    src/ui/model.cpp
    src/ui/hud.cpp
    src/ui/main.cpp
    res/app.rc
)
target_link_libraries(DanceWithSams PRIVATE
    dws_core
    d3d11 dxgi d3dcompiler
    d2d1 dwrite windowscodecs
    winmm dwmapi ole32 shell32 uuid
)
if(MSVC)
    target_compile_definitions(DanceWithSams PRIVATE UNICODE _UNICODE)
    target_link_options(DanceWithSams PRIVATE /ENTRY:wWinMainCRTStartup)
else()
    target_link_options(DanceWithSams PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

add_executable(simtest tests/main.cpp)
target_link_libraries(simtest PRIVATE dws_core)
