// Part of xr_pose.cpp: conditions of people beyond their pose, asked at every update of every person: talk, wounds, anomalies,
// danger. Each answers only the usual case, in which its script would change nothing that is ever read; else -1, the script
#pragma once

// tostring(v)=="nil"; -1: that may be a function's to say
int		says_nil	(const TValue* v)
{
	if (!v || ttistable(v) || ttisuserdata(v))	return -1;
	return			ttisnil(v) || is_text(v,s_nil);
}
const TValue*	storage_of	(CScriptGameObject* npc)
{
	const TValue*	s = S.storage ? luaH_getnum(const_cast<Table*>(S.storage),npc->ID()) : 0;
	return			s && ttistable(s) ? s : 0;
}
const TValue*	module_function	(lua_State* L, const char* module, const char* name)
{
	const TValue*	m = luaH_getstr(hvalue(gt(L)),luaS_new(L,module));
	return			ttistable(m) ? luaH_getstr(hvalue(m),luaS_new(L,name)) : 0;
}
bool	known_functions	(int& state, bool now)	{ state = now ? 1 : -1; return now; }

// has this object no such field of its own (its class has none and the engine no property of that name)
bool	unset		(lua_State* L, const TValue* object, int name)
{
	if (!ttisuserdata(object))	return false;
	int				own, of_class;
	xr_tables_of	(rawuvalue(object)+1,&own,&of_class);
	if (own==LUA_NOREF)	return true;
	const TValue*	t = luaH_getnum(hvalue(registry(L)),own);
	return			ttistable(t) && ttisnil(luaH_getstr(hvalue(t),S.name[name]));
}

// xr_logic.pstor_retrieve(npc,name)
const TValue*	kept		(lua_State* L, CScriptGameObject* npc, int name)
{
	if (S.pstor<=0 && (S.pstor || !known_functions(S.pstor,same(module_function(L,"xr_logic","pstor_retrieve"),"pstor_retrieve",0,0x1ba7f416))))	return 0;
	const TValue*	s = storage_of(npc);
	const TValue*	p = s ? get(L,s,f_pstor) : 0;
	return			!p ? 0 : ttisnil(p) ? p : get(L,p,name);
}

// picking from this list has no effect but its result, and that is never "self" (which starts a talk)
bool	harmless	(const TValue* list)
{
	if (!ttistable(list) || hvalue(list)->metatable)	return false;
	const Table*	t = hvalue(list);
	const int		all = t->sizearray+sizenode(t);
	for (int i=0; i<all; i++)	{
		const TValue*	cond = i<t->sizearray ? &t->array[i] : gval(gnode(t,i-t->sizearray));
		if (ttisnil(cond))	continue;
		if (!ttistable(cond) || hvalue(cond)->metatable)	return false;
		const TValue	*set = luaH_getstr(hvalue(cond),S.name[f_infop_set]), *checks = luaH_getstr(hvalue(cond),S.name[f_infop_check]), *section = luaH_getstr(hvalue(cond),S.name[f_section]);
		if (!ttistable(set) || !ttistable(checks) || !ttisstring(section) || is_text(section,s_self))	return false;
		if (hvalue(set)->metatable || luaH_getn(hvalue(set)))	return false;
		const Table*	c = hvalue(checks);
		const int		n = c->sizearray+sizenode(c);
		for (int k=0; k<n; k++)	{
			const TValue*	one = k<c->sizearray ? &c->array[k] : gval(gnode(c,k-c->sizearray));
			if (ttisnil(one))	continue;
			if (!ttistable(one) || !l_isfalse(luaH_getstr(hvalue(one),S.name[f_prob])))	return false;
			const TValue*	func = luaH_getstr(hvalue(one),S.name[f_func]);
			// of the functions only _kamp_talk is let through: it looks into a table
			if (!l_isfalse(func) && !(is_text(func,s_kamp_talk) && S.kamp_talk>0))	return false;
		}
	}
	return			true;
}
// the same for a table of {dist, state, sound}
bool	harmless_all	(const TValue* list)
{
	if (!list || !ttistable(list) || hvalue(list)->metatable)	return false;
	const Table*	t = hvalue(list);
	const int		all = t->sizearray+sizenode(t);
	for (int i=0; i<all; i++)	{
		const TValue*	v = i<t->sizearray ? &t->array[i] : gval(gnode(t,i-t->sizearray));
		if (ttisnil(v))	continue;
		if (!ttistable(v) || hvalue(v)->metatable)	return false;
		const TValue	*state = luaH_getstr(hvalue(v),S.name[f_state]), *sound = luaH_getstr(hvalue(v),S.name[f_sound]);
		if ((!l_isfalse(state) && !harmless(state)) || (!l_isfalse(sound) && !harmless(sound)))	return false;
	}
	return			true;
}
bool	empty		(const TValue* v)
{
	if (!ttistable(v) || hvalue(v)->metatable)	return false;
	const Table*	t = hvalue(v);
	for (int i=0; i<t->sizearray; i++)	if (!ttisnil(&t->array[i]))	return false;
	for (int i=0; i<sizenode(t); i++)	if (!ttisnil(gval(gnode(t,i))))	return false;
	return			true;
}

