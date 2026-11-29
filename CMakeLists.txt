cmake_minimum_required(VERSION 3.22)
project(DefBox110 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static C++ runtime: the app and the plugin run on PCs without the Visual C++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Engine: plain C++, no JUCE. The app and plugin targets arrive in a later piece.
file(GLOB ENGINE_SOURCES CONFIGURE_DEPENDS src/engine/*.cpp)
# The voicing board's netlists, compiled in (rebuilt whenever a .cir changes).
file(GLOB CIRCUIT_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/engine/circuits/*.cir)
set(CIRCUITS_CPP ${CMAKE_BINARY_DIR}/gen/Circuits.cpp)
add_custom_command(OUTPUT ${CIRCUITS_CPP}
    COMMAND ${CMAKE_COMMAND} -DOUT=${CIRCUITS_CPP} "-DFILES=${CIRCUIT_FILES}" -P ${CMAKE_SOURCE_DIR}/cmake/embed_circuits.cmake
    DEPENDS ${CIRCUIT_FILES} ${CMAKE_SOURCE_DIR}/cmake/embed_circuits.cmake
    COMMENT "Embedding circuit netlists")
add_library(defbox_engine STATIC ${ENGINE_SOURCES} ${CIRCUITS_CPP})
target_include_directories(defbox_engine PUBLIC src/engine)

add_executable(engine_tests tests/engine_tests.cpp tests/sequencer_tests.cpp tests/panel_tests.cpp tests/midi_tests.cpp)
target_link_libraries(engine_tests PRIVATE defbox_engine)
set_target_properties(engine_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# voicesim: renders one voice through the engine with part overrides (tools/tune.py drives it).
add_executable(voicesim tools/voicesim.cpp)
target_link_libraries(voicesim PRIVATE defbox_engine)
set_target_properties(voicesim PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# presetrender: renders the 16 presets through the whole machine for the listening round.
add_executable(presetrender tools/presetrender.cpp)
target_link_libraries(presetrender PRIVATE defbox_engine)
set_target_properties(presetrender PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# ---------------------------------------------------------------- The app (standalone + VST3)
# Copying into C:\Program Files\Common Files\VST3 needs write access there (usually admin).
# Configure with -DDEFBOX_COPY_VST3=OFF to only build into build/.
option(DEFBOX_COPY_VST3 "Copy the VST3 into the system VST3 folder after each build" ON)

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.6
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

# Panel artwork compiled into the program (BinaryData::defbox_logo_svg).
juce_add_binary_data(DefBoxAssets SOURCES assets/defbox_logo.svg assets/myrtle_decal.svg
    assets/fonts/D-DIN.ttf assets/fonts/D-DIN-Bold.ttf) # D-DIN: SIL OFL 1.1, see licenses/D-DIN-OFL.txt

juce_add_plugin(DefBox110
    COMPANY_NAME "rommix0"
    PRODUCT_NAME "Def Box 110"
    PLUGIN_MANUFACTURER_CODE DefB
    PLUGIN_CODE D110
    BUNDLE_ID com.defbox.defbox110
    ICON_BIG assets/icon.svg          # 48 and 256 px: the panel as a face
    ICON_SMALL assets/icon_small.svg  # 16 and 32 px: the same face, bolder
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE            # the accent note (ACC TRIG OUT)
    VST3_CATEGORIES Instrument Drum
    COPY_PLUGIN_AFTER_BUILD ${DEFBOX_COPY_VST3}
    FORMATS Standalone VST3)

# JUCE's copy into the system VST3 folder drops the System flag that makes Explorer read the
# bundle's desktop.ini, so the installed plugin would show a plain folder. Set it again.
if(WIN32 AND DEFBOX_COPY_VST3)
    get_target_property(vst3_copy_dir DefBox110_VST3 JUCE_PLUGIN_COPY_DIR)
    add_custom_command(TARGET DefBox110_VST3 POST_BUILD
        COMMAND attrib +s "$<GENEX_EVAL:${vst3_copy_dir}>/Def Box 110.vst3/desktop.ini"
        COMMAND attrib +s "$<GENEX_EVAL:${vst3_copy_dir}>/Def Box 110.vst3"
        VERBATIM)
endif()

set(APP_SOURCES src/PluginProcessor.cpp src/PluginEditor.cpp src/Lcd.cpp)
target_sources(DefBox110 PRIVATE ${APP_SOURCES})
target_compile_definitions(DefBox110 PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(DefBox110
    PRIVATE juce::juce_audio_utils defbox_engine DefBoxAssets
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Smoke test of the real processor and editor (parameters, keys, MIDI, saved state) without audio hardware.
juce_add_console_app(processor_smoke PRODUCT_NAME "processor_smoke")
target_sources(processor_smoke PRIVATE tests/processor_smoke.cpp ${APP_SOURCES})
target_compile_definitions(processor_smoke PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(processor_smoke PRIVATE juce::juce_audio_utils defbox_engine DefBoxAssets
    PUBLIC juce::juce_recommended_config_flags)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # XInput only adds multitouch on Linux, and its headers (libxi-dev) aren't a given.
    # JACK is off by default in JUCE; JUCE loads libjack at runtime when it's installed.
    target_compile_definitions(DefBox110 PUBLIC JUCE_USE_XINPUT=0 JUCE_JACK=1)
    target_compile_definitions(processor_smoke PRIVATE JUCE_USE_XINPUT=0)
    # C++ runtime linked in, so the plugin can't clash with a DAW that bundles an older libstdc++.
    foreach(t DefBox110_Standalone DefBox110_VST3)
        target_link_options(${t} PRIVATE -static-libstdc++ -static-libgcc)
    endforeach()
    # ...and kept private: the plugin exports only its VST3 entry points.
    target_link_options(DefBox110_VST3 PRIVATE "-Wl,--version-script=${CMAKE_SOURCE_DIR}/cmake/vst3_exports.map")
endif()
