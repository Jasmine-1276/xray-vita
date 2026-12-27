////////////////////////////////////////////////////////////////////////////
//	The conditions that the stalkers' pose script (state_mgr*.script) asks at every update of every
//	stalker, without the interpreter. Each gives what its script gives, from the same fields and
//	the same calls into the engine. One is used only if the script functions it stands for are the ones
//	it was written after (by a sum over their code); whatever is out of the ordinary goes to the script.
//	The second sum is that of the Zone Reclamation Project 1.09 R4, which says the same in other words.
//	In the same way three script functions are replaced at the end of this file.
//	"lua check 1" ... "lua check 0" asks both and counts differences, "lua check 2" asks only the script.
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "script_property_evaluator_wrapper.h"
#include "script_game_object.h"
#include "action_planner.h"
#include "sight_manager_space.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "Level.h"
#include "danger_object.h"
#include "script_binder_object_wrapper.h"

extern "C" {
#include "../../xrLua/src/lobject.h"
#include "../../xrLua/src/lstate.h"
#include "../../xrLua/src/lstring.h"
#include "../../xrLua/src/ltable.h"
#include "../../xrLua/src/lfunc.h"
// a field of a table or of a luabind object; 0: not to be had without side effects
const TValue*	xr_object_field	(lua_State* L, const TValue* t, TString* key);
}

extern ENGINE_API int	xr_light_ai;	// xrSheduler.cpp, console g_light_ai
extern ENGINE_API int	xr_light_more;	// the same, g_light_more: 4 is for what is here
extern "C" { extern int xr_fast_check; }
extern CScriptActionPlanner*	script_action_planner	(CScriptGameObject* obj);

