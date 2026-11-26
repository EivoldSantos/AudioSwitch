cmake_minimum_required(VERSION 3.21)
project(audioswitch_core LANGUAGES CXX)

set(NLOHMANN_JSON_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../native/mkvtoolnix/lib/nlohmann-json/include")

if(NOT AUDIOSWITCH_OPENCV_PREFIX AND NOT AUDIOSWITCH_BUILD_TESTS)
    message(FATAL_ERROR "Set AUDIOSWITCH_OPENCV_PREFIX (build it with scripts/build-opencv.sh)")
endif()

add_library(audioswitch_core STATIC src/common.cpp src/probe.cpp src/temporal.cpp src/temporal_api.cpp
    src/visual.cpp src/scene.cpp src/visual_api.cpp src/grab.cpp src/uniform.cpp
    src/subtitles.cpp src/tracks.cpp src/wav.cpp src/tracks_api.cpp src/audio.cpp src/audio_api.cpp
    src/commit.cpp src/mux.cpp src/mux_api.cpp)
target_compile_features(audioswitch_core PRIVATE cxx_std_17)
target_include_directories(audioswitch_core PUBLIC include PRIVATE
    "${AUDIOSWITCH_FFMPEG_PREFIX}/include"
    "${AUDIOSWITCH_OPENCV_PREFIX}/include"
    "${NLOHMANN_JSON_INCLUDE}")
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
        src/tracks_api.cpp)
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
endif()
