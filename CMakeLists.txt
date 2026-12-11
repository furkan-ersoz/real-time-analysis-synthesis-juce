cmake_minimum_required(VERSION 3.22)
project(RTAnalSynth VERSION 0.0.1)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

add_subdirectory(libs/JUCE)

enable_testing()
add_subdirectory(core)

option(RTAS_WITH_ESSENTIA "Build the optional Essentia backend (Sine/SPR/SPS)" ON)
option(RTAS_BUILD_TESTS "Build tests and offline tools (smsrender, bench)" ON)

# --- Essentia (static, lightweight build: libs/essentia/install) ---
if(RTAS_WITH_ESSENTIA)
    set(ESSENTIA_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/libs/essentia/install)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(EIGEN3 REQUIRED IMPORTED_TARGET eigen3)

    add_library(essentia STATIC IMPORTED)
    set_target_properties(essentia PROPERTIES
        IMPORTED_LOCATION ${ESSENTIA_ROOT}/lib/libessentia.a
        INTERFACE_INCLUDE_DIRECTORIES "${ESSENTIA_ROOT}/include;${ESSENTIA_ROOT}/include/essentia")
    target_link_libraries(essentia INTERFACE PkgConfig::EIGEN3)
    if(APPLE)
        target_link_libraries(essentia INTERFACE "-framework Accelerate")
    endif()

    add_library(smsessentia STATIC backends/essentia/EssentiaModels.cpp)
    target_include_directories(smsessentia PUBLIC backends/essentia)
    target_link_libraries(smsessentia PUBLIC smscore essentia)
    set_target_properties(smsessentia PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

if(RTAS_BUILD_TESTS)
    add_executable(smsrender tools/smsrender.cpp)
    target_link_libraries(smsrender PRIVATE smscore)
    target_include_directories(smsrender PRIVATE tools)

    add_executable(bench tools/bench.cpp)
    target_link_libraries(bench PRIVATE smscore)
    target_include_directories(bench PRIVATE tools)

    if(RTAS_WITH_ESSENTIA)
        add_executable(essentia_audit tools/essentia_audit.cpp)
        target_link_libraries(essentia_audit PRIVATE essentia)
    endif()
endif()

juce_add_plugin(RTAnalSynth
    COMPANY_NAME "DSPforSMC"
    PLUGIN_MANUFACTURER_CODE Dsms
    PLUGIN_CODE Rtas
    FORMATS AU VST3 Standalone
    PRODUCT_NAME "RTAnalSynth"
    COPY_PLUGIN_AFTER_BUILD FALSE
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    MICROPHONE_PERMISSION_ENABLED FALSE
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

target_sources(RTAnalSynth PRIVATE
    Source/PluginEditor.cpp
    Source/PluginProcessor.cpp
    Source/AudioLoader.cpp
    Source/Player.cpp
    Source/RenderScheduler.cpp
    Source/ui/SpectrogramImage.cpp
    Source/ui/SpectrogramView.cpp
    Source/ui/ParamPanel.cpp
    Source/ui/MixPanel.cpp
    Source/ui/CaptureWindow.cpp)

juce_add_binary_data(RTAnalSynthData SOURCES
    resources/sounds/bendir.wav
    resources/sounds/piano.wav
    resources/sounds/vignesh.wav
    resources/sounds/ocean.wav
    resources/sounds/sax-phrase-short.wav)
set_target_properties(RTAnalSynthData PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(RTAS_WITH_ESSENTIA)
    target_link_libraries(RTAnalSynth PRIVATE smsessentia)
    target_compile_definitions(RTAnalSynth PRIVATE RTAS_WITH_ESSENTIA=1)
endif()

target_compile_definitions(RTAnalSynth PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(RTAnalSynth
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
        smscore
        RTAnalSynthData
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

if(RTAS_BUILD_TESTS)
    add_subdirectory(tests)

    if(APPLE)
        # Standalone checks (SPEC section 13): smoke launch, async self-test, UI snapshots
        set(RTAS_APP "${CMAKE_BINARY_DIR}/RTAnalSynth_artefacts/$<CONFIG>/Standalone/RTAnalSynth.app/Contents/MacOS/RTAnalSynth")
        add_test(NAME standalone_smoke COMMAND ${CMAKE_SOURCE_DIR}/tools/run_standalone_test.sh smoke ${RTAS_APP})
        add_test(NAME standalone_selftest COMMAND ${CMAKE_SOURCE_DIR}/tools/run_standalone_test.sh selftest ${RTAS_APP} ${CMAKE_BINARY_DIR}/selftest.log)
        add_test(NAME ui_snapshot COMMAND ${CMAKE_SOURCE_DIR}/tools/run_standalone_test.sh snapshot ${RTAS_APP} ${CMAKE_SOURCE_DIR}/docs/screenshots)
        set_tests_properties(standalone_smoke standalone_selftest ui_snapshot PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)
    endif()
endif()
