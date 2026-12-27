/* The script memory cleaner: dead userdata found while sweeping ("split") against the old way. Random objects whose
   classes, environments and weak tables die with them; built with the address checker and Lua's own checks. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
extern int xr_gc_split, xr_gc_big;
unsigned long long xr_lua_clock(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
extern unsigned long long xr_gc_longest[6];

typedef struct { int id, sum; } Item;
static char state[4000000];            /* 1 made, 2 finalized */
static int made, finalized, bad, held_bad, order[4000000];

static int item_gc(lua_State* l) {
    Item* i = lua_touserdata(l, 1);
    if (i->sum != i->id * 7 + 3) { bad++; return 0; }
    if (state[i->id] != 1) { bad++; return 0; }           /* twice */
    state[i->id] = 2; order[finalized++] = i->id;
    lua_getmetatable(l, 1); lua_getfield(l, -1, "check"); /* the class must still be whole */
    lua_rawgeti(l, -1, 1);
    if (lua_tointeger(l, -1) != 4711) bad++;
    lua_settop(l, 1); lua_getfenv(l, 1); lua_getfield(l, -1, "env");
    if (lua_tointeger(l, -1) != 4712) bad++;
    return 0;
}
static void set_class(lua_State* l) {                     /* a class only this object has */
    lua_newtable(l); lua_pushcfunction(l, item_gc); lua_setfield(l, -2, "__gc");
    lua_newtable(l); lua_pushinteger(l, 4711); lua_rawseti(l, -2, 1); lua_setfield(l, -2, "check");
    lua_setmetatable(l, -2);
}
static void set_env(lua_State* l) { lua_newtable(l); lua_pushinteger(l, 4712); lua_setfield(l, -2, "env"); lua_setfenv(l, -2); }
static int item(lua_State* l) {                           /* item(own class?) */
    const int own = lua_toboolean(l, 1);
    Item* i = lua_newuserdata(l, sizeof(Item));
    i->id = made++; i->sum = i->id * 7 + 3; state[i->id] = 1;
    set_env(l);
    if (own) set_class(l); else { lua_getfield(l, LUA_REGISTRYINDEX, "shared"); lua_setmetatable(l, -2); }
    return 1;
}
static int again(lua_State* l) { lua_settop(l, 1); if (state[((Item*)lua_touserdata(l, 1))->id] == 3) return 1; set_env(l); set_class(l); return 1; }   /* new class and environment */
static int alive(lua_State* l) {                          /* something the script still holds */
    Item* i = lua_touserdata(l, 1);
    if (i->sum != i->id * 7 + 3 || state[i->id] != 1) held_bad++;
    return 0;
}
static int plain(lua_State* l) { lua_newuserdata(l, 24); return 1; }   /* without a finalizer */
static int lose(lua_State* l) {                           /* the class loses its finalizer */
    Item* i = lua_touserdata(l, 1); state[i->id] = 3; made--; made++;
    lua_getmetatable(l, 1); lua_pushnil(l); lua_setfield(l, -2, "__gc"); return 0;
}

/* Dead objects can still be reached as keys of weak tables. Changing them then trips a check of the old way (harmless
   without the checks), so only the new way is tried with that. */
static const char* script =
    "local held, weakk, weakv = {}, setmetatable({}, {__mode='k'}), setmetatable({}, {__mode='v'})\n"
    "local keep, named, co, big = {}, {}, {}, {}\n"
    "local rnd = math.random; math.randomseed(SEED)\n"
    "for n = 1, STEPS do\n"
    "  local k = rnd(1, 400)\n"
    "  local o = item(rnd() < 0.5)\n"
    "  local w = rnd()\n"
    "  if w < 0.2 then held[k] = o elseif w < 0.3 then held[k] = {o, item(true), plain()} elseif w < 0.4 then held[k] = nil end\n"
    "  if rnd() < 0.3 then weakk[o] = {n} end\n"
    "  if rnd() < 0.3 then weakv[k] = o end\n"
    "  if rnd() < 0.1 then local h = held[k]; if type(h) == 'userdata' then again(h) end end\n"
    "  if rnd() < 0.1 then again(item(true)) end\n"
    "  if rnd() < 0.05 then local v = weakv[rnd(1, 400)]; if v then alive(v); held[rnd(1, 400)] = v end end\n"
    "  if SPLIT and rnd() < 0.01 then for q in pairs(weakk) do if rnd() < 0.2 then again(q) end end end\n"
    "  if LOSE and rnd() < 0.02 then local q = item(true); weakk[q] = 1; lose(q) end\n"
    "  if n % 50 == 0 then for _, h in pairs(held) do if type(h) == 'userdata' then alive(h) else alive(h[1]); alive(h[2]) end end end\n"
    "  if rnd() < 0.5 then local t = {n}; keep[rnd(1, 3000)] = t; named['k'..rnd(1, 500)] = {t}; named[{n}] = n end\n"
    "  if rnd() < 0.05 then for q, t in pairs(keep) do if type(t[1]) ~= 'number' then error('lost') end end\n"
    "    for q, t in pairs(named) do if type(q) == 'string' and type(t[1][1]) ~= 'number' or type(q) == 'table' and q[1] ~= t then error('lost') end end\n"
    "    if rnd() < 0.05 then named = {} end end\n"
    "  if n % 7 == 0 then local t = {}; for i = 1, rnd(20, 300) do t[i] = {i} end; big[rnd(1, 8)] = t end\n"
    "  do local t = big[rnd(1, 8)]; if t then local w = rnd(); if w < 0.1 then setmetatable(t, {__mode = rnd() < 0.5 and 'v' or 'k'}) elseif w < 0.2 then setmetatable(t, nil)\n"
    "    elseif w < 0.6 then for i = 1, 5 do t[#t + 1] = {n} end elseif w < 0.8 then t[rnd(1, 300)] = {n} elseif #t > 2 then t[1], t[#t] = t[#t], t[1]; table.remove(t) end\n"
    "    if n % 5 == 0 then for _, q in pairs(t) do if type(q) ~= 'table' or type(q[1]) ~= 'number' then error('lost') end end end end end\n"
    "  if rnd() < 0.1 then local c = coroutine.create(function(a) local b = {a}; while true do b = {coroutine.yield(b), b[1]}; if type(b[1][1]) ~= 'number' then error('lost') end end end); co[rnd(1, 20)] = c; coroutine.resume(c, {n}) end\n"
    "  do local c = co[rnd(1, 20)]; if c then assert(coroutine.resume(c, {n})) end end\n"
    "  if rnd() < FULL then collectgarbage() end\n"
    "  if rnd() < 0.3 then collectgarbage('step', rnd(0, 3)) end\n"
    "end\n"
    "held, co = nil; collectgarbage(); collectgarbage()\n";

