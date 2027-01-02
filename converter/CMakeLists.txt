# xray_converter (Windows): the window for players. cordon_converter: the same and more from the command line.
cmake_minimum_required(VERSION 3.20)
project(cordon_converter CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)  # runs without anything else installed

find_package(Threads REQUIRED)
add_library(converter STATIC
  src/archive.cpp src/collision.cpp src/geometry.cpp src/textures.cpp src/zrp.cpp src/enhanced.cpp
  src/tree.cpp src/world.cpp src/shaders.cpp src/sevenzip.cpp src/download.cpp src/films.cpp src/mods.cpp src/process.cpp src/data.cpp)
target_include_directories(converter PUBLIC include)
target_link_libraries(converter PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
add_executable(cordon_converter src/main.cpp)
target_link_libraries(cordon_converter PRIVATE converter)
if(WIN32)
  target_link_libraries(converter PUBLIC winhttp bcrypt)
  target_compile_definitions(converter PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS _WIN32_WINNT=0x0A00)
  add_executable(xray_converter WIN32 src/window.cpp)
  target_link_libraries(xray_converter PRIVATE converter comctl32 ole32 shell32 user32 gdi32 advapi32)
endif()
if(MSVC)
  target_compile_options(converter PUBLIC /W4 /MP /utf-8)
  target_sources(cordon_converter PRIVATE src/app.manifest)  # long and non-English paths
  target_sources(xray_converter PRIVATE src/app.manifest)
else()
  target_compile_options(converter PUBLIC -Wall -Wextra)
endif()
