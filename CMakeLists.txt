cmake_minimum_required(VERSION 3.22)

if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version" FORCE)
endif()

if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal macOS architectures" FORCE)
endif()

project(AetherAmbient VERSION 2.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(JUCE_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
set(JUCE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

set(AETHER_JUCE_PATH "" CACHE PATH "Existing local JUCE checkout")
if(NOT AETHER_JUCE_PATH AND EXISTS "/Users/ralphserpe/Developer/JUCE/CMakeLists.txt")
    set(AETHER_JUCE_PATH "/Users/ralphserpe/Developer/JUCE" CACHE PATH "Local JUCE checkout" FORCE)
endif()

if(AETHER_JUCE_PATH)
    add_subdirectory("${AETHER_JUCE_PATH}" "${CMAKE_BINARY_DIR}/juce-src" EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(
        JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.17
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(JUCE)
endif()

# Paths to the user's homemade DSP repositories on this machine
set(AETHER_ENGINE_DIR  "/Users/ralphserpe/AetherEngine/Source")
set(MODERN_PAD_DIR     "/Users/ralphserpe/modern-pad-synth/Source")
set(SIXAM_DIR          "/Users/ralphserpe/6AM/Source")
set(JIKASEI_DIR        "/Users/ralphserpe/Jikasei/Source")
set(FIRMAMENT_DIR      "/Users/ralphserpe/Firmament/Source")

# ------------------------------------------------------------------------------
# Isolated Static DSP Libraries (zero include-path collisions across engines!)
# ------------------------------------------------------------------------------
add_library(AetherFirmamentDSP STATIC
    "${FIRMAMENT_DIR}/FirmamentDSP.cpp"
)
target_include_directories(AetherFirmamentDSP PUBLIC "${FIRMAMENT_DIR}")
target_compile_features(AetherFirmamentDSP PUBLIC cxx_std_20)

add_library(AetherJikaseiDSP STATIC
    "${JIKASEI_DIR}/DSP/SampleBank.cpp"
    "${JIKASEI_DIR}/DSP/WavetableBank.cpp"
    "${JIKASEI_DIR}/DSP/GranularVoice.cpp"
    "${JIKASEI_DIR}/DSP/JikaseiEngine.cpp"
    "${JIKASEI_DIR}/Presets.cpp"
)
target_include_directories(AetherJikaseiDSP PRIVATE "${JIKASEI_DIR}")
target_compile_features(AetherJikaseiDSP PUBLIC cxx_std_20)

add_library(AetherSixAmDSP STATIC
    "${SIXAM_DIR}/DSP/Engine/FilterRouting.cpp"
    "${SIXAM_DIR}/DSP/Engine/LayerVoice.cpp"
    "${SIXAM_DIR}/DSP/Engine/MidiRouter.cpp"
    "${SIXAM_DIR}/DSP/Engine/MpeZoneTracker.cpp"
    "${SIXAM_DIR}/DSP/Engine/SynthEngine.cpp"
    "${SIXAM_DIR}/DSP/Engine/Voice.cpp"
    "${SIXAM_DIR}/DSP/Engine/VoiceAllocator.cpp"
    "${SIXAM_DIR}/DSP/Envelopes/Adsr.cpp"
    "${SIXAM_DIR}/DSP/FX/ChorusPhaser.cpp"
    "${SIXAM_DIR}/DSP/FX/MasterFxChain.cpp"
    "${SIXAM_DIR}/DSP/FX/PitchShifter.cpp"
    "${SIXAM_DIR}/DSP/FX/ShimmerReverb.cpp"
    "${SIXAM_DIR}/DSP/FX/StereoDelay.cpp"
    "${SIXAM_DIR}/DSP/FX/TapeSaturator.cpp"
    "${SIXAM_DIR}/DSP/Generators/GranularEngine.cpp"
    "${SIXAM_DIR}/DSP/Generators/ProceduralGrainSources.cpp"
    "${SIXAM_DIR}/DSP/Generators/ProceduralWavetableFactory.cpp"
    "${SIXAM_DIR}/DSP/Generators/TextureGenerator.cpp"
    "${SIXAM_DIR}/DSP/Generators/VAOscillator.cpp"
    "${SIXAM_DIR}/DSP/Generators/WavetableOscillator.cpp"
    "${SIXAM_DIR}/DSP/Generators/WavetableSet.cpp"
    "${SIXAM_DIR}/DSP/Modulation/GlobalModSources.cpp"
    "${SIXAM_DIR}/DSP/Modulation/ModMatrix.cpp"
)
target_include_directories(AetherSixAmDSP PRIVATE "${SIXAM_DIR}")
target_link_libraries(AetherSixAmDSP PRIVATE juce::juce_audio_basics juce::juce_dsp juce::juce_core)
target_compile_definitions(AetherSixAmDSP PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
target_compile_features(AetherSixAmDSP PUBLIC cxx_std_20)

# Thin adapter compilation units so each engine sees ONLY its own include root
add_library(AetherAdapters STATIC
    Source/Synth/ModernPadAdapter.cpp
    Source/Synth/SixAmAdapter.cpp
    Source/Synth/JikaseiAdapter.cpp
)
target_include_directories(AetherAdapters PUBLIC Source)
target_compile_features(AetherAdapters PUBLIC cxx_std_20)
set_source_files_properties(Source/Synth/ModernPadAdapter.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/Source;${MODERN_PAD_DIR}")
set_source_files_properties(Source/Synth/SixAmAdapter.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/Source;${SIXAM_DIR}")
set_source_files_properties(Source/Synth/JikaseiAdapter.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/Source;${JIKASEI_DIR}")
target_link_libraries(AetherAdapters
    PUBLIC
        AetherFirmamentDSP
        AetherJikaseiDSP
        AetherSixAmDSP
        juce::juce_audio_basics
        juce::juce_core
)
target_compile_definitions(AetherAdapters PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)

# ------------------------------------------------------------------------------
# Aether Ambient — Multi-Output AUv2 Software Instrument + Standalone App
# ------------------------------------------------------------------------------
juce_add_plugin(AetherAmbient
    COMPANY_NAME "AetherEngine"
    COMPANY_COPYRIGHT "AetherEngine"
    BUNDLE_ID "com.aetherengine.AetherAmbient"
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    PLUGIN_MANUFACTURER_CODE Aeth
    PLUGIN_CODE AAmb
    FORMATS AU Standalone
    PRODUCT_NAME "Aether Ambient"
    PLUGIN_NAME "Aether Ambient"
    DESCRIPTION "All-in-one generative ambient MIDI composer and multi-engine synthesizer suite"
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    AU_EXPORT_PREFIX AetherAmbientAU
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE
)

target_sources(AetherAmbient
    PRIVATE
        Source/DSP/AmbientLayerFX.cpp
        Source/Composer/AmbientGenerativeEngine.cpp
        Source/Synth/PianobookSampler.cpp
        Source/Synth/InstrumentBay.cpp
        Source/Synth/AmbientEnsembleRack.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
)

target_include_directories(AetherAmbient
    PRIVATE
        Source
        "${AETHER_ENGINE_DIR}"
        "${FIRMAMENT_DIR}"
)

target_compile_definitions(AetherAmbient
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_REPORT_APP_USAGE=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
)

target_link_libraries(AetherAmbient
    PRIVATE
        AetherAdapters
        AetherFirmamentDSP
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
)

if(APPLE)
    set_target_properties(AetherAmbient PROPERTIES
        XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-"
        XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED NO
    )
    foreach(plugin_target AetherAmbient_AU AetherAmbient_Standalone)
        if(TARGET ${plugin_target})
            add_custom_command(TARGET ${plugin_target} POST_BUILD
                COMMAND codesign --force --deep --sign - --timestamp=none "$<TARGET_BUNDLE_DIR:${plugin_target}>"
                VERBATIM
            )
        endif()
    endforeach()
endif()

# ------------------------------------------------------------------------------
# Headless DSP & Integration Test Suite
# ------------------------------------------------------------------------------
juce_add_console_app(AetherAmbientTests
    PRODUCT_NAME "AetherAmbientTests"
)
target_sources(AetherAmbientTests
    PRIVATE
        Tests/AetherAmbientTests.cpp
        Source/DSP/AmbientLayerFX.cpp
        Source/Composer/AmbientGenerativeEngine.cpp
        Source/Synth/PianobookSampler.cpp
        Source/Synth/InstrumentBay.cpp
        Source/Synth/AmbientEnsembleRack.cpp
)
target_include_directories(AetherAmbientTests
    PRIVATE
        Source
        "${AETHER_ENGINE_DIR}"
        "${FIRMAMENT_DIR}"
)
target_compile_features(AetherAmbientTests PRIVATE cxx_std_20)
target_compile_definitions(AetherAmbientTests
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_REPORT_APP_USAGE=0
        JUCE_DISPLAY_SPLASH_SCREEN=0
)
target_link_libraries(AetherAmbientTests
    PRIVATE
        AetherAdapters
        AetherFirmamentDSP
        juce::juce_audio_formats
        juce::juce_audio_basics
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_core
)