namespace {
u32		asked_of[40][2], animation_asked[2];	// lua check 1
enum {
	f_st, f_target_state, f_weapon, f_movement, f_mental, f_bodystate, f_animstate, f_animation, f_combat, f_alife, f_planner, f_callback,
	f_a, f_meet_set, f_meet_manager, f_meet_dialog, f_startdialog, f_zone, f_use, f_use_wpn, f_meet_state, f_meet_state_wpn, f_victim, f_victim_wpn, f_sound,
	f_infop_check, f_infop_set, f_section, f_prob, f_wounded, f_wound_manager, f_wounded_set, f_pstor, f_wounded_state, f_wounded_fight, f_active_section,
	f_wounded_eval, f_is_enemy_eval, f_danger_time, f_abuse_manager, f_abuse_value, f_abuse_threshold, f_last_update,
	f_mgr, f_emerg, f_sound_played, f_attach_items, f_done, f_subanim, f_anim_level, f_idle, f_rnd, f_update,
	f_death_recorded, f_first_update, f_state_mgr, f_update_time, f_can_talk, f_snd, f_movement_eval, f_animstate_eval, f_animation_eval, f_can_fight_eval, f_is_danger_eval, f_close_combat, f_radius,
	f_func, f_begin, f_turn_end_func, f_look_object, f_look_position, f_point_obj_dir, f_states, f_current_state, f_direction, f_evaluate, f_state,
	s_nil, s_true, s_false, s_self, s_kamp_talk, s_strapped, s_unstrapped, s_fire, s_sniper_fire, s_none, s_drop, s_busy, s_wait, s_new, s_idle, names_count
};
const char* const	names[names_count] = {
	"st","target_state","weapon","movement","mental","bodystate","animstate","animation","combat","alife","planner","callback",
	"a","meet_set","meet_manager","meet_dialog","startdialog","zone","use","use_wpn","meet_state","meet_state_wpn","victim","victim_wpn","sound",
	"infop_check","infop_set","section","prob","wounded","wound_manager","wounded_set","pstor","wounded_state","wounded_fight","active_section",
	"wounded_eval","is_enemy_eval","danger_time","abuse_manager","abuse_value","abuse_threshold","last_update",
	"mgr","emerg","sound_played","attach_items","done","subanim","anim_level","idle","rnd","update",
	"death_recorded","first_update","state_mgr","update_time","can_talk","snd","movement_eval","animstate_eval","animation_eval","can_fight_eval","is_danger_eval","close_combat","radius",
	"func","begin","turn_end_func","look_object","look_position","point_obj_dir","states","current_state","direction","evaluate","state",
	"nil","true","false","self","_kamp_talk","strapped","unstrapped","fire","sniper_fire","none","drop","busy","_wait","_new","idle"
};

enum { k_unknown = -1, k_script, k_locked, k_weapon, k_direction, k_movement, k_mental, k_bodystate, k_animstate, k_animation,
	k_contact, k_wound, k_can_fight, k_anomaly, k_idle, k_idle_alife, k_end, k_danger_now, k_danger, k_abuse, k_close_combat, k_camper_end, k_kamp_end, k_need_walker, kinds_count,
	k_later = k_contact };	// from here on only with g_light_ai
struct known { const char* name; u32 sum, zrp; };
const known	classes[kinds_count] = {
	{0,0,0}, {"eva_state_mgr_locked",0xae821cb4,0x01d49f7d}, {"eva_state_mgr_weapon",0xb5f049e8,0xe622ae58}, {"eva_state_mgr_direction",0xa1efc91a,0xa99d0a6b}, {"eva_state_mgr_movement",0xc4461eb7,0},
	{"eva_state_mgr_mental",0x67982440,0}, {"eva_state_mgr_bodystate",0x2fade507,0}, {"eva_state_mgr_animstate",0x5aab6554,0xff820421}, {"eva_state_mgr_animation",0x929a3768,0},
	{"evaluator_contact",0,0x99a1c53a}, {"evaluator_wound",0,0xd1bb12ba}, {"evaluator_can_fight",0,0xbdc29d56}, {"evaluator_anomaly",0,0xcc344fad}, {"evaluator_state_mgr_idle",0,0x596e0bcf}, {"evaluator_state_mgr_idle_alife",0,0x206f9247}, {"eva_state_mgr_end",0,0xfb347bbe},
	{"eva_state_mgr_mental_danger_now",0,0x4612b99c}, {"evaluator_danger",0,0x8e0e7194}, {"evaluator_abuse",0,0xacfa8a4f}, {"evaluator_close_combat",0,0x8e8324e6},
	{"evaluator_end",0,0x45d43cd0}, {"evaluator_kamp_end",0,0x45d43cd0}, {"evaluator_need_walker",0,0x6eeb49ae}
};

// what belongs to the present script state
struct {
	unsigned	serial;
	TString*	name[names_count];
	const Table*	poses;			// state_lib.states
	const Table*	look_at;		// look_direction_states
	int			path_dir, look_dir, danger, stand;
	bool		weapons, directions;
	const void*	animstate_class, *animation_class;
	const Table*	storage;		// db.storage
	const UpVal	*evading, *evade_hold;	// laststate and holdtime of anomaly_evader
	int			enemy, alife, combat_plan, danger_plan, anomaly_plan, mental_danger;
	int			meet, kamp_talk, pstor, abuse;	// whether the functions behind a condition are the known ones: 0 not looked yet, 1, -1
	bool		animation_update;
	const void*	manager_class;		// state_manager, whose update is the known one
	const void*	body_class;			// the same of body_state
	const UpVal*	sound_update;	// xr_sound.update as xr_motivator keeps it
	const Table*	sounds;			// xr_sound.db_sound
	xr_map<int,u8>*	kinds_of_item;	// by class: 1 isWeapon, 2 strappable_weapon
} S;

u32		sum_of		(const Proto* p)
{
	u32	h = 2166136261u;
	#define ADD(v)	h = (h^u32(v))*16777619u
	ADD(p->numparams); ADD(p->nups); ADD(p->sizecode); ADD(p->sizek);
	for (int i=0; i<p->sizecode; i++)	ADD(p->code[i]);
	for (int i=0; i<p->sizek; i++)	{
		const TValue*	k = &p->k[i];
		ADD(ttype(k));
		if (ttisnumber(k))			{ u32 w[2]; double d = nvalue(k); CopyMemory(w,&d,8); ADD(w[0]); ADD(w[1]); }
		else if (ttisstring(k))		for (const char* c = svalue(k); *c; c++)	ADD(u8(*c));
		else if (ttisboolean(k))	ADD(bvalue(k));
	}
	for (int i=0; i<p->sizep; i++)	ADD(sum_of(p->p[i]));
	#undef ADD
	return	h;
}
bool	same		(const TValue* f, const char* name, u32 sum, u32 zrp=0)
{
	const u32	s = f && ttisfunction(f) && !clvalue(f)->c.isC ? sum_of(clvalue(f)->l.p) : 0;
	if (s && (s==sum || s==zrp))	return true;
	static xr_vector<u32>	told;		// once each: some names stand for several classes
	if (std::find(told.begin(),told.end(),s)==told.end())	{ told.push_back(s); Msg("* pose script: %s is another one here (%08x), it stays a script",name,s); }
	return	false;
}
TString*	text	(lua_State* L, const char* s)	{ TString* t = luaS_new(L,s); luaS_fix(t); return t; }
const TValue*	get	(lua_State* L, const TValue* t, int name)	{ return t ? xr_object_field(L,t,S.name[name]) : 0; }
bool	is_text		(const TValue* v, int name)	{ return ttisstring(v) && rawtsvalue(v)==S.name[name]; }

// a number out of two nested tables or classes of the scripts, as "look.danger"
int		constant	(lua_State* L, const char* a, const char* b)
{
	lua_getglobal	(L,a);
	lua_getfield	(L,-1,b);
	const int	r = lua_isnumber(L,-1) ? int(lua_tonumber(L,-1)) : -1000;
	lua_pop			(L,2);
	return			r;
}

void	functions	(lua_State* L);
void	begin		(lua_State* L, unsigned serial)
{
	functions		(L);
	S.serial		= serial;
	for (int i=0; i<names_count; i++)	S.name[i] = text(L,names[i]);
	if (!S.kinds_of_item)	S.kinds_of_item = xr_new<xr_map<int,u8> >();
	S.kinds_of_item->clear	();
	S.animstate_class = S.animation_class = 0;
	S.look_at		= 0;
	S.storage		= 0;
	S.evading = S.evade_hold = 0;
	S.meet = S.kamp_talk = S.pstor = S.abuse = 0;
	S.animation_update = false;
	S.manager_class = S.body_class = 0;
	S.sound_update = 0;
	S.sounds		= 0;
	S.enemy			= constant(L,"stalker_ids","property_enemy");
	S.combat_plan	= constant(L,"stalker_ids","action_combat_planner");
	S.danger_plan	= constant(L,"stalker_ids","action_danger_planner");
	S.anomaly_plan	= constant(L,"stalker_ids","action_anomaly_planner");
	S.alife			= constant(L,"xr_actions_id","alife");
	S.mental_danger	= constant(L,"anim","danger");
	lua_getglobal	(L,"db");
	if (lua_istable(L,-1))	{
		lua_getfield	(L,-1,"storage");
		if (lua_istable(L,-1) && !hvalue(L->top-1)->metatable)	{ S.storage = hvalue(L->top-1); lua_pushvalue(L,-1); luaL_ref(L,LUA_REGISTRYINDEX); }
		lua_pop			(L,1);
	}
	lua_pop			(L,1);
	S.poses			= 0;
	lua_getglobal	(L,"state_lib");
	if (lua_istable(L,-1))	{
		lua_getfield	(L,-1,"states");
		if (lua_istable(L,-1))	{ S.poses = hvalue(L->top-1); lua_pushvalue(L,-1); luaL_ref(L,LUA_REGISTRYINDEX); }	// kept for good
		lua_pop			(L,1);
	}
	lua_pop			(L,1);
	if (S.poses && S.poses->metatable)	S.poses = 0;
	S.stand			= constant(L,"move","stand");
	S.path_dir		= constant(L,"look","path_dir");
	S.look_dir		= constant(L,"look","direction");
	S.danger		= constant(L,"look","danger");

	lua_getglobal	(L,"isWeapon"); lua_getglobal(L,"state_mgr_weapon"); lua_getfield(L,-1,"strappable_weapon"); lua_remove(L,-2); lua_getglobal(L,"get_clsid");
	S.weapons		= same(L->top-3,"isWeapon",0x2275e3f5,0x27a423e7) & same(L->top-2,"strappable_weapon",0x299e5294,0x5ab1ff04) & same(L->top-1,"get_clsid",0x2c1513af,0xb45879ee);
	lua_pop			(L,3);
	lua_getglobal	(L,"utils"); lua_getfield(L,-1,"vector_cmp_prec");
	S.directions	= same(L->top-1,"vector_cmp_prec",0x51850733) && S.stand!=-1000 && S.path_dir!=-1000 && S.look_dir!=-1000 && S.danger!=-1000;
	lua_pop			(L,2);
	lua_getglobal	(L,"state_mgr_direction"); lua_getfield(L,-1,"look_position_type"); lua_getfield(L,-2,"look_object_type");
	S.directions	= S.directions & same(L->top-2,"look_position_type",0xf3ae5ee3,0x23df595b) & same(L->top-1,"look_object_type",0xcbc569cf);
	if (S.directions)	{
		// its table of poses that look along a direction is its only local
		const LClosure*	c = &clvalue(L->top-1)->l;
		if (c->nupvalues==1 && ttistable(c->upvals[0]->v) && !hvalue(c->upvals[0]->v)->metatable)	{ S.look_at = hvalue(c->upvals[0]->v); lua_pushvalue(L,-1); luaL_ref(L,LUA_REGISTRYINDEX); }
		else			S.directions = false;
	}
	lua_pop			(L,2);
	lua_getfield	(L,-1,"vector_cmp_prec");	// its own one, in ZRP
	if (!lua_isnil(L,-1))	S.directions = S.directions & same(L->top-1,"state_mgr_direction.vector_cmp_prec",0x4950cf6c);
	lua_pop			(L,2);
}

int		item_kinds	(lua_State* L, CScriptGameObject* item)
{
	const int		id = item->clsid();
	xr_map<int,u8>::const_iterator	i = S.kinds_of_item->find(id);
	if (i!=S.kinds_of_item->end())	return i->second;
	u8				r = 0;
	for (int k=0; k<2; k++)	{	// the scripts look at nothing but the class
		if (!k)			lua_getglobal(L,"isWeapon");
		else			{ lua_getglobal(L,"state_mgr_weapon"); lua_getfield(L,-1,"strappable_weapon"); lua_remove(L,-2); }
		luabind::detail::pointer_converter<luabind::detail::cpp_to_lua>().apply(L,item);
		if (lua_pcall(L,1,1,0))	{ lua_pop(L,1); return -1; }
		if (lua_toboolean(L,-1))	r |= u8(1<<k);
		lua_pop			(L,1);
	}
	S.kinds_of_item->insert	(std::make_pair(id,r));
	return			r;
}

template <class T> T*	engine	(lua_State* L, const TValue* v)
{
	using namespace luabind::detail;
	if (!ttisuserdata(v))	return 0;
	setobj2s		(L,L->top,v);
	L->top++;
	T*				r = 0;
	pointer_converter<lua_to_cpp>	c;
	if (is_class_object(L,-1) && pointer_converter<lua_to_cpp>::match(L,by_pointer<T>(),-1)>=0)	r = c.apply(L,by_pointer<T>(),-1);
	lua_pop			(L,1);
	return			r;
}

// st.animstate:state() and st.animation:state()
const TValue*	state_of	(lua_State* L, const TValue* st, bool body)
{
	const TValue*	o = get(L,st,body ? f_animstate : f_animation);
	if (!o || !ttisuserdata(o))	return 0;
	const void*		c = static_cast<const luabind::detail::object_rep*>((const void*)(rawuvalue(o)+1))->crep();
	const void*&	known = body ? S.animstate_class : S.animation_class;
	if (c!=known)	{
		const TValue*	f = get(L,o,f_state);
		if (known || !same(f,body ? "body_state:state" : "animation:state",body ? 0xea3489b1 : 0xbd291037))	{ known = &known; return 0; }
		known		= c;
	}
	return			get(L,body ? o : get(L,o,f_states),f_current_state);
}

#include "xr_pose_ai.h"

// 1 and 0: the answer; -1: ask the script
int		answer		(lua_State* L, int kind, const TValue* self, CScriptGameObject* npc)
{
	if (kind>=k_later)	return xr_light_ai && npc ? answer_ai(L,kind,self,npc) : -1;
	const TValue*	st = get(L,self,f_st);
	if (!st || !npc)	return -1;

	if (kind==k_locked)	{
		const TValue	*c = get(L,st,f_combat), *a = get(L,st,f_alife);
		if (!c || !a)	return -1;
		if (!l_isfalse(c) || !l_isfalse(a))	return 1;
		const TValue*	p = get(L,st,f_planner);
		CScriptActionPlanner*	planner = p ? engine<CScriptActionPlanner>(L,p) : 0;
		const TValue	*body = state_of(L,st,true), *anim = state_of(L,st,false);
		if (!planner || !body || !anim)	return -1;
		if (!planner->initialized())	return 0;
		return			!(npc->weapon_unstrapped() || npc->weapon_strapped()) || is_text(body,s_busy) || is_text(anim,s_wait) || is_text(anim,s_new) || npc->is_body_turning();
	}

	const TValue*	target = get(L,st,f_target_state);
	if (!target || !ttisstring(target))	return -1;
	const TValue*	pose = luaH_getstr(const_cast<Table*>(S.poses),rawtsvalue(target));
	if (!ttistable(pose))	return -1;

	switch (kind)	{
	case k_movement: case k_mental: case k_bodystate:	{
		const TValue*	v = get(L,pose,kind==k_movement ? f_movement : kind==k_mental ? f_mental : f_bodystate);
		if (!v)			return -1;
		if (ttisnil(v))	return 1;
		if (!ttisnumber(v))	return -1;
		return			nvalue(v)==(kind==k_movement ? int(npc->target_movement_type()) : kind==k_mental ? int(npc->target_mental_state()) : int(npc->target_body_state()));
	}
	case k_animstate:	{
		const TValue*	v = get(L,pose,f_animstate);
		if (!v)			return -1;
		if (ttisnil(v))	return 1;
		const TValue*	s = state_of(L,st,true);
		return			s ? luaO_rawequalObj(v,s) : -1;
	}
	case k_animation:	{
		const TValue	*v = get(L,pose,f_animation), *c = get(L,st,f_callback), *s = state_of(L,st,false);
		if (!v || !c || !s)	return -1;
		if (!ttisnil(c))	{
			const TValue	*func = get(L,c,f_func), *begin = get(L,c,f_begin);
			if (!func || !begin)	return -1;
			if (!ttisnil(func) && ttisnil(v) && ttisnil(begin))	return 0;
		}
		return			luaO_rawequalObj(v,s);
	}
	case k_weapon:	{
		const TValue*	w = get(L,pose,f_weapon);
		if (!w)			return -1;
		if (ttisnil(w))	return 1;
		CScriptGameObject*	best = npc->best_weapon();
		if (!best)		return 1;
		const int		kinds = item_kinds(L,best);
		if (kinds<0)	return -1;
		if (!(kinds&1))	return 1;
		CScriptGameObject*	active = npc->GetActiveItem();
		if (is_text(w,s_strapped))	return (kinds&2) ? npc->weapon_strapped() : !active;
		if (is_text(w,s_unstrapped) || is_text(w,s_fire) || is_text(w,s_sniper_fire))	return npc->weapon_unstrapped() && active && active->ID()==best->ID();
		if (is_text(w,s_none) || is_text(w,s_drop))	return !active;
		return			0;
	}
	case k_direction:	{
		const TValue	*object = get(L,st,f_look_object), *position = get(L,st,f_look_position), *c = get(L,st,f_callback), *along = get(L,st,f_point_obj_dir);
		const TValue	*move = get(L,pose,f_movement), *animation = get(L,pose,f_animation), *direction = get(L,pose,f_direction);
		if (!object || !position || !c || !along || !move || !animation || !direction)	return -1;
		const CSightParams	sight = npc->sight_params();
		const TValue*	listed = luaH_getstr(const_cast<Table*>(S.look_at),rawtsvalue(target));
		const bool		by_direction = (ttisboolean(listed) && bvalue(listed)) || !ttisnil(animation);	// look_object_type
		if (!ttisnil(object))	{
			if (!ttisnumber(object))	return -1;
			if (!sight.m_object || sight.m_object->ID()!=nvalue(object) || !ttisboolean(along) || !!bvalue(along)!=by_direction)	return 0;
		}
		else	{
			const bool	somewhere = !ttisnil(position);
			if (!somewhere && sight.m_object)	return 0;
			double		type;			// look_position_type
			if (somewhere)				type = S.look_dir;
			else if (!ttisnumber(move) || nvalue(move)!=S.stand)	type = S.path_dir;
			else if (l_isfalse(direction))	type = S.danger;
			else if (ttisnumber(direction))	type = nvalue(direction);
			else						return -1;
			if (type!=int(sight.m_sight_type))	return 0;
			if (somewhere)	{
				const Fvector*	p = engine<Fvector>(L,position);
				if (!p)			return -1;
				Fvector			dir;
				dir.sub			(*p,npc->Position());
				if (by_direction)	dir.y = 0;
				const double	most = 0.01;
				if (!(_abs(double(sight.m_vector.x)-double(dir.x))<=most && _abs(double(sight.m_vector.y)-double(dir.y))<=most && _abs(double(sight.m_vector.z)-double(dir.z))<=most))	return 0;
			}
		}
		// reached: the script calls back, if anybody waits for it
		if (!ttisnil(c))	{
			const TValue*	f = get(L,c,f_turn_end_func);
			if (!f || !ttisnil(f))	return -1;
		}
		return			1;
	}
	}
	return				-1;
}
}

