cmake_minimum_required(VERSION 3.24)
project(SampleFreeInstrument VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(SFIM_BUILD_APP "Build the JUCE Standalone application and VST3 plugin" ON)
option(SFIM_BUILD_TESTS "Build tests and benchmark" ON)
option(SFIM_ENABLE_AVX2 "Build the AVX2 kernel (selected at runtime)" ON)
option(SFIM_ASAN "Enable AddressSanitizer" OFF)

if(SFIM_ASAN)
    if(MSVC)
        add_compile_options(/fsanitize=address /Zi)
        add_link_options(/INCREMENTAL:NO)
    else()
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

# ---- framework-independent core (engines, profiles, presets) -----------------
add_library(sfim_core STATIC
    src/Core/Json.cpp
    src/Core/RealtimePool.cpp
    src/Profiles/InstrumentProfile.cpp
    src/Profiles/DesignedInstruments.cpp
    src/DSP/PartialKernelScalar.cpp
    src/VoiceManager/Voice.cpp
    src/SynthesisEngine/Engine.cpp
    src/MeasurementEngine/AudioFile.cpp
    src/MeasurementEngine/Mapping.cpp
    src/MeasurementEngine/Spectral.cpp
    src/MeasurementEngine/Analyzer.cpp
    src/MeasurementEngine/MeasurementJob.cpp
    src/Presets/PresetLibrary.cpp)
target_include_directories(sfim_core PUBLIC src)
find_package(Threads REQUIRED)
target_link_libraries(sfim_core PUBLIC Threads::Threads)
if(WIN32)
    target_link_libraries(sfim_core PUBLIC avrt)
    target_compile_definitions(sfim_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(MSVC)
    target_compile_options(sfim_core PRIVATE /W4 /permissive- /utf-8 /wd4324)
else()
    target_compile_options(sfim_core PRIVATE -Wall -Wextra)
endif()

if(SFIM_ENABLE_AVX2 AND CMAKE_SYSTEM_PROCESSOR MATCHES "(x86_64|AMD64|x64)")
    target_sources(sfim_core PRIVATE src/DSP/PartialKernelAvx2.cpp)
    target_compile_definitions(sfim_core PRIVATE SFIM_HAVE_AVX2_TU)
    if(MSVC)
        set_source_files_properties(src/DSP/PartialKernelAvx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
    else()
        set_source_files_properties(src/DSP/PartialKernelAvx2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
    endif()
endif()

if(SFIM_BUILD_TESTS)
    enable_testing()
    add_executable(sfim_tests
        tests/TestMain.cpp
        tests/Unit/CoreTests.cpp
        tests/DSP/DspTests.cpp
        tests/Synthesis/SynthesisTests.cpp
        tests/Measurement/MeasurementTests.cpp
        tests/Integration/PipelineTests.cpp)
    target_include_directories(sfim_tests PRIVATE tests)
    target_link_libraries(sfim_tests PRIVATE sfim_core)
    if(MSVC)
        target_compile_options(sfim_tests PRIVATE /utf-8 /bigobj)
    endif()
    foreach(suite Unit DSP Synthesis Measurement Integration)
        add_test(NAME ${suite} COMMAND sfim_tests ${suite})
        set_tests_properties(${suite} PROPERTIES TIMEOUT 3600)
    endforeach()
    add_executable(sfim_benchmark tests/Performance/Benchmark.cpp)
    target_link_libraries(sfim_benchmark PRIVATE sfim_core)
    add_test(NAME PerformanceSmoke COMMAND sfim_benchmark --quick)
    set_tests_properties(PerformanceSmoke PROPERTIES TIMEOUT 3600)
endif()

if(SFIM_BUILD_APP)
    include(cmake/Application.cmake)
endif()
