cmake_minimum_required(VERSION 3.22)
project(SCAR VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(DEFINED JUCE_SOURCE_DIR_LOCAL)
    add_subdirectory(${JUCE_SOURCE_DIR_LOCAL} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.10
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(SCAR_FORMATS VST3)
if(APPLE)
    list(APPEND SCAR_FORMATS AU)
endif()

juce_add_plugin(Scar
    COMPANY_NAME "INFEED"
    BUNDLE_ID com.infeed.scar
    PLUGIN_MANUFACTURER_CODE Infd
    PLUGIN_CODE IfSc
    FORMATS ${SCAR_FORMATS}
    PRODUCT_NAME "SCAR"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    AU_MAIN_TYPE kAudioUnitType_Effect
    VST3_CATEGORIES Fx Distortion)

target_sources(Scar PRIVATE Source/PluginProcessor.cpp Source/WebEditor.cpp)

# interfaccia web (HTML, immagini, font) incorporata nel plugin: funziona offline
juce_add_binary_data(ScarUI SOURCES
    ui/index.html ui/knob.webp ui/logo.webp
    ui/Oswald.ttf ui/ShareTechMono.ttf ui/BigShoulders.ttf)

target_compile_definitions(Scar PUBLIC
    JUCE_WEB_BROWSER=1
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(Scar
    PRIVATE
        ScarUI
        juce::juce_audio_processors
        juce::juce_gui_extra
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# test offline del plugin intero (parametri, preset, stato, ponte web) senza DAW
option(SCAR_TESTS "Build offline plugin test" OFF)
if(SCAR_TESTS)
    juce_add_console_app(ScarPluginTest PRODUCT_NAME "ScarPluginTest")
    target_sources(ScarPluginTest PRIVATE tests/plugin_test.cpp Source/PluginProcessor.cpp)
    target_compile_definitions(ScarPluginTest PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JucePlugin_Name="SCAR" JucePlugin_VersionString="0.1.0" SCAR_NO_WEBVIEW=1)
    target_link_libraries(ScarPluginTest PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)
endif()
