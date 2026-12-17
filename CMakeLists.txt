cmake_minimum_required(VERSION 3.20)
project(rainydash VERSION 1.3.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT: the exe has no dependency on the VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Version resource (Explorer > Properties > Details), filled in from the project version.
configure_file(src/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/version.rc @ONLY)

add_executable(rainydash WIN32
    ${CMAKE_CURRENT_BINARY_DIR}/version.rc
    src/rainydash.rc
    src/main.cpp
    src/app.cpp
    src/config.cpp
    src/datahub.cpp
    src/gfx.cpp
    src/http.cpp
    src/ical.cpp
    src/kit.cpp
    src/sysmon.cpp
    src/update.cpp
    src/util.cpp
    src/widget.cpp
    src/widgets/calendar.cpp
    src/widgets/clock.cpp
    src/widgets/events.cpp
    src/widgets/network.cpp
    src/widgets/processes.cpp
    src/widgets/system.cpp
)

target_include_directories(rainydash PRIVATE src)

target_compile_definitions(rainydash PRIVATE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS
    _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000B
    RAINYDASH_VERSION="${PROJECT_VERSION}")

target_compile_options(rainydash PRIVATE /W4 /utf-8 /permissive- /EHsc /MP)

# Everything below ships with Windows / the Windows SDK - no third-party dependencies.
target_link_libraries(rainydash PRIVATE
    d2d1 d3d11 dxgi dcomp dwrite dxguid
    pdh iphlpapi ws2_32 winhttp bcrypt icu ntdll shcore comctl32)

# Unit tests: ctest --test-dir build -C Release
enable_testing()
add_executable(rainydash_tests tests/tests.cpp src/config.cpp src/ical.cpp src/util.cpp)
target_include_directories(rainydash_tests PRIVATE src)
target_compile_definitions(rainydash_tests PRIVATE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_compile_options(rainydash_tests PRIVATE /W4 /utf-8 /permissive- /EHsc /MP)
target_link_libraries(rainydash_tests PRIVATE icu)
add_test(NAME rainydash_tests COMMAND rainydash_tests)
