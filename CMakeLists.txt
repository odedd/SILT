cmake_minimum_required(VERSION 3.22)

set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
# Windows: link the runtime statically so the installer needs no VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "")
project(Silt VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(SILT_COPY_AFTER_BUILD "Copy the built plugins into the user's plug-in folders" OFF)
option(SILT_BUILD_TESTS "Build the claims harness (tests/SiltClaims.cpp)" ON)
set(JUCE_DIR "" CACHE PATH "Path to a JUCE checkout; fetched from GitHub when empty")

if(JUCE_DIR)
    add_subdirectory(${JUCE_DIR} ${CMAKE_BINARY_DIR}/JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG master GIT_SHALLOW ON)
    FetchContent_MakeAvailable(JUCE)
endif()

if(APPLE)
    set(SILT_FORMATS AU VST3 Standalone)
else()
    set(SILT_FORMATS VST3 Standalone)
endif()

juce_add_plugin(Silt
    COMPANY_NAME "ClassPlugin"
    BUNDLE_ID com.classplugin.silt
    PLUGIN_MANUFACTURER_CODE Clpg
    PLUGIN_CODE Silt
    FORMATS ${SILT_FORMATS}
    PRODUCT_NAME "SILT"
    DESCRIPTION "Lo-fi channel strip"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD ${SILT_COPY_AFTER_BUILD}
    VST3_CATEGORIES Fx Distortion
    AU_MAIN_TYPE kAudioUnitType_Effect)

# The interface is built from the generated raster skin, not vector drawing.
file(GLOB SILT_SKIN CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/design/assets/*.png)
juce_add_binary_data(SiltSkin SOURCES ${SILT_SKIN})

target_sources(Silt PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_include_directories(Silt PRIVATE Source)

target_compile_definitions(Silt PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    _USE_MATH_DEFINES=1)

target_link_libraries(Silt
    PRIVATE SiltSkin juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags)

if(SILT_BUILD_TESTS)
    enable_testing()
    add_executable(silt_claims tests/SiltClaims.cpp)
    target_compile_definitions(silt_claims PRIVATE _USE_MATH_DEFINES=1)
    if(NOT MSVC)
        target_compile_options(silt_claims PRIVATE -O3 -Wno-unused-function)
    endif()
    add_test(NAME silt_claims COMMAND silt_claims)

    # Renders the editor to PNG without a host (used to check the skin).
    add_executable(silt_snapshot tests/Snapshot.cpp)
    target_include_directories(silt_snapshot PRIVATE $<TARGET_PROPERTY:Silt,INCLUDE_DIRECTORIES>)
    target_compile_definitions(silt_snapshot PRIVATE $<TARGET_PROPERTY:Silt,COMPILE_DEFINITIONS>)
    target_link_libraries(silt_snapshot PRIVATE Silt)
endif()
