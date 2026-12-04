# Build with CMake and MSVC / MinGW-w64. See README.md for a one-line cl.exe command.
# A portable Zig toolchain can compile it too, with the same Win32 import libraries:
#   -liphlpapi -lws2_32 -ladvapi32 -lshell32 -lwinhttp
cmake_minimum_required(VERSION 3.15)
project(MyHandyKit LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra)
endif()

add_executable(MyHandyKit
    src/nicguard/main.cpp
    src/common/util.cpp
    src/nicguard/config.cpp
    src/common/logger.cpp
    src/nicguard/nic.cpp
    src/nicguard/health.cpp
    src/nicguard/controller.cpp
    src/nicguard/monitor.cpp
    src/nicguard/verify.cpp
    src/common/httpclient.cpp
    src/nicguard/ipreport.cpp
    src/nicguard/service.cpp
)

target_include_directories(MyHandyKit PRIVATE src)
target_link_libraries(MyHandyKit PRIVATE iphlpapi ws2_32 advapi32 shell32 winhttp)

# ---- Clipboard history tool: separate GUI process in the user session ----
# The NIC watchdog runs in Session 0 as a service and cannot access the
# interactive user's clipboard, so this must be its own WIN32 GUI executable.
# MinGW-w64 CRT needs -municode for a wWinMain entry point, and the
# WINDOWS subsystem to avoid a console window flashing at startup.
# MSVC: /subsystem:windows via linker default of WIN32 executable.
# zig:  -Wl,/subsystem:windows   (-mwindows is silently dropped by zig).
#       zig's driver always emits a .pdb next to the output exe (it forces
#       /DEBUG) — build into an intermediate directory and copy only the
#       exe; the pdb is debug metadata, not needed at runtime.
add_executable(MyHandyKit.Clipboard WIN32
    src/clipboard/clip_config.cpp
    src/clipboard/clip_store.cpp
    src/clipboard/clip_monitor.cpp
    src/clipboard/clip_system.cpp
    src/clipboard/clip_ui.cpp
    src/clipboard/clip_main.cpp
    src/common/util.cpp
)
target_include_directories(MyHandyKit.Clipboard PRIVATE src)
target_compile_definitions(MyHandyKit.Clipboard PRIVATE _CRT_SECURE_NO_WARNINGS)
target_link_libraries(MyHandyKit.Clipboard PRIVATE
    user32 gdi32 gdiplus shell32 comctl32 ole32 uuid advapi32
)
if(MSVC)
    target_compile_options(MyHandyKit.Clipboard PRIVATE /W4 /EHsc /utf-8)
else()
    target_compile_options(MyHandyKit.Clipboard PRIVATE -Wall -Wextra -municode)
    target_link_options(MyHandyKit.Clipboard PRIVATE -mwindows)
endif()