// xr_meet: does he turn to the player to talk. With an enemy he does not, but the script first works out in full what he would
// do. All that comes of it: talking is switched off. The rest is worked out anew before it is read
int		contact		(lua_State* L, const TValue* self, CScriptGameObject* npc)
{
	const TValue*	a = get(L,self,f_a);
	const TValue*	on = a ? get(L,a,f_meet_set) : 0;
	if (!on)		return -1;
	if (!ttisboolean(on) || !bvalue(on))	return 0;
	const TValue*	f = get(L,self,f_evaluate);
	if (!f || !ttisfunction(f))	return -1;
	TString*		name = luaS_new(L,"actor");
	const TValue*	player = luaH_getstr(clvalue(f)->l.env,name);
	if (ttisnil(player))	player = luaH_getstr(hvalue(gt(L)),name);
	CScriptGameObject*	actor = engine<CScriptGameObject>(L,player);
	const TValue	*manager = get(L,a,f_meet_manager), *st = storage_of(npc);
	if (!actor || !manager || !ttisuserdata(manager) || !st)	return -1;
	if (!S.meet)	{
		static const struct { const char* name; u32 sum; } methods[] = {{"update",0x63612257},{"process_use",0x65b750b3},{"process_zone",0x7a237df6},{"process_meet",0xdb106fc2},{"process_victim",0xb487623b},{"get_key_from_distance",0xa3b44898},{"get_key_from_zone",0xd4d3ac29}};
		bool		all = same(module_function(L,"xr_wounded","is_wounded"),"is_wounded",0,0xd88e9194) & same(module_function(L,"xr_sleeper","is_npc_asleep"),"is_npc_asleep",0,0x9a2bf2ea);
		for (u32 i=0; i<sizeof(methods)/sizeof(methods[0]); i++)	all = same(xr_object_field(L,manager,luaS_new(L,methods[i].name)),methods[i].name,0,methods[i].sum) & all;
		known_functions	(S.meet,all);
		known_functions	(S.kamp_talk,same(module_function(L,"xr_conditions","_kamp_talk"),"_kamp_talk",0,0x0afa624f));
	}
	if (S.meet<0)	return -1;
	if (!actor->Alive())	return 0;
	const TValue*	wounded = get(L,st,f_wounded);
	if (!wounded)	return -1;
	if (!ttisnil(wounded))	{
		const TValue*	m = get(L,wounded,f_wound_manager);
		const int	n = m ? says_nil(get(L,m,f_state)) : -1;
		if (n<0)	return -1;
		if (!n)		return 0;
	}
	CScriptActionPlanner*	planner = script_action_planner(npc);
	if (!planner || !planner->evaluator(S.enemy).evaluate() || npc->IsTalking())	return -1;
	const TValue	*zone = get(L,a,f_zone), *dialog = get(L,a,f_meet_dialog), *start = get(L,manager,f_startdialog), *use = get(L,a,f_use), *use_wpn = get(L,a,f_use_wpn);
	if (!zone || !dialog || !start || !use || !use_wpn)	return -1;
	if (!ttisnil(zone) && !empty(zone))	return -1;
	if (!ttisnil(dialog) && !(empty(dialog) && ttisnil(start)))	return -1;
	if (!harmless(use) || !harmless(use_wpn) || !harmless_all(get(L,a,f_meet_state)) || !harmless_all(get(L,a,f_meet_state_wpn)) || !harmless_all(get(L,a,f_victim)) || !harmless_all(get(L,a,f_victim_wpn)))	return -1;
	npc->DisableTalk	();
	return			0;
}

// is his section of the logic another one than the scheme's: 1, 0, -1
int		elsewhere	(lua_State* L, const TValue* a, CScriptGameObject* npc)
{
	const TValue*	st = storage_of(npc);
	const TValue	*mine = get(L,a,f_section), *now = st ? get(L,st,f_active_section) : 0;
	return			mine && now ? !luaO_rawequalObj(mine,now) : -1;
}

