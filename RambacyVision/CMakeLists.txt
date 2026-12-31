cmake_minimum_required(VERSION 3.22)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
project(RambacyVision VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(DEFINED JUCE_DIR_LOCAL)
    add_subdirectory(${JUCE_DIR_LOCAL} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.15 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(FORMATS VST3)
if(APPLE)
    list(APPEND FORMATS AU)
endif()

juce_add_plugin(RambacyVision
    COMPANY_NAME             "Rambacy"
    BUNDLE_ID                com.rambacy.vision
    PLUGIN_MANUFACTURER_CODE Rmby
    PLUGIN_CODE              RbVs
    FORMATS                  ${FORMATS}
    PRODUCT_NAME             "Rambacy Vision"
    IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE NEEDS_MIDI_OUTPUT FALSE IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD  FALSE
    VST3_CATEGORIES          Fx EQ Analyzer
    AU_MAIN_TYPE             kAudioUnitType_Effect)

juce_add_binary_data(VisionAssets SOURCES Assets/Inter-Medium.otf Assets/Inter-SemiBold.otf)
target_sources(RambacyVision PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_include_directories(RambacyVision PUBLIC Source)
target_compile_definitions(RambacyVision PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(RambacyVision
    PRIVATE VisionAssets juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

option(VISION_TESTS "Build the precision tests" OFF)
if(VISION_TESTS)
    add_executable(VisionTests Tests/Tests.cpp)
    target_compile_features(VisionTests PRIVATE cxx_std_20)
    target_compile_definitions(VisionTests PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1)
    target_compile_definitions(RambacyVision PUBLIC JUCE_MODAL_LOOPS_PERMITTED=1)
    target_include_directories(VisionTests PRIVATE $<TARGET_PROPERTY:RambacyVision,INCLUDE_DIRECTORIES>)
    target_compile_definitions(VisionTests PRIVATE $<TARGET_PROPERTY:RambacyVision,COMPILE_DEFINITIONS>)
    target_link_libraries(VisionTests PRIVATE RambacyVision)
endif()
