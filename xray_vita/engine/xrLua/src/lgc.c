/*
** $Id: lgc.c,v 2.36 2005/08/24 17:06:36 roberto Exp $
** Garbage Collector
** See Copyright Notice in lua.h
*/

#include <string.h>

#define lgc_c
#define LUA_CORE

#include "lua.h"

#include "ldebug.h"
#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lmem.h"
#include "lobject.h"
/* XR_PORT: the Vita's cores do not fetch ahead by themselves (see xr_prefetch in xrCore.h) */
#if defined(XR_PORT) && defined(__GNUC__) && !defined(XR_NO_PREFETCH)
#define xr_pf(p)	__builtin_prefetch((const void *)(p))
#else
#define xr_pf(p)	((void)0)
#endif
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
#include "ltm.h"


#define GCSTEPSIZE	1024u
#define GCSWEEPMAX	40
#define GCSWEEPCOST	10
#define GCFINALIZECOST	100


#define maskmarks \
	cast(lu_byte, ~(bitmask(BLACKBIT)|WHITEBITS))

#define makewhite(g,x)	\
   ((x)->gch.marked = ((x)->gch.marked & maskmarks) | luaC_white(g))

#define white2gray(x)	reset2bits((x)->gch.marked, WHITE0BIT, WHITE1BIT)
#define black2gray(x)	resetbit((x)->gch.marked, BLACKBIT)

#define stringmark(s)	reset2bits((s)->tsv.marked, WHITE0BIT, WHITE1BIT)


#define isfinalized(u)		testbit((u)->marked, FINALIZEDBIT)
#define markfinalized(u)	l_setbit((u)->marked, FINALIZEDBIT)


#define KEYWEAK         bitmask(KEYWEAKBIT)
#define VALUEWEAK       bitmask(VALUEWEAKBIT)



#define markvalue(g,o) { checkconsistency(o); \
  if (iscollectable(o) && iswhite(gcvalue(o))) reallymarkobject(g,gcvalue(o)); }

#define markobject(g,t) { if (iswhite(obj2gco(t))) \
		reallymarkobject(g, obj2gco(t)); }


#define setthreshold(g)  (g->GCthreshold = (g->estimate/100) * g->gcpause)


static void removeentry (Node *n) {
  lua_assert(ttisnil(gval(n)));
  if (iscollectable(gkey(n)))
    setttype(gkey(n), LUA_TDEADKEY);  /* dead key; remove it */
}


static void reallymarkobject (global_State *g, GCObject *o) {
  lua_assert(iswhite(o) && !isdead(g, o));
  white2gray(o);
  switch (o->gch.tt) {
    case LUA_TSTRING: {
      return;
    }
    case LUA_TUSERDATA: {
      Table *mt = gco2u(o)->metatable;
      gray2black(o);  /* udata are never gray */
      if (mt) markobject(g, mt);
      markobject(g, gco2u(o)->env);
      return;
    }
    case LUA_TUPVAL: {
      UpVal *uv = gco2uv(o);
      markvalue(g, uv->v);
      if (uv->v == &uv->u.value)  /* closed? */
        gray2black(o);  /* open upvalues are never black */
      return;
    }
    case LUA_TFUNCTION: {
      gco2cl(o)->c.gclist = g->gray;
      g->gray = o;
      break;
    }
    case LUA_TTABLE: {
      gco2h(o)->gclist = g->gray;
      g->gray = o;
      break;
    }
    case LUA_TTHREAD: {
      gco2th(o)->gclist = g->gray;
      g->gray = o;
      break;
    }
    case LUA_TPROTO: {
      gco2p(o)->gclist = g->gray;
      g->gray = o;
      break;
    }
    default: lua_assert(0);
  }
}


#ifdef XR_PORT
/*
** The end of marking used to look through all userdata at once for dead ones with a finalizer (100000 in the game, 100 ms
** on the Vita). Now the sweep finds them, a few at a time, and puts them into `tmudata' instead of freeing them. Until
** then their metatable and environment must live: marking keeps these for every userdata, in small steps as well.
*/
int xr_gc_split = 2;	/* 0: the old way. 1: only what is said above. 2: the following as well */
/*
** Two more things made the end of marking long (13 to 15 ms on the Vita, half of it these marks). Tables that were written to
** since they were marked are gone through again there: now most of that is done before, in steps, twice, and the end only has
** those written to since. And the registry has 32768 places here, one of which changes in nearly every frame: a large table
** stays marked, and what is put into it is marked at once. So its array can also be marked in portions (xr_partstep).
*/
int xr_gc_big = 1024;	/* places */
#define XR_AGAIN	2
#define XR_WALK	40

