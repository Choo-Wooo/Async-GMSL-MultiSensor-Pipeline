cmake_minimum_required(VERSION 3.21)
project(sv_recorder VERSION 1.0.0 LANGUAGES CXX)

option(SV_CORE_ONLY "Build without media and network dependencies" OFF)
option(SV_ASAN_UBSAN "Address and undefined behavior sanitizers" OFF)
option(SV_TSAN "Thread sanitizer" OFF)
option(SV_COVERAGE "Instrument code for gcov" OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
find_package(Threads REQUIRED)
include(CTest)

add_library(sv_warnings INTERFACE)
target_compile_options(sv_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wnon-virtual-dtor
    -Wold-style-cast -Werror)
if(SV_ASAN_UBSAN AND SV_TSAN)
    message(FATAL_ERROR "Build the sanitizer configurations in separate directories")
endif()
if(SV_ASAN_UBSAN)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
elseif(SV_TSAN)
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
endif()
if(SV_COVERAGE)
    add_compile_options(--coverage -O0)
    add_link_options(--coverage)
endif()

add_library(sv_core
    src/core/time.cpp
    src/core/buffer_pool.cpp
    src/core/tick_schedule.cpp
    src/core/segment_clock.cpp
    src/core/status.cpp
    src/core/config.cpp
    src/core/frame_set_assembler.cpp
    src/core/sync_monitor.cpp
    src/core/encode_fanout.cpp
    src/core/session.cpp
    src/core/controller.cpp
    src/core/status_reporter.cpp
    src/core/segment_writer.cpp
    src/core/sensor_csv.cpp
    src/core/sensor_simulated.cpp
    src/core/synthetic_source.cpp)
target_compile_features(sv_core PUBLIC cxx_std_17)
target_include_directories(sv_core PUBLIC include)
target_link_libraries(sv_core PUBLIC Threads::Threads PRIVATE sv_warnings)

if(NOT SV_CORE_ONLY)
    find_package(OpenCV REQUIRED COMPONENTS core imgproc videoio)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(X264 REQUIRED IMPORTED_TARGET x264)
    pkg_check_modules(MOSQUITTO REQUIRED IMPORTED_TARGET libmosquitto)
    pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
    pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET libavformat libavcodec libavutil)
    pkg_check_modules(GSTREAMER QUIET IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0 gstreamer-video-1.0)
    find_package(nlohmann_json REQUIRED)
    add_library(sv_media
        src/media/file_video_source.cpp
        src/media/ffmpeg_video_source.cpp
        src/media/gstreamer_video_source.cpp
        src/media/cuda_video_source.cpp
        src/media/nvenc_encoder.cpp
        src/media/webcam_video_source.cpp
        src/media/network_stream_video_source.cpp
        src/media/latest_frame_grabber.cpp
        src/media/x264_encoder.cpp)
    target_include_directories(sv_media SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(sv_media PUBLIC sv_core PRIVATE sv_warnings ${OpenCV_LIBS} PkgConfig::X264)
    if(FFMPEG_FOUND)
        target_compile_definitions(sv_media PUBLIC SV_HAS_FFMPEG=1)
        target_link_libraries(sv_media PRIVATE PkgConfig::FFMPEG)
    endif()
    if(GSTREAMER_FOUND)
        target_compile_definitions(sv_media PUBLIC SV_HAS_GSTREAMER=1)
        target_link_libraries(sv_media PRIVATE PkgConfig::GSTREAMER)
    endif()

    add_library(sv_bench
        src/media/raw_file_encoder.cpp
        src/media/preloaded_video_source.cpp
        src/media/null_sink.cpp)
    target_include_directories(sv_bench SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(sv_bench PUBLIC sv_media PRIVATE sv_warnings ${OpenCV_LIBS})

    add_library(sv_net
        src/net/http_curl_client.cpp
        src/net/mqtt_mosquitto_client.cpp
        src/net/status_json.cpp)
    target_link_libraries(sv_net PUBLIC sv_core PRIVATE sv_warnings
        PkgConfig::CURL PkgConfig::MOSQUITTO nlohmann_json::nlohmann_json)
    add_executable(sv_recorder src/app/main.cpp src/app/factory.cpp)
    target_link_libraries(sv_recorder PRIVATE sv_warnings sv_core sv_media sv_bench sv_net
        nlohmann_json::nlohmann_json)
endif()

if(BUILD_TESTING)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/CMakeLists.txt")
        add_subdirectory(tests/unit)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/CMakeLists.txt")
        add_subdirectory(tests/integration)
    endif()
endif()
