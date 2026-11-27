cmake_minimum_required(VERSION 3.21)
project(audioswitch_core LANGUAGES C CXX)

set(NLOHMANN_JSON_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../native/mkvtoolnix/lib/nlohmann-json/include")
set(SQLITE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../native/sqlite")

if(NOT AUDIOSWITCH_OPENCV_PREFIX AND NOT AUDIOSWITCH_BUILD_TESTS)
    message(FATAL_ERROR "Set AUDIOSWITCH_OPENCV_PREFIX (build it with scripts/build-opencv.sh)")
endif()

add_library(audioswitch_sqlite OBJECT "${SQLITE_DIR}/sqlite3.c")
target_include_directories(audioswitch_sqlite PUBLIC "${SQLITE_DIR}")
target_compile_definitions(audioswitch_sqlite PRIVATE SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION SQLITE_DQS=0)
if(MSVC)
    set_property(TARGET audioswitch_sqlite PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_compile_options(audioswitch_sqlite PRIVATE /W0)
endif()

add_library(audioswitch_core STATIC src/common.cpp src/probe.cpp src/temporal.cpp src/temporal_api.cpp
    src/visual.cpp src/scene.cpp src/visual_api.cpp src/grab.cpp src/uniform.cpp
    src/subtitles.cpp src/tracks.cpp src/wav.cpp src/tracks_api.cpp src/audio.cpp src/audio_api.cpp
    src/commit.cpp src/mux.cpp src/mux_api.cpp src/preview_select.cpp
    src/config.cpp src/pairing.cpp src/cache.cpp src/store.cpp src/io_utf8.cpp src/log_json.cpp src/log_api.cpp src/job.cpp src/job_api.cpp
    src/hw/hw_convert.cpp src/hw/hw_policy.cpp src/hw/hw_globals.cpp src/hw/hw_device.cpp
    src/hw/hw_caps.cpp src/hw/hw_usage.cpp src/hw/video_decoder.cpp src/hw/hw_preview.cpp src/hw/hw_api.cpp src/hw/hw_keep.cpp
    $<TARGET_OBJECTS:audioswitch_sqlite>)
add_dependencies(audioswitch_core audioswitch_sqlite)
target_compile_features(audioswitch_core PRIVATE cxx_std_17)
target_include_directories(audioswitch_core PUBLIC include PRIVATE
    "${AUDIOSWITCH_FFMPEG_PREFIX}/include"
    "${AUDIOSWITCH_OPENCV_PREFIX}/include"
    "${NLOHMANN_JSON_INCLUDE}"
    src
    "${SQLITE_DIR}")
if(MSVC)
    set_property(TARGET audioswitch_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_compile_options(audioswitch_core PRIVATE /EHsc /utf-8)
endif()
install(TARGETS audioswitch_core ARCHIVE DESTINATION lib)

# Testes da logica pura: nao exigem FFmpeg nem OpenCV.
option(AUDIOSWITCH_BUILD_TESTS "Build native unit tests" OFF)
if(AUDIOSWITCH_BUILD_TESTS)
    enable_testing()
    add_executable(audioswitch_temporal_tests
        tests/temporal_tests.cpp src/common.cpp src/temporal.cpp src/temporal_api.cpp)
    target_compile_features(audioswitch_temporal_tests PRIVATE cxx_std_17)
    target_include_directories(audioswitch_temporal_tests PRIVATE include src "${NLOHMANN_JSON_INCLUDE}")
    if(MSVC)
        set_property(TARGET audioswitch_temporal_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        target_compile_options(audioswitch_temporal_tests PRIVATE /EHsc /utf-8)
    endif()
    add_test(NAME temporal COMMAND audioswitch_temporal_tests)

    add_executable(audioswitch_tracks_tests
        tests/tracks_tests.cpp src/common.cpp src/subtitles.cpp src/tracks.cpp src/wav.cpp
        src/tracks_api.cpp src/io_utf8.cpp)
    target_compile_features(audioswitch_tracks_tests PRIVATE cxx_std_17)
    target_include_directories(audioswitch_tracks_tests PRIVATE include src "${NLOHMANN_JSON_INCLUDE}")
    if(MSVC)
        set_property(TARGET audioswitch_tracks_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        target_compile_options(audioswitch_tracks_tests PRIVATE /EHsc /utf-8)
    endif()
    add_test(NAME tracks COMMAND audioswitch_tracks_tests)

    add_executable(audioswitch_mux_tests tests/mux_tests.cpp src/commit.cpp)
    target_compile_features(audioswitch_mux_tests PRIVATE cxx_std_17)
    target_include_directories(audioswitch_mux_tests PRIVATE include src "${NLOHMANN_JSON_INCLUDE}")
    if(MSVC)
        set_property(TARGET audioswitch_mux_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        target_compile_options(audioswitch_mux_tests PRIVATE /EHsc /utf-8)
    endif()
    add_test(NAME mux COMMAND audioswitch_mux_tests)

    add_executable(audioswitch_jobs_tests
        tests/jobs_tests.cpp src/common.cpp src/config.cpp src/pairing.cpp src/cache.cpp src/store.cpp
        src/io_utf8.cpp src/log_json.cpp src/preview_select.cpp
        $<TARGET_OBJECTS:audioswitch_sqlite>)
    add_dependencies(audioswitch_jobs_tests audioswitch_sqlite)
    target_compile_features(audioswitch_jobs_tests PRIVATE cxx_std_17)
    target_include_directories(audioswitch_jobs_tests PRIVATE include src "${NLOHMANN_JSON_INCLUDE}" "${SQLITE_DIR}")
    if(MSVC)
        set_property(TARGET audioswitch_jobs_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        target_compile_options(audioswitch_jobs_tests PRIVATE /EHsc /utf-8)
    endif()
    add_test(NAME jobs COMMAND audioswitch_jobs_tests)

    add_executable(audioswitch_hw_tests tests/hw_tests.cpp src/hw/hw_convert.cpp src/hw/hw_policy.cpp)
    target_compile_features(audioswitch_hw_tests PRIVATE cxx_std_17)
    target_include_directories(audioswitch_hw_tests PRIVATE include src "${NLOHMANN_JSON_INCLUDE}")
    if(MSVC)
        set_property(TARGET audioswitch_hw_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        target_compile_options(audioswitch_hw_tests PRIVATE /EHsc /utf-8)
    endif()
    add_test(NAME hw COMMAND audioswitch_hw_tests)
endif()
