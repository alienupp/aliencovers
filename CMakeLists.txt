cmake_minimum_required(VERSION 3.22)
# Mac: Apple chips only, because the AI engine's packages no longer exist for Intel Macs
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Oldest macOS the app opens on")
set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Mac processor")
project(AlienCovers VERSION 0.9.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Static MSVC runtime: the .exe / .vst3 run on any Windows PC without the VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MSVC)
    add_compile_options(/MP)   # compile each target's files in parallel
endif()

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(JUCE)

# Time-stretching for Tempo Match (MIT, header-only; pulls in signalsmith-linear)
FetchContent_Declare(signalsmith-stretch
    GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git
    GIT_TAG        1.4.0
    GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(signalsmith-stretch)

set(ALIENCOVERS_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND ALIENCOVERS_FORMATS AU)   # Logic Pro and GarageBand only load Audio Units
endif()

juce_add_plugin(AlienCovers
    COMPANY_NAME              "AlienUPP"
    BUNDLE_ID                 "com.alienupp.aliencovers"
    PLUGIN_MANUFACTURER_CODE  Alup
    PLUGIN_CODE               AlCv
    FORMATS                   ${ALIENCOVERS_FORMATS}
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "AlienCovers records your voice or instrument when you press RECORD."
    PRODUCT_NAME              "AlienCovers"
    PLIST_TO_MERGE            "<plist><dict><key>CFBundleLocalizations</key><array><string>en</string><string>es</string><string>fr</string></array></dict></plist>"
    ICON_BIG                  "${CMAKE_CURRENT_SOURCE_DIR}/Resources/icon.png"
    IS_SYNTH                  TRUE
    NEEDS_MIDI_INPUT          TRUE
    NEEDS_MIDI_OUTPUT         FALSE
    IS_MIDI_EFFECT            FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD   FALSE
    VST3_CATEGORIES           Instrument Synth)

file(GLOB ALIENCOVERS_DRUMS CONFIGURE_DEPENDS Resources/drums/*.flac)   # made by Tools/make_drums.py
juce_add_binary_data(AlienCoversData SOURCES Resources/logo.png Resources/logo_small.png Resources/lang/strings.txt ${ALIENCOVERS_DRUMS})

target_sources(AlienCovers PRIVATE
    Source/Language.cpp
    Source/Song.cpp
    Source/SynthVoice.cpp
    Source/DrumSamples.cpp
    Source/CoverPlayer.cpp
    Source/EngineRunner.cpp
    Source/PluginHost.cpp
    Source/TempoTools.cpp
    Source/PluginProcessor.cpp
    Source/TempoMatchView.cpp
    Source/VocalTuner.cpp
    Source/PianoRoll.cpp
    Source/HelpView.cpp
    Source/StandaloneApp.cpp
    Source/PluginEditor.cpp)

# Dev builds look for the engine script in the source tree first (see EngineRunner.cpp).
# Off for shareable builds:  cmake -DALIENCOVERS_DEV_ENGINE=OFF
option(ALIENCOVERS_DEV_ENGINE "Prefer engine/aliencovers_engine.py from this source tree" ON)
if(ALIENCOVERS_DEV_ENGINE)
    target_compile_definitions(AlienCovers PUBLIC ALIENCOVERS_DEV_ENGINE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/engine")
endif()

# Links shown in Help > About (hidden while empty)
set(ALIENCOVERS_REPO_URL "" CACHE STRING "Source code page")
set(ALIENCOVERS_DONATE_URL "" CACHE STRING "Donation page")
set_property(SOURCE Source/HelpView.cpp PROPERTY COMPILE_DEFINITIONS
    ALIENCOVERS_VERSION="${PROJECT_VERSION}"
    ALIENCOVERS_REPO_URL="${ALIENCOVERS_REPO_URL}"
    ALIENCOVERS_DONATE_URL="${ALIENCOVERS_DONATE_URL}")

target_compile_definitions(AlienCovers PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_PLUGINHOST_VST3=1)

target_link_libraries(AlienCovers
    PRIVATE
        AlienCoversData
        signalsmith-stretch
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Offline render test for every instrument:  AlienCoversSoundCheck <outDir>
juce_add_console_app(AlienCoversSoundCheck PRODUCT_NAME "AlienCoversSoundCheck")
target_sources(AlienCoversSoundCheck PRIVATE Tests/SoundCheck.cpp Source/Language.cpp Source/Song.cpp Source/SynthVoice.cpp Source/DrumSamples.cpp Source/CoverPlayer.cpp
               Source/EngineRunner.cpp Source/PluginHost.cpp Source/TempoTools.cpp Source/PluginProcessor.cpp Source/TempoMatchView.cpp Source/VocalTuner.cpp Source/PianoRoll.cpp Source/HelpView.cpp Source/StandaloneApp.cpp Source/PluginEditor.cpp)
target_compile_definitions(AlienCoversSoundCheck PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1)
target_link_libraries(AlienCoversSoundCheck PRIVATE AlienCoversData signalsmith-stretch juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
                      juce::juce_recommended_config_flags)


# Tempo Match from the command line:  AlienCoversTempo <files...> --bpm 96   (see Tools/TempoCli.cpp)
juce_add_console_app(AlienCoversTempo PRODUCT_NAME "AlienCoversTempo")
target_sources(AlienCoversTempo PRIVATE Tools/TempoCli.cpp Source/TempoTools.cpp)
target_compile_definitions(AlienCoversTempo PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(AlienCoversTempo PRIVATE signalsmith-stretch juce::juce_audio_formats juce::juce_gui_basics juce::juce_dsp juce::juce_recommended_config_flags)

# Offscreen screenshots of the editor:  AlienCoversShots <outDir> <projectFolder>
juce_add_console_app(AlienCoversShots PRODUCT_NAME "AlienCoversShots")
target_sources(AlienCoversShots PRIVATE Tests/Shots.cpp Source/Language.cpp Source/Song.cpp Source/SynthVoice.cpp Source/DrumSamples.cpp Source/CoverPlayer.cpp
               Source/EngineRunner.cpp Source/PluginHost.cpp Source/TempoTools.cpp Source/PluginProcessor.cpp Source/TempoMatchView.cpp Source/VocalTuner.cpp Source/PianoRoll.cpp Source/HelpView.cpp Source/StandaloneApp.cpp Source/PluginEditor.cpp)
target_compile_definitions(AlienCoversShots PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1)
target_link_libraries(AlienCoversShots PRIVATE AlienCoversData signalsmith-stretch juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
                      juce::juce_recommended_config_flags)

# Tests every promised feature on a copy of a project (see Tests/ClaimCheck.cpp)
juce_add_console_app(AlienCoversClaimCheck PRODUCT_NAME "AlienCoversClaimCheck")
target_sources(AlienCoversClaimCheck PRIVATE Tests/ClaimCheck.cpp Source/Language.cpp Source/Song.cpp Source/SynthVoice.cpp Source/DrumSamples.cpp Source/CoverPlayer.cpp
               Source/EngineRunner.cpp Source/PluginHost.cpp Source/TempoTools.cpp Source/PluginProcessor.cpp Source/TempoMatchView.cpp Source/VocalTuner.cpp Source/PianoRoll.cpp Source/HelpView.cpp Source/StandaloneApp.cpp Source/PluginEditor.cpp)
target_compile_definitions(AlienCoversClaimCheck PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1)
target_link_libraries(AlienCoversClaimCheck PRIVATE AlienCoversData signalsmith-stretch juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
                      juce::juce_recommended_config_flags)

if(WIN32)   # the video recorders use Windows' own pipes and NVIDIA's encoder
# Records the demonstration video by driving the real editor (see Tests/DemoVideo.cpp)
juce_add_console_app(AlienCoversDemo PRODUCT_NAME "AlienCoversDemo")
target_sources(AlienCoversDemo PRIVATE Tests/DemoVideo.cpp Source/Language.cpp Source/Song.cpp Source/SynthVoice.cpp Source/DrumSamples.cpp Source/CoverPlayer.cpp
               Source/EngineRunner.cpp Source/PluginHost.cpp Source/TempoTools.cpp Source/PluginProcessor.cpp Source/TempoMatchView.cpp Source/VocalTuner.cpp Source/PianoRoll.cpp Source/HelpView.cpp Source/StandaloneApp.cpp Source/PluginEditor.cpp)
target_compile_definitions(AlienCoversDemo PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1)
target_link_libraries(AlienCoversDemo PRIVATE AlienCoversData signalsmith-stretch juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
                      juce::juce_recommended_config_flags)

# Records the vertical promo video (see Tests/PromoVideo.cpp)
juce_add_console_app(AlienCoversPromo PRODUCT_NAME "AlienCoversPromo")
target_sources(AlienCoversPromo PRIVATE Tests/PromoVideo.cpp Source/Language.cpp Source/Song.cpp Source/SynthVoice.cpp Source/DrumSamples.cpp Source/CoverPlayer.cpp
               Source/EngineRunner.cpp Source/PluginHost.cpp Source/TempoTools.cpp Source/PluginProcessor.cpp Source/TempoMatchView.cpp Source/VocalTuner.cpp Source/PianoRoll.cpp Source/HelpView.cpp Source/StandaloneApp.cpp Source/PluginEditor.cpp)
target_compile_definitions(AlienCoversPromo PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1)
target_link_libraries(AlienCoversPromo PRIVATE AlienCoversData signalsmith-stretch juce::juce_audio_utils juce::juce_audio_formats juce::juce_dsp
                      juce::juce_recommended_config_flags)

endif()
