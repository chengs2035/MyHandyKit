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
    src/main.cpp
    src/util.cpp
    src/config.cpp
    src/logger.cpp
    src/nic.cpp
    src/health.cpp
    src/controller.cpp
    src/monitor.cpp
    src/verify.cpp
    src/httpclient.cpp
    src/ipreport.cpp
    src/service.cpp
)

target_include_directories(MyHandyKit PRIVATE src)
target_link_libraries(MyHandyKit PRIVATE iphlpapi ws2_32 advapi32 shell32 winhttp)