extern ENGINE_API int	xr_light;	// xrSheduler.cpp, console g_light_updates
extern bool	has_info	(const CALifeSimulator *self, const ALife::_OBJECT_ID &id, LPCSTR info_id);	// alife_simulator_script.cpp

namespace {
// The three functions below stand where the script's own was; that one is their first upvalue, for whatever is out of the ordinary.
int		by_script	(lua_State* L, int args)
{
	lua_settop		(L,args);
	lua_pushvalue	(L,lua_upvalueindex(1));
	lua_insert		(L,1);
	lua_call		(L,args,LUA_MULTRET);
	return			lua_gettop(L);
}

// anomaly_evader.get_nearest_anomaly(npc, mindist, dir), ZRP: which anomaly ahead is the nearest. Every person asks twice a
// second, each time about all anomalies of the level, and the script makes a vector for each of them.
// Gives the number of results, or -1: ask the script. "fine": as the converter writes the function into its gameplay set, all
// in double precision; it matters only for the last digits
template <bool fine> int	nearest		(lua_State* L)
{
	using namespace luabind::detail;
	const TValue*	self = &curr_func(L)->c.upvalue[0];
	if (!self || !ttisfunction(self) || clvalue(self)->c.isC || clvalue(self)->l.nupvalues<1)	return -1;
	const TValue*	list = clvalue(self)->l.upvals[0]->v;	// anom_list
	if (!ttistable(list) || lua_type(L,2)!=LUA_TNUMBER)	return -1;
	CScriptGameObject*	npc = engine<CScriptGameObject>(L,L->base);
	if (!npc)		return -1;
	const Fvector	from = npc->Position();
	Fvector			along;
	if (lua_isnoneornil(L,3))	along = npc->Direction();
	else	{
		const Fvector*	d = engine<Fvector>(L,L->base+2);
		if (!d)		return -1;
		along		= *d;
	}
	TString			*const pos = luaS_new(L,"pos");		luaS_fix(pos);
	TString			*const radius = luaS_new(L,"radius");	luaS_fix(radius);
	const Table*	t = hvalue(list);
	const class_rep*	vector = 0;
	const Table*	vector_meta = 0;
	double			best = lua_tonumber(L,2), best_radius = 0;
	const TValue	*best_id = 0, *best_pos = 0;
	TValue			number;
	const int		all = t->sizearray+sizenode(t);
	for (int i=0; i<all; i++)	{	// the order of pairs()
		const TValue	*id, *o;
		if (i<t->sizearray)	{ o = &t->array[i]; id = 0; }
		else			{ const Node* n = gnode(t,i-t->sizearray); o = gval(n); id = key2tval(n); }
		if (l_isfalse(o))	continue;
		if (!ttistable(o) || hvalue(o)->metatable)	return -1;
		const TValue*	p = luaH_getstr(hvalue(o),pos);
		if (ttisnumber(p) && nvalue(p)==0)	{		// not seen yet: the script notes its place once there is an object
			const double	n = id ? (ttisnumber(id) ? nvalue(id) : -1) : i+1;
			if (n<0 || n>65535 || Level().Objects.net_Find(u32(n)))	return -1;
			continue;
		}
		if (!ttisuserdata(p))	return -1;
		const object_rep*	rep = static_cast<const object_rep*>((const void*)(rawuvalue(p)+1));
		const Fvector*	at;
		if (vector && uvalue(p)->metatable==vector_meta && rep->crep()==vector)	at = static_cast<const Fvector*>(rep->ptr());
		else	{
			at			= engine<Fvector>(L,p);
			if (!at)	return -1;
			if (at==rep->ptr())	{ vector = rep->crep(); vector_meta = uvalue(p)->metatable; }
		}
		const TValue*	r = luaH_getstr(hvalue(o),radius);
		if (!ttisnumber(r))	return -1;
		double			x, z, far_;
		if (fine)		{ x = double(at->x)-from.x; const double y = double(at->y)-from.y; z = double(at->z)-from.z; far_ = _sqrt(x*x+y*y+z*z); }
		else			{ Fvector d; d.sub(*at,from); x = d.x; z = d.z; far_ = from.distance_to(*at); }
		far_			-= nvalue(r);
		if (!((x*along.x+z*along.z)/_sqrt(x*x+z*z)>-0.4))	continue;
		if (!(far_<best))	continue;
		best			= far_;
		best_radius		= nvalue(r);
		best_pos		= p;
		if (id)			best_id = id;
		else			{ setnvalue(&number,i+1); best_id = &number; }
	}
	if (!best_id)	{ lua_pushboolean(L,0); return 1; }
	lua_pushboolean	(L,1);
	setobj2s		(L,L->top,best_id);	L->top++;
	setobj2s		(L,L->top,best_pos);	L->top++;
	lua_pushnumber	(L,best+best_radius);
	lua_pushnumber	(L,best_radius);
	return			5;
}

// _g.has_alife_info(name): has the player this note
int		info		(lua_State* L)
{
	if (lua_type(L,1)!=LUA_TSTRING)	return -1;
	const CALifeSimulator*	alife = ai().get_alife();
	lua_pushboolean	(L,alife && has_info(alife,0,lua_tostring(L,1)));
	return			1;
}

// how many entries a list has; -1: it is not a plain list 1..n
int		length		(const TValue* v)
{
	if (!ttistable(v) || hvalue(v)->metatable)	return -1;
	Table*			t = hvalue(v);
	const int		n = luaH_getn(t);
	int				all = 0;
	for (int i=0; i<t->sizearray; i++)	all += !ttisnil(&t->array[i]);
	for (int i=0; i<sizenode(t); i++)	all += !ttisnil(gval(gnode(t,i)));
	return			all==n ? n : -1;
}

// xr_logic.pick_section_from_condlist(actor, npc, condlist): the first section whose conditions hold. Here only if these are
// all about the player's notes; chance, functions and notes to be set are the script's (nothing has been done or changed then)
int		pick		(lua_State* L)
{
	enum { check, set, section, prob, func, name, required, words_count };
	static const char* const	words[words_count] = {"infop_check","infop_set","section","prob","func","name","required"};
	const CALifeSimulator*	alife = ai().get_alife();
	const int		n = length(L->base+2);
	if (n<0 || !alife)	return -1;
	TString*		w[words_count];
	for (int i=0; i<words_count; i++)	{ w[i] = luaS_new(L,words[i]); luaS_fix(w[i]); }
	for (int i=1; i<=n; i++)	{
		const TValue*	cond = luaH_getnum(hvalue(L->base+2),i);
		if (!ttistable(cond) || hvalue(cond)->metatable)	return -1;
		const TValue*	checks = luaH_getstr(hvalue(cond),w[check]);
		const int		m = length(checks);
		if (m<0)		return -1;
		bool			met = true;
		for (int k=1; met && k<=m; k++)	{
			const TValue*	c = luaH_getnum(hvalue(checks),k);
			if (!ttistable(c) || hvalue(c)->metatable)	return -1;
			const TValue*	what = luaH_getstr(hvalue(c),w[name]);
			if (!l_isfalse(luaH_getstr(hvalue(c),w[prob])) || !l_isfalse(luaH_getstr(hvalue(c),w[func])) || !ttisstring(what))	return -1;
			met			= has_info(alife,0,svalue(what)) == !l_isfalse(luaH_getstr(hvalue(c),w[required]));
		}
		if (!met)		continue;
		if (length(luaH_getstr(hvalue(cond),w[set])))	return -1;
		const TValue*	s = luaH_getstr(hvalue(cond),w[section]);
		if (!ttisstring(s))	return -1;
		if (xr_strcmp(svalue(s),"never"))	{ setobj2s(L,L->top,s); L->top++; }
		else			lua_pushnil(L);
		return			1;
	}
	lua_pushnil		(L);
	return			1;
}

template <int (*here)(lua_State*), int args> int	instead	(lua_State* L)
{
	if (!xr_light || xr_fast_check==2)	return by_script(L,args);
	lua_settop		(L,args);
	const int		n = here(L);
	if (n<0)		return by_script(L,args);
	if (!xr_fast_check)	return n;
	// both ways
	lua_pushvalue	(L,lua_upvalueindex(1));
	for (int i=1; i<=args; i++)	lua_pushvalue(L,i);
	lua_call		(L,args,n);
	xr_fast_asked[5]++;
	for (int i=1; i<=n; i++)	if (!lua_rawequal(L,args+i,args+n+i))	{
		if (xr_fast_wrong[5]++<50)	Msg("! script function: result %d of %d is %s, here %s",i,n,lua_tostring(L,args+n+i) ? lua_tostring(L,args+n+i) : luaL_typename(L,args+n+i),lua_tostring(L,args+i) ? lua_tostring(L,args+i) : luaL_typename(L,args+i));
		break;
	}
	return			n;
}

// animation:update() of state_mgr_animation, asked at every update of every person: mostly there is nothing to do
int		animation_update	(lua_State* L)
{
	if (!xr_light_ai || xr_fast_check==2)	return by_script(L,1);
	lua_settop		(L,1);
	if (!animation_rests(L,L->base))	return by_script(L,1);
	if (!xr_fast_check)	return 0;
	// both ways: the script must change nothing
	static const int	kept[] = {f_current_state,f_target_state,f_begin,f_idle,f_anim_level};
	TValue			was[5];
	const TValue*	s = get(L,L->base,f_states);
	for (int i=0; i<5; i++)	was[i] = *get(L,s,kept[i]);
	by_script		(L,1);
	lua_settop		(L,0);
	// (its argument is gone, but the object is held by whoever called)
	xr_fast_asked[5]++;
	for (int i=0; i<5; i++)	if (!luaO_rawequalObj(&was[i],get(L,s,kept[i])))	{ if (xr_fast_wrong[5]++<50) Msg("! animation:update changed %s",names[kept[i]]); break; }
	return			0;
}
void	replace_animation	(lua_State* L, const TValue* object)
{
	S.animation_update = true;
	int				own, of_class;
	if (!object || !ttisuserdata(object))	return;
	xr_tables_of	(rawuvalue(object)+1,&own,&of_class);
	const int		top = lua_gettop(L);
	lua_rawgeti		(L,LUA_REGISTRYINDEX,of_class);
	if (lua_istable(L,-1))	{
		lua_pushstring	(L,"update");
		lua_rawget		(L,-2);
		if (same(L->top-1,"animation:update",0,0x76964570))	{
			lua_pushcclosure(L,&animation_update,1);
			lua_pushstring	(L,"update");
			lua_insert		(L,-2);
			lua_rawset		(L,-3);
		}
	}
	lua_settop		(L,top);
}

bool	replace		(lua_State* L, const char* module, const char* name, u32 sum, lua_CFunction f, u32 other, lua_CFunction g)
{
	const int		top = lua_gettop(L);
	bool			done = false;
	if (module)		lua_getglobal(L,module);
	else			lua_pushvalue(L,LUA_GLOBALSINDEX);
	if (lua_istable(L,-1))	{
		lua_pushstring	(L,name);
		lua_rawget		(L,-2);
		if (lua_isfunction(L,-1) && !lua_iscfunction(L,-1) && same(L->top-1,name,sum,other))	{
			lua_pushcclosure	(L,sum_of(clvalue(L->top-1)->l.p)==sum ? f : g,1);
			lua_pushstring	(L,name);
			lua_insert		(L,-2);
			lua_rawset		(L,-3);
			done			= true;
		}
	}
	lua_settop		(L,top);
	return			done;
}
void	functions	(lua_State* L)
{
	replace			(L,"anomaly_evader","get_nearest_anomaly",0x618cc596,&instead<&nearest<false>,3>,0xdb97280c,&instead<&nearest<true>,3>);
	if (replace		(L,0,"has_alife_info",0x17119494,&instead<&info,1>,0xabd9b48d,&instead<&info,1>))
		replace		(L,"xr_logic","pick_section_from_condlist",0x4cb5253e,&instead<&pick,3>,0x3e32915a,&instead<&pick,3>);
}
}

