cmake_minimum_required(VERSION 3.10)
project(video_player)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Build optimized by default (the decode and render paths are CPU-bound)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# Tune for the board that builds the binary (Cortex-A72 on RPi 4, Cortex-A76 on RPi 5).
# A hard-coded -mcpu=cortex-a76 can produce illegal instructions on a RPi 4.
# Set -DNATIVE_CPU_TUNING=OFF to build a binary that must run on another board.
option(NATIVE_CPU_TUNING "Tune the binary for the CPU of the build machine" ON)
if(NATIVE_CPU_TUNING AND NOT CMAKE_CROSSCOMPILING
   AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm|aarch64)")
    include(CheckCXXCompilerFlag)
    check_cxx_compiler_flag("-mcpu=native" HAVE_MCPU_NATIVE)
    if(HAVE_MCPU_NATIVE)
        add_compile_options(-mcpu=native)
    endif()
endif()

# Find FFmpeg packages
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavcodec
    libavformat
    libavutil
    libswscale
    libswresample
)

# Find SDL2
find_package(SDL2 REQUIRED)

# Find Boost
find_package(Boost REQUIRED COMPONENTS system)

# Find OpenSSL
find_package(OpenSSL REQUIRED)

# Find jsoncpp
pkg_check_modules(JSONCPP REQUIRED jsoncpp)

# Find websocketpp
find_path(WEBSOCKETPP_INCLUDE_DIR websocketpp/server.hpp
    PATHS /usr/local/include /usr/include)

if(NOT WEBSOCKETPP_INCLUDE_DIR)
    message(FATAL_ERROR "websocketpp not found")
endif()

# Définir les fichiers source
set(SOURCES
    src/main.cpp
    src/VideoPlayer.cpp
    src/core/AudioManager.cpp
    src/core/VideoDecoder.cpp
    src/core/Renderer.cpp
    src/core/WebSocketController.cpp
    src/utils/Logger.cpp
)

# Définir les fichiers header
set(HEADERS
    src/VideoPlayer.h
    src/core/AudioManager.h
    src/core/VideoDecoder.h
    src/core/Renderer.h
    src/core/WebSocketController.h
    src/utils/Logger.h
)

# Define executable
add_executable(video_player ${SOURCES} ${HEADERS})

# Include directories
target_include_directories(video_player PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/core
    ${CMAKE_CURRENT_SOURCE_DIR}/src/utils
    ${SDL2_INCLUDE_DIRS}
    ${FFMPEG_INCLUDE_DIRS}
    ${JSONCPP_INCLUDE_DIRS}
    ${WEBSOCKETPP_INCLUDE_DIR}
    ${Boost_INCLUDE_DIRS}
)

# Link libraries
find_package(Threads REQUIRED)
target_link_libraries(video_player PRIVATE
    ${SDL2_LIBRARIES}
    PkgConfig::FFMPEG
    OpenSSL::SSL
    OpenSSL::Crypto
    ${JSONCPP_LIBRARIES}
    Threads::Threads
    ${Boost_LIBRARIES}
)

# Set RPi specific flags (32-bit and 64-bit Raspberry Pi OS)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(arm|aarch64)")
    target_compile_definitions(video_player PRIVATE RASPBERRY_PI)
endif()