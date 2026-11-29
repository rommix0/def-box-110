cmake_minimum_required(VERSION 3.22)
project(DefBox110 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static C++ runtime: the app and the plugin run on PCs without the Visual C++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Engine: plain C++, no JUCE.
file(GLOB ENGINE_SOURCES CONFIGURE_DEPENDS src/engine/*.cpp)
list(REMOVE_ITEM ENGINE_SOURCES ${CMAKE_SOURCE_DIR}/src/engine/KernelsNone.cpp)
# The voicing board's netlists, compiled in (rebuilt whenever a .cir changes).
file(GLOB CIRCUIT_FILES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/engine/circuits/*.cir)
set(CIRCUITS_CPP ${CMAKE_BINARY_DIR}/gen/Circuits.cpp)
add_custom_command(OUTPUT ${CIRCUITS_CPP}
    COMMAND ${CMAKE_COMMAND} -DOUT=${CIRCUITS_CPP} "-DFILES=${CIRCUIT_FILES}" -P ${CMAKE_SOURCE_DIR}/cmake/embed_circuits.cmake
    DEPENDS ${CIRCUIT_FILES} ${CMAKE_SOURCE_DIR}/cmake/embed_circuits.cmake
    COMMENT "Embedding circuit netlists"
    VERBATIM) # quotes the ;-separated file list for the shell (Makefile generators)
add_library(defbox_engine_core OBJECT ${ENGINE_SOURCES} ${CIRCUITS_CPP})
target_include_directories(defbox_engine_core PUBLIC src/engine)
# The solver's per-netlist kernels, generated from the same netlists by a tool built from the engine itself
# (linked with KernelsNone.cpp, so it has no kernels of its own).
add_executable(gen_kernels tools/gen_kernels.cpp src/engine/KernelsNone.cpp $<TARGET_OBJECTS:defbox_engine_core>)
target_include_directories(gen_kernels PRIVATE src/engine)
set(KERNELS_CPP ${CMAKE_BINARY_DIR}/gen/Kernels.cpp)
add_custom_command(OUTPUT ${KERNELS_CPP}
    COMMAND gen_kernels ${KERNELS_CPP}
    DEPENDS gen_kernels
    COMMENT "Generating circuit kernels"
    VERBATIM)
add_library(defbox_engine STATIC $<TARGET_OBJECTS:defbox_engine_core> ${KERNELS_CPP})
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

# Release archive: `cmake --build build --config Release --target dist` builds the app and the VST3,
# then writes dist/DefBox110-<version>-win64.zip (plus the unpacked folder), or on Linux
# dist/DefBox110-<version>-linux-x64.tar.gz (dist/ is git-ignored).
set(dist_dir "${CMAKE_SOURCE_DIR}/dist")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(dist_name "DefBox110-${PROJECT_VERSION}-linux-x64")
    set(dist_archive "${dist_name}.tar.gz")
    set(dist_tar_args czf "${dist_archive}")
    # Staged in the build tree: the repo may sit on a drive without Unix modes (WSL's /mnt/c shows
    # everything as 0777, which tar would record). Folders 755, files 644, the two binaries 755.
    set(dist_stage "${CMAKE_BINARY_DIR}/dist")
    set(dist_fix_modes
        COMMAND find "${dist_stage}/${dist_name}" -type d -exec chmod 755 {} +
        COMMAND find "${dist_stage}/${dist_name}" -type f -exec chmod 644 {} +
        COMMAND chmod 755 "${dist_stage}/${dist_name}/Def Box 110"
                "${dist_stage}/${dist_name}/Def Box 110.vst3/Contents/x86_64-linux/Def Box 110.so")
else()
    set(dist_name "DefBox110-${PROJECT_VERSION}-win64")
    set(dist_archive "${dist_name}.zip")
    set(dist_tar_args cf "${dist_archive}" --format=zip)
    set(dist_stage "${dist_dir}")
    set(dist_fix_modes "")
endif()
add_custom_target(dist
    # Fails unless --config Release: a Debug zip would carry the release name.
    COMMAND "$<IF:$<CONFIG:Release>,${CMAKE_COMMAND};-E;true,${CMAKE_COMMAND};-E;false>"
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${dist_stage}/${dist_name}" "${dist_stage}/${dist_archive}"
            "${dist_dir}/${dist_name}" "${dist_dir}/${dist_archive}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${dist_stage}/${dist_name}/docs/images" "${dist_dir}"
    COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:DefBox110_Standalone>" "${dist_stage}/${dist_name}/"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "$<GENEX_EVAL:$<TARGET_PROPERTY:DefBox110_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>"
            "${dist_stage}/${dist_name}/Def Box 110.vst3"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/README.md" "${CMAKE_SOURCE_DIR}/LICENSE" "${dist_stage}/${dist_name}/"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_SOURCE_DIR}/licenses" "${dist_stage}/${dist_name}/licenses"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_SOURCE_DIR}/docs/images/panel.png" "${dist_stage}/${dist_name}/docs/images/"
    ${dist_fix_modes}
    # The stage may not exist when the build starts (fresh clone), so only the archive step runs inside it.
    COMMAND "${CMAKE_COMMAND}" -E chdir "${dist_stage}" "${CMAKE_COMMAND}" -E tar ${dist_tar_args} "${dist_name}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${dist_stage}/${dist_archive}" "${dist_dir}/"
    VERBATIM COMMAND_EXPAND_LISTS)
add_dependencies(dist DefBox110_Standalone DefBox110_VST3)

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