// ---- motivator_binder:update of xr_motivator, for every person at every update. It asks whether he lives, updates his pose,
// his remarks and whether he can be talked to. Mostly each of these finds nothing to do; what does is still the script's.
namespace {
u32		binder_asked[4];		// lua check 1: updates here, by the script; parts by the script: body, remarks
void	failed		(lua_State* L)	{ if (luabind::error_callback_fun e = luabind::get_error_callback()) e(L); }
// object:update(), by the script
void	call_update	(lua_State* L, const TValue* object)
{
	setobj2s		(L,L->top,object);	L->top++;
	lua_pushstring	(L,"update");
	lua_gettable	(L,-2);
	lua_insert		(L,-2);
	if (lua_pcall(L,1,0,0))	failed(L);
}
const void*	class_of	(const TValue* object)	{ return static_cast<const luabind::detail::object_rep*>((const void*)(rawuvalue(object)+1))->crep(); }
bool	known_method	(lua_State* L, const TValue* object, const void*& of, const char* name, u32 zrp)
{
	if (!ttisuserdata(object))	return false;
	const void*		c = class_of(object);
	if (c==of)		return true;
	if (of)			return false;
	const TValue*	f = get(L,object,f_update);
	of				= same(f,name,0,zrp) ? c : &of;
	return			c==of;
}

bool	binder_known	(lua_State* L, const TValue* self)
{
	const TValue*	f = get(L,self,f_update);
	if (!same(f,"motivator_binder:update",0,0x94db9e57))	return false;
	const UpVal*	sound = upvalue(f,"xr_sound_update");
	if (!sound || !same(sound->v,"xr_sound.update",0,0xc802a226))	return false;
	const TValue*	m = luaH_getstr(hvalue(gt(L)),luaS_new(L,"xr_sound"));
	const TValue*	list = ttistable(m) ? luaH_getstr(hvalue(m),luaS_new(L,"db_sound")) : 0;
	if (!list || !ttistable(list) || hvalue(list)->metatable)	return false;
	S.sound_update	= sound;
	S.sounds		= hvalue(list);
	setobj2s		(L,L->top,list);	L->top++;		// kept for good
	luaL_ref		(L,LUA_REGISTRYINDEX);
	return			true;
}

// false: nothing done yet, the script shall do it all. at: where he is on the Lua stack
bool	binder_update	(lua_State* L, int at, CScriptGameObject* npc)
{
	#define	SELF	(L->base+at-1)
	const TValue	*dead = get(L,SELF,f_death_recorded), *first = get(L,SELF,f_first_update), *st = get(L,SELF,f_st), *due = get(L,SELF,f_update_time), *talk = get(L,SELF,f_can_talk);
	if (!dead || !l_isfalse(dead) || !first || !ttisboolean(first) || !bvalue(first) || !st || !ttistable(st) || hvalue(st)->metatable || !due || !ttisnumber(due) || !talk)	return false;
	if (!npc->Alive())	return false;
	const TValue*	manager = get(L,st,f_state_mgr);
	if (!manager)	return false;
	if (!l_isfalse(manager))	{
		if (!known_method(L,manager,S.manager_class,"state_manager:update",0xf4e0bd02))	return false;
		const TValue	*body = get(L,manager,f_animstate), *animation = get(L,manager,f_animation), *planner = get(L,manager,f_planner);
		if (!body || !animation || !planner || !ttisuserdata(animation) || !ttisuserdata(planner) || !known_method(L,body,S.body_class,"body_state:update",0xc477e368))	return false;
		static const void*	plain;		// action_planner itself, not a class made of it
		if (class_of(planner)!=plain)	{
			if (xr_strcmp(static_cast<const luabind::detail::class_rep*>(class_of(planner))->name(),"action_planner"))	return false;
			plain		= class_of(planner);
		}
		CScriptActionPlanner*	P = engine<CScriptActionPlanner>(L,planner);
		const TValue	*target = get(L,body,f_target_state), *now = get(L,body,f_current_state);
		if (!P || !target || !now)	return false;
		setobj2s		(L,L->top,manager);	L->top++;		// held while the scripts run
		const int		held = lua_gettop(L);
		const bool		rests = luaO_rawequalObj(target,now) && ttisstring(now);
		if (!rests)		{ binder_asked[2]++; call_update(L,body); }
		else if (xr_fast_check==1)	{
			const TValue	was = *now;
			call_update		(L,body);
			xr_fast_asked[5]++;
			if (!luaO_rawequalObj(&was,get(L,get(L,L->base+held-1,f_animstate),f_current_state)) && xr_fast_wrong[5]++<50)	Msg("! body_state:update changed the state of %s",npc->Name());
		}
		animation		= get(L,L->base+held-1,f_animation);
		if (xr_fast_check==1 || !animation_rests(L,animation))	call_update(L,animation);
		P->CScriptActionPlanner::update	();
		lua_settop		(L,held-1);
	}
	if (double(Device.dwTimeGlobal)>nvalue(due))	{		// once a second
		lua_getglobal	(L,"sr_light");
		lua_getfield	(L,-1,"check_light");
		luabind::detail::pointer_converter<luabind::detail::cpp_to_lua>().apply(L,npc);
		if (lua_pcall(L,1,0,0))	failed(L);
		lua_pushstring	(L,"update_time");
		lua_pushnumber	(L,double(Device.dwTimeGlobal)+1000);
		lua_settable	(L,at);
	}
	bool			quiet = npc->active_sound_count()!=0;
	if (!quiet)		{
		const TValue*	mine = luaH_getnum(const_cast<Table*>(S.sounds),npc->ID());
		quiet			= ttistable(mine) && !hvalue(mine)->metatable && ttisnil(luaH_getstr(hvalue(mine),S.name[f_snd]));
	}
	if (!quiet || xr_fast_check==1)	{
		const TValue*	mine = luaH_getnum(const_cast<Table*>(S.sounds),npc->ID());
		TValue			was;
		if (quiet && ttistable(mine))	was = *luaH_getstr(hvalue(mine),S.name[f_snd]);	else setnilvalue(&was);
		const int		playing = npc->active_sound_count();
		setobj2s		(L,L->top,S.sound_update->v);	L->top++;
		luabind::detail::pointer_converter<luabind::detail::cpp_to_lua>().apply(L,npc);
		if (lua_pcall(L,1,0,0))	failed(L);
		if (!quiet)		binder_asked[3]++;
		else	{
			xr_fast_asked[5]++;
			mine			= luaH_getnum(const_cast<Table*>(S.sounds),npc->ID());
			if ((playing!=npc->active_sound_count() || (ttistable(mine) && !luaO_rawequalObj(&was,luaH_getstr(hvalue(mine),S.name[f_snd])))) && xr_fast_wrong[5]++<50)	Msg("! xr_sound.update did something for %s",npc->Name());
		}
	}
	talk			= get(L,SELF,f_can_talk);
	const bool		could = talk && !l_isfalse(talk), can = npc->IsTalkEnabled();
	if (could!=can)	{
		npc->SetTipText	(can ? "character_use" : "");
		lua_pushstring	(L,"can_talk");
		lua_pushboolean	(L,can);
		lua_settable	(L,at);
	}
	return			true;
	#undef SELF
}
}

