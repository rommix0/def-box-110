cmake_minimum_required(VERSION 3.22)
project(DefBox110 VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static C++ runtime: the app and the plugin run on PCs without the Visual C++ Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Engine: plain C++, no JUCE. The app and plugin targets arrive in a later piece.
file(GLOB ENGINE_SOURCES CONFIGURE_DEPENDS src/engine/*.cpp)
add_library(defbox_engine STATIC ${ENGINE_SOURCES})
target_include_directories(defbox_engine PUBLIC src/engine)

add_executable(engine_tests tests/engine_tests.cpp)
target_link_libraries(engine_tests PRIVATE defbox_engine)
set_target_properties(engine_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
