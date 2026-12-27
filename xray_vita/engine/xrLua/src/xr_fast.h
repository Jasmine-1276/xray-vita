/* Shortcuts for luabind, with the same results as the way through the Lua API.
   Scripts spend much of their time in luabind's small steps (a field of a script object, the
   type of an engine object, ...), each of which is several API calls. */
#ifndef xr_fast_h
#define xr_fast_h
#include "lua.h"
#include "lauxlib.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { XR_REGISTRY, XR_ENGINE_OBJECTS, XR_SCRIPT_OBJECTS, XR_WEAK };
void **xr_slots (lua_State *L);			/* values of this script state */
int xr_is_object (lua_State *L, int idx);	/* 1 luabind object, -1 unknown: look the long way */
void xr_push_weak (lua_State *L, const void *table, int ref);

/* set by luabind: its __index functions [engine objects, script objects] and the __newindex one of script objects */
extern lua_CFunction xr_read_by[2], xr_write_by;
/* luabind: the registry references of an object's own table and its class's table; returns 1 if the class has properties too */
extern int (*xr_tables_of) (const void *object, int *own, int *of_class);
/* luabind: the own table's reference if writing a field of this object is only a write to that table, else LUA_NOREF */
extern int (*xr_written_to) (const void *object);

/* 1: do everything the long way as well and compare; 2: only the long way */
extern int xr_fast_check;
extern unsigned xr_fast_asked[6], xr_fast_wrong[6];	/* field read, field write, object test, type lookup, weak reference, condition of the pose script (xr_pose.cpp) */
#ifdef __cplusplus
}
#endif
#endif
