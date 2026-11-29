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
