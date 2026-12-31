cmake_minimum_required(VERSION 3.16)
project(WUMUltimatePatch LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "WUMUltimatePatch must be compiled as 32-bit x86 (Win32) to match Launcher.exe and WormsMayhem.exe.")
endif()

# Standalone themed native Win32 Launcher.exe -> replaces original Launcher.exe
add_executable(Launcher WIN32
    src/common/config.cpp
    src/launcher/main.cpp
    src/launcher/plugin_config_dlg.cpp
    src/launcher/launcher.rc
    src/launcher/launcher.manifest
)
target_include_directories(Launcher PRIVATE src)
target_link_libraries(Launcher PRIVATE user32 gdi32 comctl32 shell32 dwmapi uxtheme msimg32)
target_compile_definitions(Launcher PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
target_compile_options(Launcher PRIVATE /W3 /EHsc /utf-8)
set_target_properties(Launcher PROPERTIES
    OUTPUT_NAME "Launcher"
)

# dinput8.dll proxy -> unified WUM.Patch + WUM.Loader + WUMMouseFix v1.12 for WormsMayhem.exe
add_library(dinput8 SHARED
    src/common/config.cpp
    src/game_patch/dinput8_proxy.cpp
    src/game_patch/crash_handler.cpp
    src/game_patch/wum_patch.cpp
    src/game_patch/dxgi_present.cpp
    src/game_patch/smooth_camera.cpp
    src/game_patch/wum_mousefix.cpp
    src/game_patch/dinput8.def
)
target_include_directories(dinput8 PRIVATE src)
target_link_libraries(dinput8 PRIVATE user32 gdi32 winmm)
target_compile_definitions(dinput8 PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS UNICODE _UNICODE)
target_compile_options(dinput8 PRIVATE /W3 /EHsc /utf-8)
set_target_properties(dinput8 PROPERTIES
    OUTPUT_NAME "dinput8"
    PREFIX ""
    SUFFIX ".dll"
)