bool	CScriptBinderObjectWrapper::xr_update	()
{
	using namespace luabind::detail;
	if (!xr_kind || !(xr_light_more&4) || !xr_light_ai || xr_fast_check==2 || !m_object)	return false;
	const luabind::wrapped_self_t&	me = wrap_access::ref(static_cast<const luabind::wrap_base&>(*this));
	lua_State*		L = me.state();
	const class_registry*	r = class_registry::get_registry(L);
	const void*		weak = xr_slots(L)[XR_WEAK];
	if (!weak)		return false;
	const TValue*	self = luaH_getnum((Table*)weak,me.id());
	if (!ttisuserdata(self))	return false;
	const int		top = lua_gettop(L);
	luaL_checkstack	(L,16,"binder");
	setobj2s		(L,L->top,self);	L->top++;
	#define	SELF	(L->base+top)
	if (xr_kind<0)	{
		xr_kind			= 0;
		if (!xr_strcmp(static_cast<const object_rep*>((const void*)(rawuvalue(SELF)+1))->crep()->name(),"motivator_binder"))	{
			if (S.serial!=r->serial)	begin(L,r->serial);
			xr_kind			= binder_known(L,SELF);
		}
	}
	const bool		done = xr_kind && binder_update(L,top+1,m_object);
	#undef SELF
	lua_settop		(L,top);
	if (xr_fast_check==1 && xr_kind)	binder_asked[!done]++;
	return			done;
}

