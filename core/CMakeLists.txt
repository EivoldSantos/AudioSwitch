cmake_minimum_required(VERSION 3.21)
project(audioswitch_core LANGUAGES CXX)

add_library(audioswitch_core STATIC src/probe.cpp)
target_compile_features(audioswitch_core PRIVATE cxx_std_17)
target_include_directories(audioswitch_core PUBLIC include PRIVATE
    "${AUDIOSWITCH_FFMPEG_PREFIX}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../native/mkvtoolnix/lib/nlohmann-json/include")
if(MSVC)
    set_property(TARGET audioswitch_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_compile_options(audioswitch_core PRIVATE /EHsc /utf-8)
endif()
install(TARGETS audioswitch_core ARCHIVE DESTINATION lib)