const UpVal*	upvalue		(const TValue* f, const char* name)
{
	const LClosure*	c = &clvalue(f)->l;
	for (int i=0; i<c->p->sizeupvalues; i++)	if (!xr_strcmp(getstr(c->p->upvalues[i]),name))	return c->upvals[i];
	return			0;
}

// evaluator_anomaly, twice a second: as long as the nearest anomaly is far enough
int		search_anomaly	(lua_State* L, const TValue* self, CScriptGameObject* npc, TValue* last, TValue* hold)
{
	if (!(xr_light_more&4))	return -1;
	const TValue*	w = get(L,self,f_wounded_eval);
	CScriptPropertyEvaluator*	wounded = w ? engine<CScriptPropertyEvaluator>(L,w) : 0;
	const UpVal*	delta = upvalue(get(L,self,f_evaluate),"rdelta");
	if (!wounded || !delta || !ttistable(delta->v))	return -1;
	if (wounded->evaluate())	return 0;
	const TValue*	mine = luaH_getnum(hvalue(delta->v),npc->ID());
	if (!ttistable(mine) || hvalue(mine)->metatable)	return -1;
	const int		top = lua_gettop(L);
	luaL_checkstack	(L,12,"anomaly");
	setobj2s		(L,L->top,mine);	L->top++;
	const TValue*	f = module_function(L,"anomaly_evader","get_nearest_anomaly");
	if (!f || !ttisfunction(f) || !clvalue(f)->c.isC)	{ lua_settop(L,top); return -1; }	// xr_pose.cpp put it there
	setobj2s		(L,L->top,f);	L->top++;
	luabind::detail::pointer_converter<luabind::detail::cpp_to_lua>().apply(L,npc);
	lua_pushnumber	(L,1000);
	int				r = -1;
	if (!lua_pcall(L,2,5,0))	{			// is there one, which, where, how far, how large
		if (!lua_toboolean(L,top+2))	r = 1;	// as it was
		else if (lua_type(L,top+5)==LUA_TNUMBER && lua_type(L,top+6)==LUA_TNUMBER)	{
			lua_pushvalue	(L,top+3);
			lua_rawget		(L,top+1);
			if (lua_type(L,-1)==LUA_TNUMBER && !(lua_tonumber(L,top+5)<lua_tonumber(L,top+6)+lua_tonumber(L,-1)+(bvalue(last) ? 1 : 0)))	r = 0;
		}
	}
	lua_settop		(L,top);
	if (r<0)		return -1;
	if (xr_fast_check!=1)	{ setnvalue(hold,double(Device.dwTimeGlobal)+500); if (!r) setbvalue(last,0); }	// both ways: the script does it
	return			r && bvalue(last);
}

int		asked		(lua_State* L, const TValue* self, int name)	// another evaluator that this one keeps
{
	const TValue*	e = get(L,self,name);
	CScriptPropertyEvaluator*	E = e ? engine<CScriptPropertyEvaluator>(L,e) : 0;
	return			E ? E->evaluate() : -1;
}

