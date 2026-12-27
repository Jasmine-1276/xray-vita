# With VITASDK set: libraries, app and VPK. With -DPC_TEST=1: the PC test.
cmake_minimum_required(VERSION 3.16)
if(NOT PC_TEST AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
endif()
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "")
endif()
project(xray_vita C CXX)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_EXTENSIONS ON)

# The engine was written for MSVC 2003, hence -fpermissive. Its maths relies on type
# punning, hence -fno-strict-aliasing. It also calls methods on null pointers and checks "this" in them, reads
# members that operator new zeroed, lets integers wrap and indexes past arrays declared with one element.
set(XR_OPT -O3 CACHE STRING "optimization")
add_library(engine_flags INTERFACE)
target_compile_options(engine_flags INTERFACE -fpermissive -Wno-template-body -fms-extensions -fno-operator-names -fno-strict-aliasing
  -fno-delete-null-pointer-checks -fno-lifetime-dse -fwrapv -fno-aggressive-loop-optimizations -fno-exceptions -w ${XR_OPT})
target_compile_definitions(engine_flags INTERFACE XR_PORT XRCORE_EXPORTS XRCDB_EXPORTS NO_XRNEW M_VISUAL _MT NDEBUG
  LUABIND_NO_ERROR_CHECKING LUABIND_DONT_COPY_STRINGS LUABIND_NO_EXCEPTIONS  # the same in every library
  __cdecl= _cdecl= __stdcall= _stdcall=)
target_include_directories(engine_flags INTERFACE platform/include engine/xrCore engine)
option(XR_PREFETCH "fetch ahead by hand in the engine's loops over memory (xr_prefetch in xrCore.h)" ON)
if(NOT XR_PREFETCH)
  target_compile_definitions(engine_flags INTERFACE XR_NO_PREFETCH)
endif()

