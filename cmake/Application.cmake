include(FetchContent)
# Pinned to the exact commit of JUCE 8.0.13 (includes the VST3 SDK).
set(SFIM_JUCE_COMMIT 7c9d3783b127263d72bb65fe0a7e2dc8a02a7ac2)
set(SFIM_JUCE_PATH "" CACHE PATH "Use a local JUCE checkout instead of downloading")
if(SFIM_JUCE_PATH)
    add_subdirectory(${SFIM_JUCE_PATH} ${CMAKE_BINARY_DIR}/juce EXCLUDE_FROM_ALL)
else()
    FetchContent_Declare(juce GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG ${SFIM_JUCE_COMMIT})
    FetchContent_MakeAvailable(juce)
endif()

set(SFIM_APP_SOURCES
    src/VST3/PluginProcessor.cpp
    src/GUI/Editor.cpp
    src/GUI/PlayPanel.cpp
    src/GUI/PresetPanel.cpp
    src/GUI/MeasurementPanel.cpp)

set(SFIM_APP_DEFS
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_USE_FLAC=1
    JUCE_USE_OGGVORBIS=1
    JUCE_USE_MP3AUDIOFORMAT=0
    JUCE_WASAPI=1
    JUCE_DIRECTSOUND=0)

set(SFIM_APP_LIBS
    sfim_core
    juce::juce_audio_utils
    juce::juce_audio_formats
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags)

juce_add_plugin(SfimPlugin
    PRODUCT_NAME "SFIM Instrument"
    COMPANY_NAME "SFIM"
    BUNDLE_ID com.sfim.instrument
    PLUGIN_MANUFACTURER_CODE Sfim
    PLUGIN_CODE Sfi1
    FORMATS VST3
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    VST3_CATEGORIES Instrument Synth
    COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(SfimPlugin PRIVATE ${SFIM_APP_SOURCES} src/VST3/PluginEntry.cpp)
target_compile_definitions(SfimPlugin PUBLIC ${SFIM_APP_DEFS} JUCE_ASIO=0 JUCE_VST3_CAN_REPLACE_VST2=0) # the host owns audio I/O
target_link_libraries(SfimPlugin PRIVATE ${SFIM_APP_LIBS})

juce_add_gui_app(SfimStandalone PRODUCT_NAME "SFIM Instrument" COMPANY_NAME "SFIM")
target_sources(SfimStandalone PRIVATE ${SFIM_APP_SOURCES}
    src/Standalone/Main.cpp
    src/Audio/MmeDeviceType.cpp
    src/Audio/WaveOutStream.cpp)
# ASIO uses the headers bundled with JUCE (GPLv3 option, see docs/THIRD_PARTY.md).
target_compile_definitions(SfimStandalone PRIVATE ${SFIM_APP_DEFS} JUCE_ASIO=$<BOOL:${WIN32}>
    JUCE_APPLICATION_NAME_STRING="SFIM Instrument" JUCE_APPLICATION_VERSION_STRING="1.0.0")
target_link_libraries(SfimStandalone PRIVATE ${SFIM_APP_LIBS} juce::juce_gui_extra)
if(WIN32)
    target_link_libraries(SfimStandalone PRIVATE winmm avrt)
endif()