int		answer_ai	(lua_State* L, int kind, const TValue* self, CScriptGameObject* npc)
{
	switch (kind)	{
	case k_contact:	return contact(L,self,npc);
	case k_wound:	{
		const TValue*	a = get(L,self,f_a);
		const TValue*	on = a ? get(L,a,f_wounded_set) : 0;
		if (!on)		return -1;
		if (!ttisboolean(on) || !bvalue(on))	return 0;
		if (npc->critically_wounded())	return 0;
		CScriptActionPlanner*	planner = script_action_planner(npc);
		const TValue	*fight = kept(L,npc,f_wounded_fight), *state = kept(L,npc,f_wounded_state);
		if (!planner || !fight || !state)	return -1;
		if (planner->evaluator(S.enemy).evaluate() && is_text(fight,s_true))	return 0;
		const int		n = says_nil(state);
		return			n<0 ? -1 : !n;
	}
	case k_can_fight:	{
		if (npc->critically_wounded())	return 1;
		const TValue*	fight = kept(L,npc,f_wounded_fight);
		return			fight ? !is_text(fight,s_false) : -1;
	}
	case k_anomaly:	{	// between two searches, which come twice a second
		if (!S.evading)	{
			const TValue*	f = get(L,self,f_evaluate);
			if (!f || !ttisfunction(f))	return -1;
			S.evading	= upvalue(f,"laststate");
			S.evade_hold = upvalue(f,"holdtime");
			if (!S.evading || !S.evade_hold)	{ S.evading = 0; return -1; }
		}
		if (!ttistable(S.evading->v) || !ttistable(S.evade_hold->v))	return -1;
		const int		id = npc->ID();
		const TValue	*last = luaH_getnum(hvalue(S.evading->v),id), *hold = luaH_getnum(hvalue(S.evade_hold->v),id);
		if (!ttisboolean(last) || !ttisnumber(hold))	return -1;
		if (double(Device.dwTimeGlobal)>nvalue(hold))	return search_anomaly(L,self,npc,const_cast<TValue*>(last),const_cast<TValue*>(hold));
		const bool		evades = !l_isfalse(last);
		const TValue*	w = get(L,self,f_wounded_eval);
		CScriptPropertyEvaluator*	wounded = w ? engine<CScriptPropertyEvaluator>(L,w) : 0;
		return			wounded ? !wounded->evaluate() && evades : -1;
	}
	case k_idle:	{	// once he fights it stays true until another action ends it
		const TValue*	st = get(L,self,f_st);
		const TValue*	c = st ? get(L,st,f_combat) : 0;
		if (c && ttisboolean(c) && bvalue(c))	return 1;
		if (!(xr_light_more&4) || !c || !(ttisboolean(c) || ttisnil(c)))	return -1;
		const TValue*	target = get(L,st,f_target_state);
		if (!target || !ttisstring(target))	return -1;
		if (!is_text(target,s_idle))	return 0;
		static const int	parts[] = {f_movement_eval,f_animstate_eval,f_animation_eval};
		for (int i=0; i<3; i++)	{ const int n = asked(L,self,parts[i]); if (n<1) return n; }
		return			-1;			// the script looks which action he is at
	}
	case k_idle_alife:	{
		if (!npc->Alive())	return 1;
		const TValue*	st = get(L,self,f_st);
		const TValue	*life = st ? get(L,st,f_alife) : 0, *mine = storage_of(npc);
		const TValue*	section = mine ? get(L,mine,f_active_section) : 0;
		CScriptActionPlanner*	planner = script_action_planner(npc);
		if (!life || !section || ttisnil(section) || !planner)	return -1;
		if (planner->initialized() && int(planner->current_action_id())!=S.alife && !(ttisboolean(life) && !bvalue(life)))	return -1;	// it is set to false then
		return			1;
	}
	case k_end:	{
		CScriptActionPlanner*	planner = script_action_planner(npc);
		if (!planner)	return -1;
		if (!planner->initialized())	return 0;
		const int		now = int(planner->current_action_id());
		if (now==S.combat_plan || now==S.danger_plan || now==S.anomaly_plan)	return 0;
		const TValue*	st = get(L,self,f_st);
		const TValue*	c = st ? get(L,st,f_combat) : 0;
		return			c && ttisboolean(c) && !bvalue(c) ? 0 : -1;		// it is set to false then
	}
	case k_danger_now:	return int(npc->target_mental_state())==S.mental_danger;
	case k_danger:	{
		if (npc->GetBestDanger())	return -1;
		return			unset(L,self,f_danger_time) ? 0 : -1;
	}
	case k_abuse:	{
		const TValue*	a = get(L,self,f_a);
		const TValue*	m = a ? get(L,a,f_abuse_manager) : 0;
		if (!m || !ttisuserdata(m))	return -1;
		if (!S.abuse)	known_functions(S.abuse,same(get(L,m,f_update),"CAbuseManager:update",0,0x4176fe1b) & same(xr_object_field(L,m,luaS_new(L,"abused")),"CAbuseManager:abused",0,0xd54ff5bb));
		if (S.abuse<0)	return -1;
		const TValue	*value = get(L,m,f_abuse_value), *most = get(L,m,f_abuse_threshold), *last = get(L,m,f_last_update);
		if (!value || !most || !last || !ttisnumber(value) || !ttisnumber(most) || !ttisnumber(last) || nvalue(value)!=0 || !(nvalue(most)>0))	return -1;
		const_cast<TValue*>(last)->value.n = double(Device.dwTimeGlobal);
		return			0;
	}
	case k_close_combat:	{
		const TValue*	a = get(L,self,f_a);
		const int		other = a ? elsewhere(L,a,npc) : -1;
		if (other)		return other;
		const TValue*	e = get(L,self,f_is_enemy_eval);
		CScriptPropertyEvaluator*	enemy = e ? engine<CScriptPropertyEvaluator>(L,e) : 0;
		if (!enemy)		return -1;
		if (!enemy->evaluate())	return 0;
		if (!(xr_light_more&4))	return -1;
		int				n = asked(L,self,f_can_fight_eval);
		if (n<1)		return n;
		n				= asked(L,self,f_is_danger_eval);
		if (n)			return n;
		const TValue*	was = get(L,self,f_close_combat);
		if (!was || !ttisboolean(was))	return -1;
		bool			close = !!bvalue(was);
		const bool		before = close;
		CScriptGameObject*	best = npc->GetBestEnemy();
		if (!best)		return close;
		if (!close)	{
			const TValue	*a = get(L,self,f_a), *radius = a ? get(L,a,f_radius) : 0;
			if (!radius || !ttisnumber(radius))	return -1;
			close			= double(npc->Position().distance_to(npc->memory_position(*best)))<nvalue(radius);
		}
		if (close && double(Device.dwTimeGlobal)-double(npc->memory_time(*best))>20000)	close = false;
		if (close!=before && xr_fast_check!=1)	{		// both ways: the script does it
			const int		top = lua_gettop(L);
			luaL_checkstack	(L,4,"close combat");
			setobj2s		(L,L->top,self);	L->top++;
			lua_pushstring	(L,"close_combat");
			lua_pushboolean	(L,close);
			lua_settable	(L,-3);
			lua_settop		(L,top);
		}
		return			close;
	}
	case k_need_walker:	{
		const TValue*	st = xr_light_more&4 ? get(L,self,f_st) : 0;
		const int		other = st ? elsewhere(L,st,npc) : -1;
		return			other<0 ? -1 : !other;
	}
	case k_camper_end: case k_kamp_end:	{
		const TValue*	a = get(L,self,f_a);
		return			a ? elsewhere(L,a,npc) : -1;
	}
	}
	return			-1;
}