int	CScriptPropertyEvaluatorWrapper::xr_answer	()
{
	using namespace luabind::detail;
	const luabind::wrapped_self_t&	me = wrap_access::ref(static_cast<const luabind::wrap_base&>(*this));
	lua_State*		L = me.state();
	const class_registry*	r = class_registry::get_registry(L);
	const void*		weak = xr_slots(L)[XR_WEAK];
	if (xr_kind==k_script || !weak)	return -1;
	const TValue*	self = luaH_getnum((Table*)weak,me.id());
	if (!ttisuserdata(self))	return -1;
	if (xr_kind==k_unknown)	{
		xr_kind			= k_script;
		const char*		name = static_cast<const object_rep*>((const void*)(rawuvalue(self)+1))->crep()->name();
		int				k = kinds_count-1;
		while (k>0 && xr_strcmp(name,classes[k].name))	k--;
		if (!k)			return -1;
		if (S.serial!=r->serial)	begin(L,r->serial);
		const TValue*	f = get(L,luaH_getnum((Table*)weak,me.id()),f_evaluate);
		if (!same(f,name,classes[k].sum,classes[k].zrp) || !S.poses)	return -1;
		if (k==k_weapon && !S.weapons || k==k_direction && !S.directions)	return -1;
		xr_kind			= k;
		self			= luaH_getnum((Table*)weak,me.id());
	}
	if (xr_kind==k_animation && !S.animation_update)	{
		const TValue*	st = get(L,self,f_st);
		replace_animation	(L,st ? get(L,st,f_animation) : 0);
		self			= luaH_getnum((Table*)weak,me.id());
	}
	const int		known = answer(L,xr_kind,self,m_object);
	if (xr_fast_check==1)	asked_of[xr_kind][known>=0]++;
	return			known;
}