file(GLOB XRCORE CONFIGURE_DEPENDS engine/xrCore/*.cpp)
file(GLOB XRCDB CONFIGURE_DEPENDS engine/xrCDB/*.cpp)
if(NOT PC_TEST)
  target_compile_options(engine_flags INTERFACE -mcpu=cortex-a9 -mfpu=neon)
  option(XR_ARM "ARM, not Thumb, instructions" ON)
  if(XR_ARM)
    target_compile_options(engine_flags INTERFACE -marm)
  endif()
endif()
add_library(xrCore STATIC ${XRCORE} platform/src/win32_shim.cpp platform/src/xrcore_port.cpp platform/src/xr_pool.cpp)
target_link_libraries(xrCore PUBLIC engine_flags pthread)
add_library(xrCDB STATIC ${XRCDB})
target_link_libraries(xrCDB PUBLIC xrCore)

include(game.cmake)

set(SHARED app/memory.cpp app/textures.cpp app/level.cpp app/player.cpp)
# The whole game. Its libraries call each other, so they are linked as one group.
add_library(game_glue STATIC app/game_glue.cpp)
target_link_libraries(game_glue PRIVATE engine_flags)
target_include_directories(game_glue PRIVATE engine/xr_3da engine/sdk/loki engine/xrLua/src engine/sdk/luabind engine/sdk)
target_compile_definitions(game_glue PRIVATE ENGINE_BUILD)
add_library(game_lua STATIC app/game_lua.cpp)  # for tests
target_link_libraries(game_lua PRIVATE engine_flags)
target_include_directories(game_lua PRIVATE $<TARGET_PROPERTY:xrGame,INCLUDE_DIRECTORIES>)
target_compile_definitions(game_lua PRIVATE XRGAME_EXPORTS dSINGLE)
set(GAME_LIBRARIES -Wl,--start-group game_glue game_lua xrGame xrRender_R1 xr_3da xrSound xrParticles xrXMLParser xrNetServer xrODE xrLua
  xrCDB xrCore -Wl,--end-group)
if(PC_TEST)
  add_library(game_report STATIC tests/game_report.cpp)
  target_link_libraries(game_report PRIVATE engine_flags)
  target_include_directories(game_report PRIVATE $<TARGET_PROPERTY:xrGame,INCLUDE_DIRECTORIES>)
  target_compile_definitions(game_report PRIVATE XRGAME_EXPORTS dSINGLE)
  add_executable(game_pc tests/game_pc.cpp tests/alloc_track.cpp tests/gl_pc.cpp)
  add_executable(pack_game tools/pack_game.cpp)
  target_link_libraries(pack_game xrCDB xrCore -no-pie)
  target_link_libraries(game_pc game_report ${GAME_LIBRARIES} EGL GL)
  target_compile_options(engine_flags INTERFACE -g1 -fno-pie)
  target_compile_definitions(xrCore PRIVATE PC_TEST=1)
  target_link_options(game_pc PRIVATE -no-pie)
  add_executable(xray_test ${SHARED} tests/pc_test.cpp tests/soft_render.cpp)
  target_link_libraries(xray_test xrCDB xrCore)
  set_source_files_properties(tests/soft_render.cpp PROPERTIES COMPILE_OPTIONS -std=gnu++17)  # for pvrtc2.h
  return()
endif()

include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

# vitaGL and its libraries, built by third_party/build.sh
set(GL "${CMAKE_CURRENT_SOURCE_DIR}/third_party/out")
add_executable(xray_vita ${SHARED} app/renderer_vitagl.cpp app/main.cpp)
target_include_directories(xray_vita PRIVATE ${GL}/include)
target_link_options(xray_vita PRIVATE -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/platform/import_room.ld)
target_link_libraries(xray_vita xrCDB xrCore ${GL}/lib/libvitaGL.a ${GL}/lib/libvitashark.a ${GL}/lib/libSceShaccCgExt.a
  ${GL}/lib/libmathneon.a taihen_stub SceShaccCg_stub SceKernelDmacMgr_stub SceGxm_stub SceDisplay_stub SceCtrl_stub
  ScePower_stub SceCommonDialog_stub SceAppMgr_stub SceSysmodule_stub SceLibKernel_stub SceSysmem_stub
  SceKernelThreadMgr_stub SceKernelModulemgr_stub SceProcessmgr_stub m)

# ATTRIBUTE2=12 asks for extended memory: 365 MiB for the app instead of 256.
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
vita_create_self(eboot.bin xray_vita UNSAFE)
vita_create_vpk(xray_vita.vpk XRAY00001 eboot.bin VERSION 01.00 NAME "X-Ray Vita prototype")

# The game itself. It replaces the prototype on the console: same title.
target_include_directories(xr_3da PRIVATE ${GL}/include)
enable_language(ASM)
add_executable(xray_game app/game_main.cpp app/gameos.cpp app/gameos_calls.S app/spare_memory.cpp)
target_link_libraries(xray_game engine_flags)
target_include_directories(xray_game PRIVATE ${GL}/include)
target_link_options(xray_game PRIVATE -Wl,--wrap=malloc,--wrap=free,--wrap=realloc,--wrap=memalign,--wrap=vgl_malloc,--wrap=vgl_realloc,--wrap=_init_vita_heap,--wrap=abort,--wrap=sceKernelExitProcess,--wrap=sceGxmEndScene -Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/platform/import_room.ld)
target_link_libraries(xray_game ${GAME_LIBRARIES} ${GL}/lib/libvitaGL.a ${GL}/lib/libvitashark.a ${GL}/lib/libSceShaccCgExt.a
  ${GL}/lib/libmathneon.a taihen_stub SceShaccCg_stub SceKernelDmacMgr_stub SceGxm_stub SceDisplay_stub SceCtrl_stub SceTouch_stub SceMotion_stub
  SceAudio_stub ScePower_stub SceCommonDialog_stub_weak SceAppMgr_stub SceSysmodule_stub SceLibKernel_stub SceSysmem_stub
  SceKernelThreadMgr_stub SceKernelModulemgr_stub SceProcessmgr_stub SceRtc_stub SceVideodec_stub_weak m)
vita_create_self(game.bin xray_game UNSAFE)
# Only what is the port's own: the list of folders and the list of shader programs to build while loading (hashes and states, no shaders).
# The game's files, and the shaders made from them, are not in it: xray_converter makes them from the player's copy, for ux0:data/xray/.
set(OWN FILE ${CMAKE_CURRENT_SOURCE_DIR}/sce_sys sce_sys
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/data/fsgame.ltx fsgame.ltx
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/shaders/programs.txt shaders/programs.txt
  FILE ${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY.md licenses/THIRD_PARTY.md)
file(GLOB LICENSES ${GL}/licenses/*)
foreach(ONE ${LICENSES})
  get_filename_component(NAME ${ONE} NAME)
  list(APPEND OWN FILE ${ONE} licenses/${NAME})
endforeach()
option(XR_OWN_SHADERS "for tests, never to be passed on: put the shaders in shaders/ and app/shaders.bin into the VPK" OFF)
if(XR_OWN_SHADERS)
  list(APPEND OWN FILE ${CMAKE_CURRENT_SOURCE_DIR}/shaders shaders FILE ${CMAKE_CURRENT_SOURCE_DIR}/app/shaders.bin shaders.bin)
endif()
vita_create_vpk(xray_game.vpk XRAY00001 game.bin VERSION 00.10 NAME "X-Ray Vita" ${OWN})

# Copies the game data to the console over USB (see README.md)
add_executable(push_data tools/push_data.c)
target_link_libraries(push_data SceLibKernel_stub SceIofilemgr_stub SceProcessmgr_stub)
vita_create_self(push_data.bin push_data UNSAFE)