void luaC_xrkeep (lua_State *L, GCObject *o) {
  reallymarkobject(G(L), o);
}

static l_mem xr_walkudata (global_State *g) {
  GCObject *o = g->xr_walk;
  int n;
  for (n = 0; o && n < XR_WALK; n++, o = o->gch.next) {
    if (iswhite(o) && !isfinalized(gco2u(o))) {
      if (gco2u(o)->metatable) markobject(g, gco2u(o)->metatable);
      markobject(g, gco2u(o)->env);
    }
  }
  g->xr_walk = o;
  return n * GCSWEEPCOST;
}

/* a dead userdata that still has to be finalized? */
#define xr_pending(g,o)	((o)->gch.tt == LUA_TUSERDATA && !isfinalized(gco2u(o)) && \
	gfasttm(g, gco2u(o)->metatable, TM_GC) != NULL)
#define XRKEYBIT	7	/* dead, but stays a key of a weak table until finalized: scripts can still reach it there, so it is marked */
#endif

static void marktmu (global_State *g) {
  GCObject *u = g->tmudata;
  if (u) {
    do {
      u = u->gch.next;
      makewhite(g, u);  /* may be marked, if left from previous GC */
      reallymarkobject(g, u);
    } while (u != g->tmudata);
  }
}


/* move `dead' udata that need finalization to list `tmudata' */
size_t luaC_separateudata (lua_State *L, int all) {
  global_State *g = G(L);
  size_t deadmem = 0;
  GCObject **p = &g->mainthread->next;
  GCObject *curr;
  while ((curr = *p) != NULL) {
    if (!(iswhite(curr) || all) || isfinalized(gco2u(curr)))
      p = &curr->gch.next;  /* don't bother with them */
    else if (fasttm(L, gco2u(curr)->metatable, TM_GC) == NULL) {
      markfinalized(gco2u(curr));  /* don't need finalization */
      p = &curr->gch.next;
    }
    else {  /* must call its gc method */
      deadmem += sizeudata(gco2u(curr));
      markfinalized(gco2u(curr));
      *p = curr->gch.next;
      /* link `curr' at the end of `tmudata' list */
      if (g->tmudata == NULL)  /* list is empty? */
        g->tmudata = curr->gch.next = curr;  /* creates a circular list */
      else {
        curr->gch.next = g->tmudata->gch.next;
        g->tmudata->gch.next = curr;
        g->tmudata = curr;
      }
    }
  }
  return deadmem;
}