void	xr_pose_report	()	// "lua check 0"
{
	for (int k=1; k<kinds_count; k++)	if (asked_of[k][0]+asked_of[k][1])	{ Msg("lua: condition %s: answered here %u, by the script %u",classes[k].name,asked_of[k][1],asked_of[k][0]); asked_of[k][0] = asked_of[k][1] = 0; }
	if (binder_asked[0]+binder_asked[1])	{ Msg("lua: motivator_binder:update: here %u, by the script %u; parts by the script: body %u, remarks %u",binder_asked[0],binder_asked[1],binder_asked[2],binder_asked[3]); ZeroMemory(binder_asked,sizeof binder_asked); }
	extern u32	xr_memory_asked[2], xr_memory_wrong[2];	// memory_manager.cpp
	Msg("lua: memory: enemies judged again %u, different %u; things %u, different %u",xr_memory_asked[0],xr_memory_wrong[0],xr_memory_asked[1],xr_memory_wrong[1]);
	ZeroMemory(xr_memory_asked,sizeof xr_memory_asked); ZeroMemory(xr_memory_wrong,sizeof xr_memory_wrong);
	extern u32	xr_marks_asked, xr_marks_wrong;	// WallmarksEngine.cpp
	Msg("lua: bullet marks: %u, %u different",xr_marks_asked,xr_marks_wrong); xr_marks_asked = xr_marks_wrong = 0;
	extern u32	xr_marks_forgotten; Msg("lua: marks dropped for r__wallmark_max: %u",xr_marks_forgotten);
	extern u32	xr_trees_asked, xr_trees_wrong;	// r__dsgraph_render_lods.cpp
	Msg("lua: flat trees: %u, %u different",xr_trees_asked,xr_trees_wrong); xr_trees_asked = xr_trees_wrong = 0;
	extern u32	xr_hom_ahead, xr_hom_again, xr_hom_asked, xr_hom_wrong;	// HOM.cpp
	Msg("lua: what hides: %u found ahead, %u again for another camera; %u compared, %u different",xr_hom_ahead,xr_hom_again,xr_hom_asked,xr_hom_wrong); xr_hom_ahead = xr_hom_again = xr_hom_asked = xr_hom_wrong = 0;
	extern u32	xr_two_bones_asked, xr_two_bones_wrong;	// Weapon.cpp
	if (xr_two_bones_asked)	{ Msg("lua: hands of who holds a weapon: %u times, %u different",xr_two_bones_asked,xr_two_bones_wrong); xr_two_bones_asked = xr_two_bones_wrong = 0; }
	extern u32	xr_aim_checks[3];	// ai_stalker_fire.cpp
	if (xr_aim_checks[0]+xr_aim_checks[1])	{ Msg("lua: aim checks: %u rays, %u of them shorter, %u spared",xr_aim_checks[0],xr_aim_checks[2],xr_aim_checks[1]); xr_aim_checks[0] = xr_aim_checks[1] = xr_aim_checks[2] = 0; }
	if (animation_asked[0]+animation_asked[1])	Msg("lua: animation:update: nothing to do %u, by the script %u",animation_asked[1],animation_asked[0]);
}
