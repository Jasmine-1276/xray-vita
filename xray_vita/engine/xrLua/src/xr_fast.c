/* see xr_fast.h */
#define LUA_CORE
#include "lua.h"
#include "lobject.h"
#include "lstate.h"
#include "lgc.h"
#include "ltable.h"
#include "xr_fast.h"

lua_CFunction xr_read_by[2], xr_write_by;
int (*xr_tables_of) (const void *object, int *own, int *of_class);
int (*xr_written_to) (const void *object);
int xr_fast_check;
unsigned xr_fast_asked[6], xr_fast_wrong[6];

void **xr_slots (lua_State *L) { return G(L)->xr_slot; }

int xr_is_object (lua_State *L, int idx) {
  const TValue *o;
  const Table *mt;
  if (xr_fast_check == 2) return -1;
  if (idx > 0) { o = L->base + (idx - 1); if (o >= L->top) return -1; }
  else if (idx > LUA_REGISTRYINDEX) o = L->top + idx;
  else return -1;
  if (!ttisuserdata(o)) return -1;
  mt = uvalue(o)->metatable;
  return mt && (mt == G(L)->xr_slot[XR_ENGINE_OBJECTS] || mt == G(L)->xr_slot[XR_SCRIPT_OBJECTS]) ? 1 : -1;
}

void xr_push_weak (lua_State *L, const void *table, int ref) {
  setobj2s(L, L->top, luaH_getnum((Table *)table, ref));
  L->top++;  /* as any C function, the callers have LUA_MINSTACK free */
}
