# Integration tests (loaded from the top-level CMakeLists.txt when BUILD_TESTING is on).
#
# The sv_core end-to-end suite always builds, including SV_CORE_ONLY=ON and the
# tsan preset. Media, bench and network suites are added only when their
# targets exist. Run a subset with `ctest -L smoke` or `ctest -L integration`.

find_package(GTest REQUIRED)
find_package(Threads REQUIRED)

if(TARGET GTest::gtest_main)
    set(SV_INTEGRATION_GTEST_LIBS GTest::gtest GTest::gtest_main)
elseif(TARGET GTest::Main)
    set(SV_INTEGRATION_GTEST_LIBS GTest::GTest GTest::Main)
else()
    message(FATAL_ERROR "GoogleTest was found without a gtest_main target")
endif()

function(sv_integration_executable name)
    add_executable(${name} ${ARGN})
    target_compile_features(${name} PRIVATE cxx_std_17)
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(${name} PRIVATE sv_core ${SV_INTEGRATION_GTEST_LIBS} Threads::Threads)
    if(TARGET sv_warnings)
        target_link_libraries(${name} PRIVATE sv_warnings)
    endif()
endfunction()

# sv_integration_test(<name> TARGET <exe> [FILTER <gtest filter>] [TIMEOUT <s>]
#                     [SERIAL] LABELS <label>...)
# SERIAL keeps wall-clock sensitive sessions from sharing the CPU with other tests.
function(sv_integration_test name)
    cmake_parse_arguments(ARG "SERIAL" "TARGET;FILTER;TIMEOUT" "LABELS" ${ARGN})
    if(NOT ARG_TIMEOUT)
        set(ARG_TIMEOUT 300)
    endif()
    if(ARG_FILTER)
        add_test(NAME ${name} COMMAND ${ARG_TARGET} "--gtest_filter=${ARG_FILTER}")
    else()
        add_test(NAME ${name} COMMAND ${ARG_TARGET})
    endif()
    set_tests_properties(${name} PROPERTIES LABELS "${ARG_LABELS}" TIMEOUT ${ARG_TIMEOUT})
    if(ARG_SERIAL)
        set_tests_properties(${name} PROPERTIES RUN_SERIAL TRUE)
    endif()
endfunction()

# ---------------------------------------------------------------- sv_core
sv_integration_executable(sv_integration_core test_core_pipeline_e2e.cpp)
set(SV_INTEGRATION_CORE_SMOKE
    "BarcodeContract.*:SensorSourcesIntegration.*:CorePipelineE2E.ThreeChannelsThreeSegmentsBoundaryDropForcesIdr")
sv_integration_test(sv_integration_core_smoke TARGET sv_integration_core
    FILTER "${SV_INTEGRATION_CORE_SMOKE}" TIMEOUT 180 SERIAL LABELS integration smoke)
sv_integration_test(sv_integration_core_e2e TARGET sv_integration_core
    FILTER "-${SV_INTEGRATION_CORE_SMOKE}" TIMEOUT 420 SERIAL LABELS integration)

# ---------------------------------------------------------------- media / bench helpers
if(TARGET sv_media OR TARGET sv_bench)
    if(NOT OpenCV_FOUND)
        find_package(OpenCV REQUIRED COMPONENTS core imgproc videoio)
    endif()
endif()

function(sv_integration_use_opencv name)
    target_include_directories(${name} SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(${name} PRIVATE ${OpenCV_LIBS})
endfunction()

# ---------------------------------------------------------------- sv_media
if(TARGET sv_media)
    sv_integration_executable(sv_integration_media test_x264_and_media.cpp)
    target_link_libraries(sv_integration_media PRIVATE sv_media)
    sv_integration_use_opencv(sv_integration_media)
    set(SV_INTEGRATION_MEDIA_SMOKE "X264Encoder.*:MediaSessionE2E.*")
    sv_integration_test(sv_integration_media_smoke TARGET sv_integration_media
        FILTER "${SV_INTEGRATION_MEDIA_SMOKE}" TIMEOUT 240 SERIAL LABELS integration smoke)
    sv_integration_test(sv_integration_media TARGET sv_integration_media
        FILTER "-${SV_INTEGRATION_MEDIA_SMOKE}" TIMEOUT 240 LABELS integration)

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_ffmpeg_backend.cpp")
        sv_integration_executable(sv_integration_ffmpeg test_ffmpeg_backend.cpp)
        target_link_libraries(sv_integration_ffmpeg PRIVATE sv_media)
        sv_integration_use_opencv(sv_integration_ffmpeg)
        sv_integration_test(sv_integration_ffmpeg TARGET sv_integration_ffmpeg TIMEOUT 240 SERIAL LABELS integration)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_gstreamer_backend.cpp")
        sv_integration_executable(sv_integration_gstreamer test_gstreamer_backend.cpp)
        target_link_libraries(sv_integration_gstreamer PRIVATE sv_media)
        sv_integration_use_opencv(sv_integration_gstreamer)
        sv_integration_test(sv_integration_gstreamer TARGET sv_integration_gstreamer TIMEOUT 240 SERIAL LABELS integration)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test_cuda_nvenc_backend.cpp")
        sv_integration_executable(sv_integration_cuda_nvenc test_cuda_nvenc_backend.cpp)
        target_link_libraries(sv_integration_cuda_nvenc PRIVATE sv_media)
        sv_integration_use_opencv(sv_integration_cuda_nvenc)
        sv_integration_test(sv_integration_cuda_nvenc TARGET sv_integration_cuda_nvenc TIMEOUT 240 SERIAL LABELS integration)
    endif()
endif()

# ---------------------------------------------------------------- sv_bench
if(TARGET sv_bench)
    sv_integration_executable(sv_integration_bench test_bench_adapters.cpp)
    target_link_libraries(sv_integration_bench PRIVATE sv_bench)
    sv_integration_use_opencv(sv_integration_bench)
    sv_integration_test(sv_integration_bench TARGET sv_integration_bench TIMEOUT 240 SERIAL LABELS integration)
endif()

# ---------------------------------------------------------------- sv_net
if(TARGET sv_net)
    if(NOT TARGET nlohmann_json::nlohmann_json)
        find_package(nlohmann_json REQUIRED)
    endif()
    sv_integration_executable(sv_integration_net test_net_and_json.cpp)
    target_link_libraries(sv_integration_net PRIVATE sv_net nlohmann_json::nlohmann_json)
    sv_integration_test(sv_integration_net TARGET sv_integration_net TIMEOUT 240 SERIAL LABELS integration)
endif()
