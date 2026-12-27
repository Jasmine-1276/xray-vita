/* Takes the place of LuaJIT's x86 compiler (ljit*.c): the interpreter runs everything. */
#define ljit_core_c
#define LUA_CORE
#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"
#include "luajit.h"
#include "lobject.h"
#include "lstate.h"
#include "ldo.h"
#include "ljit.h"
#include "ldebug.h"

void luaJIT_initstate(lua_State *L) {
    G(L)->jit_state = NULL;
    G(L)->jit_gateLJ = NULL;
    G(L)->jit_gateJL = NULL;
    G(L)->jit_gateJC = NULL;
}
void luaJIT_freestate(lua_State *L) { (void)L; }
void luaJIT_freeproto(lua_State *L, Proto *pt) { (void)L; (void)pt; }
int luaJIT_currentpc(lua_State *L, Proto *pt, const Instruction *savedpc) {
    (void)L;
    return pcRel(savedpc, pt);
}
int luaJIT_run(lua_State *L, StkId func, int nresults) { /* never reached: prototypes start as JIT_S_OFF */
    (void)func; (void)nresults;
    return luaL_error(L, "there is no JIT compiler");
}
LUA_API int LUA_CC luaJIT_setmode(lua_State *L, int idx, int mode) {
    (void)L; (void)idx; (void)mode;
    return 0;
}

/* The scripts may call jit.on() and jit.off(). */
static int nothing(lua_State *L) { (void)L; return 0; }
static const luaL_Reg jitlib[] = {{"on", nothing}, {"off", nothing}, {"flush", nothing}, {NULL, NULL}};
LUALIB_API int LUA_CC luaopen_jit(lua_State *L) {
    luaL_register(L, LUA_JITLIBNAME, jitlib);
    return 1;
}