#ifdef XR_PORT
#define traversetable(g,h)	xr_traversetable(g,h,1)
static int xr_traversetable (global_State *g, Table *h, int with_array) {
#else
static int traversetable (global_State *g, Table *h) {
#endif
  int i;
  int weakkey = 0;
  int weakvalue = 0;
  const TValue *mode;
  if (h->metatable)
    markobject(g, h->metatable);
  mode = gfasttm(g, h->metatable, TM_MODE);
  if (mode && ttisstring(mode)) {  /* is there a weak mode? */
    weakkey = (strchr(svalue(mode), 'k') != NULL);
    weakvalue = (strchr(svalue(mode), 'v') != NULL);
    if (weakkey || weakvalue) {  /* is really weak? */
      h->marked &= ~(KEYWEAK | VALUEWEAK);  /* clear bits */
      h->marked |= cast(lu_byte, (weakkey << KEYWEAKBIT) |
                                 (weakvalue << VALUEWEAKBIT));
      h->gclist = g->weak;  /* must be cleared after GC, ... */
      g->weak = obj2gco(h);  /* ... so put in the appropriate list */
    }
  }
  if (weakkey && weakvalue) return 1;
#ifdef XR_PORT
  if (!weakvalue && with_array) {
#else
  if (!weakvalue) {
#endif
    i = h->sizearray;
    while (i--) {
      if (i >= 4) {  /* XR_PORT: the entries ahead, and what the next ones point to */
        xr_pf(&h->array[i-4]);
        if (iscollectable(&h->array[i-2])) xr_pf(h->array[i-2].value.gc);
      }
      markvalue(g, &h->array[i]);
    }
  }
  i = sizenode(h);
  while (i--) {
    Node *n = gnode(h, i);
    if (i >= 2) {  /* XR_PORT */
      Node *a = gnode(h, i-2);
      xr_pf(a);
      if (iscollectable(gval(a))) xr_pf(gval(a)->value.gc);
    }
    lua_assert(ttype(gkey(n)) != LUA_TDEADKEY || ttisnil(gval(n)));
    if (ttisnil(gval(n)))
      removeentry(n);  /* remove empty entries */
    else {
      lua_assert(!ttisnil(gkey(n)));
      if (!weakkey) markvalue(g, gkey(n));
      if (!weakvalue) markvalue(g, gval(n));
    }
  }
  return weakkey || weakvalue;
}


/*
** All marks are conditional because a GC may happen while the
** prototype is still being created
*/
static void traverseproto (global_State *g, Proto *f) {
  int i;
  if (f->source) stringmark(f->source);
  for (i=0; i<f->sizek; i++)  /* mark literals */
    markvalue(g, &f->k[i]);
  for (i=0; i<f->sizeupvalues; i++) {  /* mark upvalue names */
    if (f->upvalues[i])
      stringmark(f->upvalues[i]);
  }
  for (i=0; i<f->sizep; i++) {  /* mark nested protos */
    if (f->p[i])
      markobject(g, f->p[i]);
  }
  for (i=0; i<f->sizelocvars; i++) {  /* mark local-variable names */
    if (f->locvars[i].varname)
      stringmark(f->locvars[i].varname);
  }
}



static void traverseclosure (global_State *g, Closure *cl) {
  markobject(g, cl->c.env);
  if (cl->c.isC) {
    int i;
    for (i=0; i<cl->c.nupvalues; i++)  /* mark its upvalues */
      markvalue(g, &cl->c.upvalue[i]);
  }
  else {
    int i;
    lua_assert(cl->l.nupvalues == cl->l.p->nups);
    markobject(g, cl->l.p);
    for (i=0; i<cl->l.nupvalues; i++)  /* mark its upvalues */
      markobject(g, cl->l.upvals[i]);
  }
}


static void checkstacksizes (lua_State *L, StkId max) {
  int ci_used = cast(int, L->ci - L->base_ci);  /* number of `ci' in use */
  int s_used = cast(int, max - L->stack);  /* part of stack in use */
  if (L->size_ci > LUAI_MAXCALLS)  /* handling overflow? */
    return;  /* do not touch the stacks */
  if (4*ci_used < L->size_ci && 2*BASIC_CI_SIZE < L->size_ci)
    luaD_reallocCI(L, L->size_ci/2);  /* still big enough... */
  condhardstacktests(luaD_reallocCI(L, ci_used + 1));
  if (4*s_used < L->stacksize &&
      2*(BASIC_STACK_SIZE+EXTRA_STACK) < L->stacksize)
    luaD_reallocstack(L, L->stacksize/2);  /* still big enough... */
  condhardstacktests(luaD_reallocstack(L, s_used));
}


static void traversestack (global_State *g, lua_State *l) {
  StkId o, lim;
  CallInfo *ci;
  markvalue(g, gt(l));
  lim = l->top;
  for (ci = l->base_ci; ci <= l->ci; ci++) {
    lua_assert(ci->top <= l->stack_last);
    if (lim < ci->top) lim = ci->top;
  }
  for (o = l->stack; o < l->top; o++)
    markvalue(g, o);
  for (; o <= lim; o++)
    setnilvalue(o);
  checkstacksizes(l, lim);
}


/*
** traverse one gray object, turning it to black.
** Returns `quantity' traversed.
*/
static l_mem propagatemark (global_State *g) {
  GCObject *o = g->gray;
  lua_assert(isgray(o));
  gray2black(o);
  switch (o->gch.tt) {
    case LUA_TTABLE: {
      Table *h = gco2h(o);
      g->gray = h->gclist;
      if (traversetable(g, h))  /* table is weak? */
        black2gray(o);  /* keep it gray */
      return sizeof(Table) + sizeof(TValue) * h->sizearray +
                             sizeof(Node) * sizenode(h);
    }
    case LUA_TFUNCTION: {
      Closure *cl = gco2cl(o);
      g->gray = cl->c.gclist;
      traverseclosure(g, cl);
      return (cl->c.isC) ? sizeCclosure(cl->c.nupvalues) :
                           sizeLclosure(cl->l.nupvalues);
    }
    case LUA_TTHREAD: {
      lua_State *th = gco2th(o);
      g->gray = th->gclist;
      th->gclist = g->grayagain;
      g->grayagain = o;
      black2gray(o);
      traversestack(g, th);
      return sizeof(lua_State) + sizeof(TValue) * th->stacksize +
                                 sizeof(CallInfo) * th->size_ci;
    }
    case LUA_TPROTO: {
      Proto *p = gco2p(o);
      g->gray = p->gclist;
      traverseproto(g, p);
      return sizeof(Proto) + sizeof(Instruction) * p->sizecode +
                             sizeof(Proto *) * p->sizep +
                             sizeof(TValue) * p->sizek + 
                             sizeof(int) * p->sizelineinfo +
                             sizeof(LocVar) * p->sizelocvars +
                             sizeof(TString *) * p->sizeupvalues;
    }
    default: lua_assert(0); return 0;
  }
}


#ifdef XR_PORT
/* The next gray object is a large table: mark all but its array and begin with that. 0 if it is something else */
static int xr_partbegin (global_State *g) {
  GCObject *o = g->gray;
  Table *h;
  if (xr_gc_split < 2 || o->gch.tt != LUA_TTABLE) return 0;
  h = gco2h(o);
  if (h->sizearray < xr_gc_big || (h->metatable && gfasttm(g, h->metatable, TM_MODE))) return 0;
  gray2black(o);
  g->gray = h->gclist;
  xr_traversetable(g, h, 0);
  g->xr_part = h;
  g->xr_part_array = h->array; g->xr_part_node = h->node;
  g->xr_part_size = g->xr_part_left = h->sizearray;
  return 1;
}

static l_mem xr_partstep (global_State *g) {
  Table *h = g->xr_part;
  int i, end;
  if (!isblack(obj2gco(h))) {  /* it got a new metatable: now among those to be gone through again */
    g->xr_part = NULL;
    return GCSWEEPCOST;
  }
  if (h->array != g->xr_part_array || h->node != g->xr_part_node || h->sizearray != g->xr_part_size) {
    g->xr_part = NULL;  /* it has grown, and entries may have moved between its parts: all at once */
    if (traversetable(g, h)) black2gray(obj2gco(h));  /* weak by now */
    return sizeof(TValue) * h->sizearray + sizeof(Node) * sizenode(h);
  }
  i = g->xr_part_left;
  end = i > xr_gc_big ? i - xr_gc_big : 0;
  while (i-- > end) {
    if (i >= 4) {
      xr_pf(&h->array[i-4]);
      if (iscollectable(&h->array[i-2])) xr_pf(h->array[i-2].value.gc);
    }
    markvalue(g, &h->array[i]);
  }
  g->xr_part_left = end;
  if (end == 0) g->xr_part = NULL;
  return sizeof(TValue) * xr_gc_big;
}
#endif


static void propagateall (global_State *g) {
  while (g->gray) propagatemark(g);
}


/*
** The next function tells whether a key or value can be cleared from
** a weak table. Non-collectable objects are never removed from weak
** tables. Strings behave as `values', so are never removed too. for
** other objects: if really collected, cannot keep them; for userdata
** being finalized, keep them in keys, but not in values
*/
#ifdef XR_PORT
static int iscleared (global_State *g, const TValue *o, int iskey) {
#else
static int iscleared (const TValue *o, int iskey) {
#endif
  if (!iscollectable(o)) return 0;
  if (ttisstring(o)) {
    stringmark(rawtsvalue(o));  /* strings are `values', so are never weak */
    return 0;
  }
#ifdef XR_PORT
  if (iskey && iswhite(gcvalue(o)) && xr_pending(g, gcvalue(o))) {
    white2gray(gcvalue(o));
    gray2black(gcvalue(o));
    l_setbit(gcvalue(o)->gch.marked, XRKEYBIT);
    return 0;
  }
#endif
#ifdef XR_PORT
  if (!iskey && ttisuserdata(o) && testbit(gcvalue(o)->gch.marked, XRKEYBIT)) return 1;
#endif
  return iswhite(gcvalue(o)) ||
    (ttisuserdata(o) && (!iskey && isfinalized(uvalue(o))));
}


/*
** clear collected entries from weaktables
*/
#ifdef XR_PORT
#define iscleared(o,k)	iscleared(g,o,k)
static void cleartable (global_State *g, GCObject *l) {
#else
static void cleartable (GCObject *l) {
#endif
  while (l) {
    Table *h = gco2h(l);
    int i = h->sizearray;
    lua_assert(testbit(h->marked, VALUEWEAKBIT) ||
               testbit(h->marked, KEYWEAKBIT));
    if (testbit(h->marked, VALUEWEAKBIT)) {
      while (i--) {
        TValue *o = &h->array[i];
#ifdef XR_PORT
        if (i >= 8) {
          xr_pf(o-8);
          if (iscollectable(o-4)) xr_pf((o-4)->value.gc);
        }
#endif
        if (iscleared(o, 0))  /* value was collected? */
          setnilvalue(o);  /* remove value */
      }
    }
    i = sizenode(h);
    while (i--) {
      Node *n = gnode(h, i);
#ifdef XR_PORT
      if (i >= 4) {
        Node *a = gnode(h, i-2);
        xr_pf(gnode(h, i-4));
        if (iscollectable(gval(a))) xr_pf(gval(a)->value.gc);
        if (iscollectable(gkey(a))) xr_pf(gkey(a)->value.gc);
      }
#endif
      if (!ttisnil(gval(n)) &&  /* non-empty entry? */
          (iscleared(key2tval(n), 1) || iscleared(gval(n), 0))) {
        setnilvalue(gval(n));  /* remove value ... */
        removeentry(n);  /* remove entry from table */
      }
    }
    l = h->gclist;
  }
}


static void freeobj (lua_State *L, GCObject *o) {
  switch (o->gch.tt) {
    case LUA_TPROTO: luaF_freeproto(L, gco2p(o)); break;
    case LUA_TFUNCTION: luaF_freeclosure(L, gco2cl(o)); break;
    case LUA_TUPVAL: luaF_freeupval(L, gco2uv(o)); break;
    case LUA_TTABLE: luaH_free(L, gco2h(o)); break;
    case LUA_TTHREAD: {
      lua_assert(gco2th(o) != L && gco2th(o) != G(L)->mainthread);
      luaE_freethread(L, gco2th(o));
      break;
    }
    case LUA_TSTRING: {
      G(L)->strt.nuse--;
      luaM_freemem(L, o, sizestring(gco2ts(o)));
      break;
    }
    case LUA_TUSERDATA: {
      luaM_freemem(L, o, sizeudata(gco2u(o)));
      break;
    }
    default: lua_assert(0);
  }
}



#define sweepwholelist(L,p)	sweeplist(L,p,MAX_LUMEM)


static GCObject **sweeplist (lua_State *L, GCObject **p, lu_mem count) {
  GCObject *curr;
  global_State *g = G(L);
  int deadmask = otherwhite(g);
#ifdef XR_PORT
  int finalize = g->xr_split && !(g->currentwhite & bitmask(SFIXEDBIT));  /* not while closing */
#endif
  while ((curr = *p) != NULL && count-- > 0) {
    xr_pf(curr->gch.next);  /* XR_PORT: the next object, while this one is looked at */
    if (curr->gch.tt == LUA_TTHREAD)  /* sweep open upvalues of each thread */
      sweepwholelist(L, &gco2th(curr)->openupval);
#ifdef XR_PORT
    if (finalize && curr->gch.tt == LUA_TUSERDATA && (testbit(curr->gch.marked, XRKEYBIT) ||
        (!((curr->gch.marked ^ WHITEBITS) & deadmask) && xr_pending(g, curr)))) {  /* dead, but its finalizer comes first: to the end of `tmudata' */
      *p = curr->gch.next;
      markfinalized(gco2u(curr));
      resetbit(curr->gch.marked, XRKEYBIT);
      makewhite(g, curr);
      g->estimate -= sizeudata(gco2u(curr));
      if (g->tmudata == NULL)
        g->tmudata = curr->gch.next = curr;
      else {
        curr->gch.next = g->tmudata->gch.next;
        g->tmudata->gch.next = curr;
        g->tmudata = curr;
      }
    }
    else
#endif
    if ((curr->gch.marked ^ WHITEBITS) & deadmask) {  /* not dead? */
      lua_assert(!isdead(g, curr) || testbit(curr->gch.marked, FIXEDBIT));
      makewhite(g, curr);  /* make it white (for next cycle) */
      p = &curr->gch.next;
    }
    else {  /* must erase `curr' */
      lua_assert(isdead(g, curr) || deadmask == bitmask(SFIXEDBIT));
      *p = curr->gch.next;
      if (curr == g->rootgc)  /* is the first element of the list? */
        g->rootgc = curr->gch.next;  /* adjust first */
      freeobj(L, curr);
    }
  }
  return p;
}


static void checkSizes (lua_State *L) {
  global_State *g = G(L);
  /* check size of string hash */
  if (g->strt.nuse < cast(lu_int32, g->strt.size/4) &&
      g->strt.size > MINSTRTABSIZE*2)
    luaS_resize(L, g->strt.size/2);  /* table is too big */
  /* check size of buffer */
  if (luaZ_sizebuffer(&g->buff) > LUA_MINBUFFER*2) {  /* buffer too big? */
    size_t newsize = luaZ_sizebuffer(&g->buff) / 2;
    luaZ_resizebuffer(L, &g->buff, newsize);
  }
}


static void GCTM (lua_State *L) {
  global_State *g = G(L);
  GCObject *o = g->tmudata->gch.next;  /* get first element */
  Udata *udata = rawgco2u(o);
  const TValue *tm;
  /* remove udata from `tmudata' */
  if (o == g->tmudata)  /* last element? */
    g->tmudata = NULL;
  else
    g->tmudata->gch.next = udata->uv.next;
  udata->uv.next = g->mainthread->next;  /* return it to `root' list */
  g->mainthread->next = o;
  makewhite(g, o);
  tm = fasttm(L, udata->uv.metatable, TM_GC);
  if (tm != NULL) {
    lu_byte oldah = L->allowhook;
    lu_mem oldt = g->GCthreshold;
    L->allowhook = 0;  /* stop debug hooks during GC tag method */
    g->GCthreshold = 2*g->totalbytes;  /* avoid GC steps */
    setobj2s(L, L->top, tm);
    setuvalue(L, L->top+1, udata);
    L->top += 2;
    luaD_call(L, L->top - 2, 0);
    L->allowhook = oldah;  /* restore hooks */
    g->GCthreshold = oldt;  /* restore threshold */
  }
}


/*
** Call all GC tag methods
*/
void luaC_callGCTM (lua_State *L) {
  while (G(L)->tmudata)
    GCTM(L);
}


void luaC_freeall (lua_State *L) {
  global_State *g = G(L);
  int i;
  g->currentwhite = WHITEBITS | bitmask(SFIXEDBIT);  /* mask to collect all elements */
  sweepwholelist(L, &g->rootgc);
  for (i = 0; i < g->strt.size; i++)  /* free all string lists */
    sweepwholelist(L, &g->strt.hash[i]);
}


static void markmt (global_State *g) {
  int i;
  for (i=0; i<NUM_TAGS; i++)
    if (g->mt[i]) markobject(g, g->mt[i]);
}


/* mark root set */
static void markroot (lua_State *L) {
  global_State *g = G(L);
  g->gray = NULL;
  g->grayagain = NULL;
  g->weak = NULL;
  markobject(g, g->mainthread);
  /* make global table be traversed before main stack */
  markvalue(g, gt(g->mainthread));
  markvalue(g, registry(L));
  markmt(g);
#ifdef XR_PORT
  g->xr_split = xr_gc_split;
  g->xr_walk = xr_gc_split ? g->mainthread->next : NULL;
  g->xr_again = xr_gc_split > 1 ? XR_AGAIN : 0;
  g->xr_part = NULL;
#endif
  g->gcstate = GCSpropagate;
}


static void remarkupvals (global_State *g) {
  UpVal *uv;
  for (uv = g->uvhead.u.l.next; uv != &g->uvhead; uv = uv->u.l.next) {
    lua_assert(uv->u.l.next->u.l.prev == uv && uv->u.l.prev->u.l.next == uv);
    if (isgray(obj2gco(uv)))
      markvalue(g, uv->v);
  }
}


#ifdef XR_PORT	/* for the profile log: the longest single piece of cleaning, by kind */
extern unsigned long long xr_lua_clock(void);
int xr_gc_watch;	/* time each piece; set by "profile" */
unsigned long long xr_gc_longest[6];	/* by gcstate; 5: all pieces of one luaC_step */
unsigned long long xr_gc_atomic[4];	/* of the longest end of marking: marks left, userdata to finalize, marks for them, weak tables */
#endif
static void atomic (lua_State *L) {
#ifdef XR_PORT
  unsigned long long t0 = xr_lua_clock(), t1, t2, t3, t4;
#endif
  global_State *g = G(L);
  size_t udsize;  /* total size of userdata to be finalized */
  /* remark occasional upvalues of (maybe) dead threads */
  remarkupvals(g);
  /* traverse objects cautch by write barrier and by 'remarkupvals' */
  propagateall(g);
  /* remark weak tables */
  g->gray = g->weak;
  g->weak = NULL;
  lua_assert(!iswhite(obj2gco(g->mainthread)));
  markobject(g, L);  /* mark running thread */
  markmt(g);  /* mark basic metatables (again) */
  propagateall(g);
  /* remark gray again */
  g->gray = g->grayagain;
  g->grayagain = NULL;
  propagateall(g);
#ifdef XR_PORT
  t1 = xr_lua_clock();
#endif
#ifdef XR_PORT
  if (g->xr_split) udsize = 0;  /* the sweep finds them */
  else
#endif
  udsize = luaC_separateudata(L, 0);  /* separate userdata to be finalized */
#ifdef XR_PORT
  t2 = xr_lua_clock();
#endif
  marktmu(g);  /* mark `preserved' userdata */
  propagateall(g);  /* remark, to propagate `preserveness' */
#ifdef XR_PORT
  t3 = xr_lua_clock();
#endif
#ifdef XR_PORT
  cleartable(g, g->weak);
#else
  cleartable(g->weak);  /* remove collected objects from weak tables */
#endif
#ifdef XR_PORT
  t4 = xr_lua_clock();
  if (t4 - t0 > xr_gc_atomic[0] + xr_gc_atomic[1] + xr_gc_atomic[2] + xr_gc_atomic[3]) {
    xr_gc_atomic[0] = t1 - t0; xr_gc_atomic[1] = t2 - t1; xr_gc_atomic[2] = t3 - t2; xr_gc_atomic[3] = t4 - t3; }
#endif
  /* flip current white */
  g->currentwhite = cast(lu_byte, otherwhite(g));
  g->sweepstrgc = 0;
  g->sweepgc = &g->rootgc;
  g->gcstate = GCSsweepstring;
  g->estimate = g->totalbytes - udsize;  /* first estimate */
}


static l_mem singlestep (lua_State *L) {
  global_State *g = G(L);
  /*lua_checkmemory(L);*/
  switch (g->gcstate) {
    case GCSpause: {
      markroot(L);  /* start a new collection */
      return 0;
    }
    case GCSpropagate: {
#ifdef XR_PORT
      if (g->xr_part || (g->gray && xr_partbegin(g)))
        return xr_partstep(g);
#endif
      if (g->gray)
        return propagatemark(g);
#ifdef XR_PORT
      else if (g->xr_walk)
        return xr_walkudata(g);
      else if (g->xr_again && g->grayagain) {
        g->xr_again--;
        g->gray = g->grayagain;
        g->grayagain = NULL;
        return GCSWEEPCOST;
      }
#endif
      else {  /* no more `gray' objects */
        atomic(L);  /* finish mark phase */
        return 0;
      }
    }
    case GCSsweepstring: {
      lu_mem old = g->totalbytes;
      sweepwholelist(L, &g->strt.hash[g->sweepstrgc++]);
      if (g->sweepstrgc >= g->strt.size)  /* nothing more to sweep? */
        g->gcstate = GCSsweep;  /* end sweep-string phase */
      lua_assert(old >= g->totalbytes);
      g->estimate -= old - g->totalbytes;
      return GCSWEEPCOST;
    }
    case GCSsweep: {
      lu_mem old = g->totalbytes;
      g->sweepgc = sweeplist(L, g->sweepgc, GCSWEEPMAX);
      if (*g->sweepgc == NULL) {  /* nothing more to sweep? */
        checkSizes(L);
        g->gcstate = GCSfinalize;  /* end sweep phase */
      }
      lua_assert(old >= g->totalbytes);
      g->estimate -= old - g->totalbytes;
      return GCSWEEPMAX*GCSWEEPCOST;
    }
    case GCSfinalize: {
      if (g->tmudata) {
        GCTM(L);
        return GCFINALIZECOST;
      }
      else {
        g->gcstate = GCSpause;  /* end collection */
        g->gcdept = 0;
        return 0;
      }
    }
    default: lua_assert(0); return 0;
  }
}


#ifdef XR_PORT	/* for the profile log: how long the cleaning takes, how much memory there is and how many rounds it made */
extern unsigned long long xr_lua_clock(void);
unsigned long long xr_gc_ticks;
unsigned xr_gc_steps, xr_gc_rounds, xr_gc_bytes;
static void xr_step (lua_State *L);
void luaC_step (lua_State *L) {
  unsigned long long t = xr_lua_clock();
  xr_step(L);
  t = xr_lua_clock() - t;
  xr_gc_ticks += t;
  if (t > xr_gc_longest[5]) xr_gc_longest[5] = t;
  xr_gc_steps++;
  xr_gc_bytes = G(L)->totalbytes;
  if (G(L)->gcstate == GCSpause) xr_gc_rounds++;
}
extern int xr_gc_aside;  /* lapi.c */
static void xr_step (lua_State *L) {
#else
void luaC_step (lua_State *L) {
#endif
  global_State *g = G(L);
  l_mem lim = (GCSTEPSIZE/100) * g->gcstepmul;
  if (lim == 0)
    lim = (MAX_LUMEM-1)/2;  /* no limit */
  g->gcdept += g->totalbytes - g->GCthreshold;
  do {
#ifdef XR_PORT
    if (!xr_gc_watch) lim -= singlestep(L);
    else { int state = g->gcstate; unsigned long long t = xr_lua_clock();
    lim -= singlestep(L);
    t = xr_lua_clock() - t; if (t > xr_gc_longest[state]) xr_gc_longest[state] = t; }
#else
    lim -= singlestep(L);
#endif
    if (g->gcstate == GCSpause)
      break;
#ifdef XR_PORT
    if (xr_gc_aside && g->gcstate == GCSfinalize && g->tmudata) break;
#endif
  } while (lim > 0);
  if (g->gcstate != GCSpause) {
    if (g->gcdept < GCSTEPSIZE)
      g->GCthreshold = g->totalbytes + GCSTEPSIZE;  /* - lim/g->gcstepmul;*/
    else {
      g->gcdept -= GCSTEPSIZE;
      g->GCthreshold = g->totalbytes;
    }
  }
  else {
    lua_assert(g->totalbytes >= g->estimate);
    setthreshold(g);
  }
}


void luaC_fullgc (lua_State *L) {
  global_State *g = G(L);
  if (g->gcstate <= GCSpropagate) {
    /* reset sweep marks to sweep all elements (returning them to white) */
    g->sweepstrgc = 0;
    g->sweepgc = &g->rootgc;
    /* reset other collector lists */
    g->gray = NULL;
    g->grayagain = NULL;
    g->weak = NULL;
    g->gcstate = GCSsweepstring;
  }
  lua_assert(g->gcstate != GCSpause && g->gcstate != GCSpropagate);
  /* finish any pending sweep phase */
  while (g->gcstate != GCSfinalize) {
    lua_assert(g->gcstate == GCSsweepstring || g->gcstate == GCSsweep);
    singlestep(L);
  }
  markroot(L);
  while (g->gcstate != GCSpause) {
    singlestep(L);
  }
  setthreshold(g);
}


void luaC_barrierf (lua_State *L, GCObject *o, GCObject *v) {
  global_State *g = G(L);
  lua_assert(isblack(o) && iswhite(v) && !isdead(g, v) && !isdead(g, o));
  lua_assert(g->gcstate != GCSfinalize && g->gcstate != GCSpause);
  lua_assert(ttype(&o->gch) != LUA_TTABLE);
  /* must keep invariant? */
  if (g->gcstate == GCSpropagate)
    reallymarkobject(g, v);  /* restore invariant */
  else  /* don't mind */
    makewhite(g, o);  /* mark as white just to avoid other barriers */
}


void luaC_barrierback (lua_State *L, Table *t) {
  global_State *g = G(L);
  GCObject *o = obj2gco(t);
  lua_assert(isblack(o) && !isdead(g, o));
  lua_assert(g->gcstate != GCSfinalize && g->gcstate != GCSpause);
  black2gray(o);  /* make table gray (again) */
  t->gclist = g->grayagain;
  g->grayagain = o;
}


#ifdef XR_PORT
void luaC_xrbarriert (lua_State *L, Table *t, GCObject *v) {
  global_State *g = G(L);
  if (xr_gc_split > 1 && g->gcstate == GCSpropagate && t->sizearray + sizenode(t) >= xr_gc_big)
    reallymarkobject(g, v);
  else
    luaC_barrierback(L, t);
}
#endif


void luaC_link (lua_State *L, GCObject *o, lu_byte tt) {
  global_State *g = G(L);
  o->gch.next = g->rootgc;
  g->rootgc = o;
  o->gch.marked = luaC_white(g);
  o->gch.tt = tt;
}


void luaC_linkupval (lua_State *L, UpVal *uv) {
  global_State *g = G(L);
  GCObject *o = obj2gco(uv);
  o->gch.next = g->rootgc;  /* link upvalue into `rootgc' list */
  g->rootgc = o;
  if (isgray(o)) { 
    if (g->gcstate == GCSpropagate) {
      gray2black(o);  /* closed upvalues need barrier */
      luaC_barrier(L, uv, uv->v);
    }
    else {  /* sweep phase: sweep it (turning it into white) */
      makewhite(g, o);
      lua_assert(g->gcstate != GCSfinalize && g->gcstate != GCSpause);
    }
  }
}

