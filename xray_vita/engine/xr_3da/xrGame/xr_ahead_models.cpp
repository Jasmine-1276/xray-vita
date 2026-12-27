// Whoever comes near on a level is created when the actor is within the online distance, and their models were read in that frame: 14 to 330 ms (Vita,
// 2026-12-25). Now somebody who is still 40 m further away is enough: the fourth core reads the model's file and those of its textures (xrCore/xr_ahead.cpp),
// then the model is made in a frame of its own. One at a time, the nearest first. "g_ahead 0": as before
#include "pch_script.h"
#include "ai_space.h"
#include "alife_simulator.h"
#include "alife_graph_registry.h"
#include "alife_object_registry.h"
#include "game_graph.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "../Render.h"
#include "../../xrCore/xr_ahead.h"
extern bool	xr_draw_express;						// platform/src/xr_draw_core.cpp
bool		xr_draw_presenting	();
void		xr_ahead_make		();

int			xr_ahead_on	= 1;
bool		xr_model_there		(LPCSTR name);			// xrRender/ModelPool.cpp
ENGINE_API bool	xr_texture_there	(LPCSTR name);			// ResourceManager_Resources.cpp
bool		xr_ahead_fits		();						// Level_network_start_client.cpp: is there memory left
namespace {
struct face { ALife::_OBJECT_ID id; bool maker; shared_str model; };	// maker: it stays, and creates others with that model
xr_vector<face>	faces;
shared_str		model;							// what is being read. Empty: nothing
string_path		file;
xr_vector<shared_str>	parts;					// the files of its textures
bool			has_parts;
u32				looked, made_at, made, ready_at;			// ready_at: since then its files are here
float			longest;
const float		sooner	= 40.f;

void		look				()					// for the nearest that will be needed and is not there
{
	const CSE_ALifeCreatureActor*	actor = ai().alife().graph().actor();
	if (!actor)		return;
	const float		online = ai().alife().online_distance();
	const GameGraph::_LEVEL_ID	level = ai().alife().graph().level().level_id();
	float			best = online+sooner;
	int				which = -1;
	for (u32 i=0; i<faces.size(); i++)
	{
		const CSE_ALifeDynamicObject*	O = ai().alife().objects().object(faces[i].id,true);
		if (!O || (O->m_bOnline && !faces[i].maker))	continue;
		const float	away = actor->o_Position.distance_to(O->o_Position);
		if (away>=best || !ai().game_graph().valid_vertex_id(O->m_tGraphID) || ai().game_graph().vertex(O->m_tGraphID)->level_id()!=level)	continue;
		if (xr_model_there(*faces[i].model))	continue;
		best		= away;	which = int(i);
	}
	if (which<0)	return;
	model			= faces[which].model;
	parts.clear		();	has_parts = false;	ready_at = 0;
	string_path		name;
	strconcat		(sizeof(name),name,*model,".ogf");
	if ((!FS.exist(file,"$level$",name) && !FS.exist(file,"$game_meshes$",name)) || !xr_ahead_ask(file,true))
	{
		faces.erase	(faces.begin()+which);
		model		= 0;
	}
}
}
void		xr_ahead_forget		()	{ faces.clear(); model = 0; xr_ahead_drop(); looked = made = 0; longest = 0.f; }
void		xr_ahead_face		(ALife::_OBJECT_ID id, bool maker, const shared_str& name)
{
	face			f;	f.id = id;	f.maker = maker;	f.model = name;
	faces.push_back	(f);
}
void		xr_ahead_frame		()					// Level.cpp, once a frame
{
	if (!xr_ahead_on || faces.empty() || Device.dwPrecacheFrame || Device.Paused() || !ai().get_alife())	return;
	if (!model.size())
	{
		if (Device.dwTimeContinual-looked<300)	return;
		looked		= Device.dwTimeContinual;
		if (xr_ahead_fits())	look();
		return;
	}
	if (xr_model_there(*model))	{ model = 0; xr_ahead_drop(); return; }		// it was needed sooner
	const int		state = xr_ahead_state(file);
	if (state==1)	return;
	if (state==0)	{ model = 0; return; }
	if (!has_parts)
	{
		xr_vector<shared_str>	names;
		xr_ahead_textures	(file,names);
		for (u32 i=0; i<names.size(); i++)
		{
			string_path	path;
			if (xr_texture_there(*names[i]) || !FS.exist(path,"$game_textures$",*names[i],".dds"))	continue;
			const shared_str	one = path;
			if (std::find(parts.begin(),parts.end(),one)==parts.end() && xr_ahead_ask(path,false))	parts.push_back(one);
		}
		has_parts	= true;
		return;
	}
	for (u32 i=0; i<parts.size(); i++)	if (xr_ahead_state(*parts[i])==1)	return;
	if (!ready_at)	ready_at = Device.dwTimeContinual;
	xr_ahead_make	();
}
// Its buffers and textures are made by the drawing core. Through its queue that took as long as the picture it was at, up to 20 ms (33 on the PC); so they go
// before all orders (xr_draw_express). Only while that core hands a picture over it would not answer: then at the next chance, after 1.5 s anyway.
// Asked at the beginning and at the end of a frame's work
void		xr_ahead_make		()
{
	if (!ready_at || !model.size())	return;
	if (Device.dwTimeContinual-made_at<250)	return;							// not in one frame after another
	const bool		idle = !xr_draw_presenting();
	if (!idle && Device.dwTimeContinual-ready_at<1500)	return;
	if (xr_model_there(*model))	return;										// xr_ahead_frame tidies up
	made_at			= Device.dwTimeContinual;	ready_at = 0;
	const u64		began = CPU::QPC();
	xr_draw_express	= true;
	IRender_Visual*	V = ::Render->model_Create(*model);
	xr_draw_express	= false;
	::Render->model_Delete	(V,FALSE);
	const float		took = float(CPU::QPC()-began)*1000.f/float(CPU::qpc_freq);
	longest			= _max(longest,took);
	Msg				("* [ahead] %s and %u textures: made in %.1f ms%s; %u so far, longest %.1f ms; %u files read, %u used, waited %.1f ms",*model,u32(parts.size()),took,idle?"":" (drawing core busy)",++made,longest,xr_ahead_read,xr_ahead_taken,xr_ahead_waited/1000.f);
	model			= 0;
	xr_ahead_drop	();
}
