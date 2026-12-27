# The engine's main part, renderer and game, each as a static library (DLLs in the original).
include(${CMAKE_CURRENT_LIST_DIR}/sources.cmake)

function(engine_library name defines)
  add_library(${name} STATIC ${ARGN})
  target_link_libraries(${name} PUBLIC engine_flags)
  target_compile_definitions(${name} PRIVATE ${defines})
endfunction()

# Lua 5.1 and luabind, from the engine's tree. LuaJIT's compiler for x86 is off.
engine_library(xrLua "LUABIND_BUILDING;COCO_DISABLE" ${xrLua_SOURCES} platform/src/lua_nojit.c engine/xrLua/src/xr_fast.c)
target_include_directories(xrLua PUBLIC engine/xrLua/src engine/sdk/luabind engine/sdk PRIVATE engine/xrLua)

engine_library(xrODE "" ${xrODE_SOURCES})
target_include_directories(xrODE PUBLIC engine/xrODE/include PRIVATE engine/xrODE/ode/src)
target_compile_definitions(xrODE PUBLIC dSINGLE PRIVATE dNODEBUG)
target_compile_options(xrODE PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-include${CMAKE_CURRENT_LIST_DIR}/platform/include/windows.h>)

engine_library(xrNetServer "XR_NETSERVER_EXPORTS" ${xrNetServer_SOURCES} platform/src/net_port.cpp)
target_include_directories(xrNetServer PRIVATE engine/xrNetServer engine/sdk ${CMAKE_CURRENT_LIST_DIR})
engine_library(xrParticles "XR_PARTICLES_EXPORTS" ${xrParticles_SOURCES})
target_include_directories(xrParticles PRIVATE engine/xrParticles)
engine_library(xrXMLParser "XRXMLPARSER_EXPORTS" ${xrXMLParser_SOURCES})
target_include_directories(xrXMLParser PRIVATE engine/xrXMLParser)

engine_library(xrSound "XRSOUND_EXPORTS" ${xrSound_SOURCES} platform/src/sound_port.cpp)
target_include_directories(xrSound PRIVATE engine/xrSound)
target_link_libraries(xrSound PUBLIC vorbisfile vorbis ogg)

set(ENGINE_INCLUDES engine/xr_3da engine/sdk/loki)
engine_library(xr_3da "ENGINE_BUILD" ${xr_3da_SOURCES} engine/xr_3da/xrCPU_Pipe/xrSkin1W.cpp engine/xr_3da/xrCPU_Pipe/xrSkin2W.cpp
  platform/src/d3d9_objects.cpp platform/src/d3d9_gl.cpp platform/src/film_decoder.cpp platform/src/xr_draw_core.cpp platform/src/xr_stream.cpp platform/src/input_port.cpp platform/src/xr_aim.cpp)
target_include_directories(xr_3da PRIVATE ${ENGINE_INCLUDES})
target_link_libraries(xr_3da PUBLIC xrLua)
target_precompile_headers(xr_3da PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_LIST_DIR}/engine/xr_3da/stdafx.h>)

engine_library(xrRender_R1 "RENDER=1;XRRENDER_R1_EXPORTS" ${xrRender_R1_SOURCES} engine/xr_3da/xrRender/r__pieces.cpp engine/xr_3da/xrRender/r__see.cpp engine/xr_3da/xrRender/r__level.cpp engine/xr_3da/xrRender/r__stream.cpp)
target_include_directories(xrRender_R1 PRIVATE engine/xr_3da/xrRender_R1 engine/xr_3da/xrRender ${ENGINE_INCLUDES})
target_link_libraries(xrRender_R1 PUBLIC xrLua)
target_precompile_headers(xrRender_R1 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_LIST_DIR}/engine/xr_3da/xrRender_R1/stdafx.h>)

engine_library(xrGame "XRGAME_EXPORTS" ${xrGame_SOURCES} engine/xr_3da/xrGame/xr_pose.cpp engine/xr_3da/xrGame/xr_wheels.cpp engine/xr_3da/xrGame/xr_dpad.cpp engine/xr_3da/xrGame/xr_aim.cpp engine/xr_3da/xrGame/xr_ahead_models.cpp platform/src/online_none.cpp)
target_include_directories(xrGame PRIVATE engine/xr_3da/xrGame ${ENGINE_INCLUDES})
target_link_libraries(xrGame PUBLIC xrLua xrODE)
target_precompile_headers(xrGame PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_LIST_DIR}/engine/xr_3da/xrGame/StdAfx.h>)
