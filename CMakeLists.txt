cmake_minimum_required(VERSION 3.22.1)

project(campello_audio VERSION 0.3.0)

set(CMAKE_CXX_STANDARD 20)

message(STATUS "CMAKE_SYSTEM_NAME: ${CMAKE_SYSTEM_NAME}")

include_directories(inc)

configure_file(src/campello_audio_config.h.in campello_audio_config.h)

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
include(FetchContent)

FetchContent_Declare(
    vector_math
    GIT_REPOSITORY https://github.com/rusoleal/vector_math.git
    GIT_TAG        v0.3.5
)

# Prevent vector_math from adding x86 AVX flags when building for Emscripten.
if(${CMAKE_SYSTEM_NAME} STREQUAL "Emscripten")
    set(CMAKE_SYSTEM_PROCESSOR "wasm32")
endif()

FetchContent_MakeAvailable(vector_math)

# dr_libs (dr_wav + dr_mp3) — header-only, no CMakeLists.txt
FetchContent_Declare(
    dr_libs
    GIT_REPOSITORY https://github.com/mackron/dr_libs.git
    GIT_TAG        wav-0.14.5  # latest release tag
)
FetchContent_GetProperties(dr_libs)
if(NOT dr_libs_POPULATED)
    FetchContent_Populate(dr_libs)
endif()

# stb (stb_vorbis) — header-only, no CMakeLists.txt
# stb has no release tags; master is the conventional way to consume it.
FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG        master
)
FetchContent_GetProperties(stb)
if(NOT stb_POPULATED)
    FetchContent_Populate(stb)
endif()

# Shared on desktop and Android by default; static for apps that link it
# into their own binary (campello_fui). iOS and the web are always static.
option(CAMPELLO_AUDIO_STATIC "Build campello_audio as a static library" OFF)
if(CAMPELLO_AUDIO_STATIC)
    set(CAMPELLO_AUDIO_LIBRARY_TYPE STATIC)
else()
    set(CAMPELLO_AUDIO_LIBRARY_TYPE SHARED)
endif()

if(${CMAKE_SYSTEM_NAME} STREQUAL "Android")
    include(android.cmake)
elseif(${CMAKE_SYSTEM_NAME} STREQUAL "Darwin")
    include(macos.cmake)
elseif(${CMAKE_SYSTEM_NAME} STREQUAL "iOS")
    include(ios.cmake)
elseif(${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
    include(windows.cmake)
elseif(${CMAKE_SYSTEM_NAME} STREQUAL "Linux")
    include(linux.cmake)
elseif(${CMAKE_SYSTEM_NAME} STREQUAL "Emscripten")
    include(wasm.cmake)
endif()

# BUILD_TESTS=ON: Universal tests (constants, descriptors, math), no audio device required
# BUILD_INTEGRATION_TESTS=ON: Platform audio tests, requires device, implies BUILD_TESTS=ON
# Consumers get the public headers from the target.
target_include_directories(${PROJECT_NAME} PUBLIC $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/inc>)

option(BUILD_TESTS             "Build unit tests (universal, no audio device)"    OFF)
option(BUILD_INTEGRATION_TESTS "Build audio integration tests (per-platform)"    OFF)

if(BUILD_INTEGRATION_TESTS)
    set(BUILD_TESTS ON)
endif()

# Only on its own: a consuming project's BUILD_TESTS isn't for these.
if(BUILD_TESTS AND PROJECT_IS_TOP_LEVEL)
    enable_testing()
    add_subdirectory(tests)
endif()

# BUILD_EXAMPLES=ON: Platform-specific example applications
option(BUILD_EXAMPLES "Build example applications" OFF)

if(BUILD_EXAMPLES AND ${CMAKE_SYSTEM_NAME} STREQUAL "Windows")
    add_subdirectory(examples/windows)
endif()

if(BUILD_EXAMPLES AND ${CMAKE_SYSTEM_NAME} STREQUAL "Darwin")
    add_subdirectory(examples/apple)
endif()

if(BUILD_EXAMPLES AND ${CMAKE_SYSTEM_NAME} STREQUAL "Android")
    add_subdirectory(examples/android)
endif()

if(BUILD_EXAMPLES AND ${CMAKE_SYSTEM_NAME} STREQUAL "Emscripten")
    add_subdirectory(examples/wasm)
endif()

# BUILD_DOCS=ON: Generate HTML API reference with Doxygen
option(BUILD_DOCS "Build HTML documentation (requires Doxygen)" OFF)

if(BUILD_DOCS)
    add_subdirectory(docs)
endif()