// animation:update() would do nothing: no sound, nothing to put on or off, no change of the animation under way, nobody to call back
bool	animation_rests	(lua_State* L, const TValue* self)
{
	const TValue	*sound = get(L,self,f_sound_played), *s = get(L,self,f_states), *mgr = get(L,self,f_mgr);
	animation_asked[0]++;
	if (!sound || !l_isfalse(sound) || !s || !ttistable(s) || !mgr)	return false;
	const TValue	*items = get(L,s,f_attach_items), *now = get(L,s,f_current_state), *callback = get(L,mgr,f_callback);
	if (!items || !ttistable(items) || hvalue(items)->metatable || !now || !callback)	return false;
	const Table*	t = hvalue(items);
	const int		all = t->sizearray+sizenode(t);
	for (int i=0; i<all; i++)	{
		const TValue*	v = i<t->sizearray ? &t->array[i] : gval(gnode(t,i-t->sizearray));
		if (ttisnil(v))	continue;
		const TValue*	done = ttistable(v) ? get(L,v,f_done) : 0;
		if (!done || !ttisboolean(done) || !bvalue(done))	return false;
	}
	if (!ttisnil(callback))	{
		const TValue*	f = get(L,callback,f_func);
		if (!f || !ttisnil(f))	return false;
	}
	if (!ttisnil(now))	{
		if (!ttisstring(now) || is_text(now,s_new) || is_text(now,s_wait))	return false;
		const TValue	*emerg = get(L,mgr,f_emerg), *target = get(L,s,f_target_state), *level = get(L,s,f_anim_level), *sub = get(L,mgr,f_subanim);
		if (!emerg || !target || !level || !sub || !luaO_rawequalObj(now,target))	return false;
		if (!ttisnil(emerg))	{
			const TValue*	a = get(L,emerg,f_animation);
			if (!a || (ttisboolean(a) && bvalue(a)))	return false;
		}
		if (!ttisnumber(level) || !ttisnumber(sub) || nvalue(level)!=0 || nvalue(sub)!=0)	return false;
		const TValue*	all_of = luaH_getstr(hvalue(gt(L)),luaS_new(L,"state_mgr_animation_list"));
		const TValue*	list = ttistable(all_of) ? luaH_getstr(hvalue(all_of),luaS_new(L,"animations")) : 0;
		const TValue*	one = list && ttistable(list) ? luaH_getstr(hvalue(list),rawtsvalue(now)) : 0;
		if (!one || !ttistable(one) || hvalue(one)->metatable)	return false;
		const TValue*	rnd = get(L,one,f_rnd);
		if (!rnd)		return false;
		if (!ttisnil(rnd))	{
			const TValue	*begin = get(L,s,f_begin), *idle = get(L,s,f_idle);
			if (!begin || !idle || !ttisnumber(begin) || !ttisnumber(idle) || double(Device.dwTimeGlobal)-nvalue(begin)>nvalue(idle))	return false;
		}
	}
	animation_asked[0]--;
	animation_asked[1]++;
	return			true;
}