/* Large tables that change while they are being marked: entries move between array and hash part, they get another metatable */
static const char* large =
    "local rnd = math.random; math.randomseed(SEED)\n"
    "for n = 1, STEPS / 40 do\n"
    "  local t, size, weak = {}, rnd(100, 900), nil\n"
    "  for i = 1, size do t[i] = {i} end\n"
    "  collectgarbage('restart'); for i = 1, rnd(0, 60) do collectgarbage('step', 0) end\n"
    "  for round = 1, 6 do\n"
    "    local w = rnd()\n"
    "    if w < 0.4 then for i = 1, size do if rnd() < 0.85 then t[i] = nil end end; for i = 1, 40 do t['s'..i] = {i} end\n"
    "    elseif w < 0.6 then for i = 1, size do t[i] = t[i] or {i} end; for i = 1, 100 do t[size + i] = {size + i} end\n"
    "    elseif w < 0.7 then weak = true; setmetatable(t, {__mode = 'v'}); for i = 1, 40 do t['s'..i] = {i} end\n"
    "    elseif w < 0.8 then setmetatable(t, {}) else local a, b = rnd(1, size), rnd(1, size); t[a], t[b] = t[b] and {a}, t[a] and {b} end\n"
    "    for i = 1, rnd(0, 30) do collectgarbage('step', 0) end\n"
    "    for k, v in pairs(t) do local id = type(k) == 'string' and tonumber(k:sub(2)) or k; if type(v) ~= 'table' or v[1] ~= id then error('lost ' .. tostring(k)) end end\n"
    "  end\n"
    "end\n"
    "collectgarbage(); collectgarbage()\n";

static int run(int split, int seed, int steps, double full, int lose_some, int mul) {
    char head[200]; int i, left = 0;
    for (i = 0; i < made; i++) state[i] = 0;
    made = finalized = bad = held_bad = 0; xr_gc_split = split; xr_gc_big = 16;   /* so that the tables here count as large */
    for (i = 0; i < 6; i++) xr_gc_longest[i] = 0;
    lua_State* l = luaL_newstate(); luaL_openlibs(l);
    lua_gc(l, LUA_GCSETSTEPMUL, mul);
    lua_newtable(l); lua_pushcfunction(l, item_gc); lua_setfield(l, -2, "__gc");
    lua_newtable(l); lua_pushinteger(l, 4711); lua_rawseti(l, -2, 1); lua_setfield(l, -2, "check"); lua_setfield(l, LUA_REGISTRYINDEX, "shared");
    lua_register(l, "item", item); lua_register(l, "again", again); lua_register(l, "alive", alive); lua_register(l, "plain", plain); lua_register(l, "lose", lose);
    snprintf(head, sizeof(head), "SEED,STEPS,FULL,LOSE,SPLIT=%d,%d,%g,%s,%s\n", seed, steps, full, lose_some ? "true" : "false", split ? "true" : "false");
    if (luaL_dostring(l, head) || luaL_dostring(l, script) || luaL_dostring(l, large)) { printf("  script error: %s\n", lua_tostring(l, -1)); bad++; }
    for (i = 0; i < made; i++) left += state[i] == 1;     /* nothing is held any more: all must be finalized */
    const int in_script = finalized, kb = lua_gc(l, LUA_GCCOUNT, 0);
    lua_close(l);
    for (i = 0; i < made; i++) if (state[i] == 1) bad++;
    printf("  %s seed %d: %d made, %d finalized, %d left at the end, %d KB, %d wrong, %d held ones lost\n", split == 2 ? "again" : split ? "split" : "old  ", seed, made, in_script, left, kb, bad, held_bad);
    return bad || held_bad || left > 1;                   /* one may still be on the stack */
}

int main(int c, char** v) {
    setvbuf(stdout, 0, _IONBF, 0);
    int s, wrong = 0, seeds = c > 1 ? atoi(v[1]) : 12, steps = c > 2 ? atoi(v[2]) : 20000;
    for (s = 1; s <= seeds; s++) {
        static const int muls[4] = {110, 200, 400, 1000};
        wrong += run(0, s, steps, s % 3 ? 0 : 0.002, s % 2, muls[s % 4]);
        wrong += run(1, s, steps, s % 3 ? 0 : 0.002, s % 2, muls[s % 4]);
        wrong += run(2, s, steps, s % 3 ? 0 : 0.002, s % 2, muls[s % 4]);
    }
    puts(wrong ? "FAILED" : "all good");
    return wrong != 0;
}
