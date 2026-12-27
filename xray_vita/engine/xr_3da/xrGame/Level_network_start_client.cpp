#include "StdAfx.h"
#include "../ResourceManager.h"
#include "HUDManager.h"
#include "PHDynamicData.h"
#include "Physics.h"
#include "Level.h"
#include "../x_ray.h"
#include "../IGame_Persistent.h"
#include "PhysicsGamePars.h"
#include "ai_space.h"

extern	pureFrame*				g_pNetProcessor;

BOOL CLevel::net_Start_client	( LPCSTR options )
{
	return FALSE;
}
#include "string_table.h"
bool	CLevel::net_start_client1				()
{
	pApp->LoadBegin	();
	// name_of_server
	string64					name_of_server = "";
//	strcpy						(name_of_server,*m_caClientOptions);
	if (strchr(*m_caClientOptions, '/'))
		strncpy(name_of_server,*m_caClientOptions, strchr(*m_caClientOptions, '/')-*m_caClientOptions);

	if (strchr(name_of_server,'/'))	*strchr(name_of_server,'/') = 0;

	// Startup client
	string256					temp;
	sprintf_s						(temp,"%s %s",
								CStringTable().translate("st_client_connecting_to").c_str(), name_of_server);

	g_pGamePersistent->LoadTitle				(temp);
	return true;
}

#include "xrServer.h"

bool	CLevel::net_start_client2				()
{
	if(psNET_direct_connect)
	{
		Server->create_direct_client();
	}

	connected_to_server = Connect2Server(*m_caClientOptions);
	
	return true;
}

bool	CLevel::net_start_client3				()
{
	if(connected_to_server){
		LPCSTR					level_name = NULL;
		if(psNET_direct_connect)
		{
			level_name	= ai().get_alife() ? *name() : Server->level_name( Server->GetConnectOptions() ).c_str();
		}else
			level_name	= ai().get_alife() ? *name() : net_SessionName	();

		// Determine internal level-ID
		int						level_id = pApp->Level_ID(level_name);
		if (level_id<0)	{
			Disconnect			();
			pApp->LoadEnd		();
			connected_to_server = FALSE;
			m_name				= level_name;
			m_connect_server_err = xrServer::ErrNoLevel;
			return				false;
		}
		pApp->Level_Set			(level_id);
		m_name					= level_name;
		// Load level
		R_ASSERT2				(Load(level_id),"Loading failed.");

	}
	return true;
}

bool	CLevel::net_start_client4				()
{
	if(connected_to_server){
		// Begin spawn
		g_pGamePersistent->LoadTitle		("st_client_spawning");

		// Send physics to single or multithreaded mode
		LoadPhysicsGameParams				();
		ph_world							= xr_new<CPHWorld>();
		ph_world->Create					();

		// Send network to single or multithreaded mode
		// *note: release version always has "mt_*" enabled
		Device.seqFrameMT.Remove			(g_pNetProcessor);
		Device.seqFrame.Remove				(g_pNetProcessor);
		if (psDeviceFlags.test(mtNetwork))	Device.seqFrameMT.Add	(g_pNetProcessor,REG_PRIORITY_HIGH	+ 2);
		else								Device.seqFrame.Add		(g_pNetProcessor,REG_PRIORITY_LOW	- 2);

		if(!psNET_direct_connect)
		{
			// Waiting for connection/configuration completition
			CTimer	timer_sync	;	timer_sync.Start	();
			while	(!net_isCompleted_Connect())	Sleep	(5);
			Msg		("* connection sync: %d ms", timer_sync.GetElapsed_ms());
			while	(!net_isCompleted_Sync())	{ ClientReceive(); Sleep(5); }
		}

		while(!game_configured)			
		{ 
			ClientReceive(); 
			if(Server)
				Server->Update()	;
			Sleep(5); 
		}
/*
		if(psNET_direct_connect)
		{
			ClientReceive(); 
			if(Server)
					Server->Update()	;
			Sleep(5);
		}else

			while(!game_configured)			
			{ 
				ClientReceive(); 
				if(Server)
					Server->Update()	;
				Sleep(5); 
			}
*/
		}
	return true;
}

bool	CLevel::net_start_client5				()
{
	if(connected_to_server){
		// HUD

		// Textures
		if	(!g_dedicated_server)
		{
			pHUD->Load							();
			g_pGamePersistent->LoadTitle				("st_loading_textures");
			Device.Resources->DeferredLoad		(FALSE);
			Device.Resources->DeferredUpload	();
			LL_CheckTextures					();
		}
	}
	return true;
}

#ifdef XR_PORT
#include "alife_simulator.h"
#include "alife_registry_container.h"
#include "alife_registry_wrappers.h"
#include "alife_graph_registry.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife.h"
#include "game_graph.h"
#include "character_community.h"
#include "character_info.h"
#include "specific_character.h"
#include "game_cl_single.h"
extern ESingleGameDifficulty g_SingleGameDifficulty;
// An anomaly makes its artefacts while the game runs, and the first of a kind was read then, with its textures: 0.24 s in one frame on the Vita. So every
// kind that the anomalies of this level can make is read with the level. The pool keeps the model, and the first artefact of the kind takes it from there.
// The same for what death_manager.script can put into the pockets of the dead: misc\\death_generic.ltx has the chance for each community, how much of
// it there is on this level, and how many by difficulty; what is 0 in one of them never comes
static float	xr_most_of			(LPCSTR numbers)		// "1, 3": 3
{
	string64				one;
	float					most = 0.f;
	for (int i=0, n=_GetItemCount(numbers); i<n; i++)	most = _max(most,float(atof(_GetItem(numbers,i,one))));
	return					(most);
}
static void	xr_loot_models		(const xr_set<shared_str> &communities, xr_set<shared_str> &models)
{
	string_path				file;
	if (!FS.exist(file,"$game_config$","misc\\death_generic.ltx"))	return;
	CInifile				loot(file);
	string64				count;
	sprintf_s				(count,"item_count_%d",int(g_SingleGameDifficulty));
	LPCSTR					level = loot.section_exist(Level().name()) ? *Level().name() : "default";
	if (!loot.section_exist(level) || !loot.section_exist(count))	return;
	for (xr_set<shared_str>::const_iterator C=communities.begin(); C!=communities.end(); ++C)	{
		if (!loot.section_exist(*C))	continue;
		CInifile::Sect		&items = loot.r_section(*C);
		for (CInifile::SectCIt I=items.Data.begin(); I!=items.Data.end(); ++I)	{
			LPCSTR			item = *(*I).first;
			if (!*(*I).second || atof(*(*I).second)<=0.)	continue;
			if (!loot.line_exist(level,item) || loot.r_float(level,item)<=0.f)	continue;
			if (!loot.line_exist(count,item) || xr_most_of(loot.r_string(count,item))<=0.f)	continue;
			if (pSettings->section_exist(item) && pSettings->line_exist(item,"visual"))	models.insert(pSettings->r_string(item,"visual"));
		}
	}
}
void						xr_gl_fit		();				// d3d9_gl.cpp: fewer MB for the larger versions of textures if GL has little memory left
extern ENGINE_API bool	xr_profile;
// Everybody who can show up on this level: who is on it, who its respawners can make, and the phantoms. Whom the game has not yet given a face
// gets one by chance, from his class (CSE_ALifeTraderAbstract::specific_character): then every face that the same rules allow. The first number of an
// entry is how far away the nearest who can have it is: the nearest are read first, for the case that the memory does not suffice for all
typedef xr_map<shared_str,float>	xr_faces;
static void	xr_face				(xr_faces &faces, LPCSTR visual, float away)
{
	if (!visual || !*visual)	return;
	string_path				name;
	strcpy_s				(name,visual);
	strlwr					(name);
	if (strext(name))		*strext(name) = 0;
	const shared_str		key = name;
	xr_faces::iterator		I = faces.find(key);
	if (I==faces.end())		faces.insert(mk_pair(key,away));
	else if (away<I->second)	I->second = away;
}
struct xr_character { shared_str id, visual; xr_vector<CHARACTER_CLASS> classes; int rank, reputation; bool by_default; };
static void	xr_profile_faces	(xr_faces &faces, const shared_str &profile, float away, xr_vector<xr_character> &all)
{
	if (!profile.size())	return;
	CCharacterInfo			info;
	info.Load				(profile);
	const shared_str		one = info.xr_character_id();
	if (one.size())			{ CSpecificCharacter c; c.Load(one); xr_face(faces,c.Visual(),away); return; }
	if (all.empty())
		for (int i=0; i<=CSpecificCharacter::GetMaxIndex(); i++)	{
			CSpecificCharacter	c;
			xr_character		x;
			x.id				= CSpecificCharacter::IndexToId(i);
			c.Load				(x.id);
			if (c.xr_no_random())	continue;
			x.visual			= c.Visual();
			x.classes			= c.xr_classes();
			x.rank				= c.Rank();
			x.reputation		= c.Reputation();
			x.by_default		= c.xr_by_default();
			all.push_back		(x);
		}
	const CHARACTER_CLASS	wanted = info.xr_class();
	bool					found = false;
	for (int by_default=0; by_default<2 && !found; by_default++)		// those by default only when no other fits, as there
		for (u32 i=0; i<all.size(); i++)	{
			const xr_character	&x = all[i];
			if (wanted.size() && std::find(x.classes.begin(),x.classes.end(),wanted)==x.classes.end())	continue;
			if (by_default)		{ if (x.by_default) xr_face(faces,*x.visual,away); continue; }
			if (info.xr_rank()!=NO_RANK && _abs(x.rank-info.xr_rank())>=10)	continue;						// RANK_DELTA
			if (info.xr_reputation()!=NO_REPUTATION && _abs(x.reputation-info.xr_reputation())>=10)	continue;	// REPUTATION_DELTA
			if (ai().alife().registry(specific_characters).object(x.id,true))	continue;						// somebody has it already
			xr_face				(faces,*x.visual,away);
			found				= true;
		}
}
static void	xr_section_faces	(xr_faces &faces, LPCSTR section, float away, xr_vector<xr_character> &all)
{
	if (!pSettings->section_exist(section))	return;
	if (pSettings->line_exist(section,"character_profile"))	xr_profile_faces(faces,pSettings->r_string(section,"character_profile"),away,all);
	else if (pSettings->line_exist(section,"visual"))		xr_face(faces,pSettings->r_string(section,"visual"),away);
	if (pSettings->line_exist(section,"Max_Phantoms_Count") && pSettings->section_exist("psy_dog_phantom") && pSettings->line_exist("psy_dog_phantom","visual"))
		xr_face				(faces,pSettings->r_string("psy_dog_phantom","visual"),away);
}
static void	xr_phantom_faces	(xr_faces &faces, CInifile &ini, float away)		// sr_psy_antenna.script: a section of that name makes them
{
	bool					has = false;
	for (CInifile::RootIt S=ini.sections().begin(); S!=ini.sections().end() && !has; ++S)
		has					= strstr(*(*S)->Name,"sr_psy_antenna") && ini.line_exist(*(*S)->Name,"phantom_prob");
	if (!has || !pSettings->section_exist("m_phantom") || !pSettings->line_exist("m_phantom","visuals"))	return;
	LPCSTR					list = pSettings->r_string("m_phantom","visuals");
	string_path				one;
	for (int i=0, n=_GetItemCount(list); i<n; i++)	xr_face(faces,_GetItem(list,i,one),away);
}
static void	xr_npc_faces		(xr_faces &faces, CSE_ALifeDynamicObject *object, float away, xr_vector<xr_character> &all)
{
	CSE_ALifeCreatureAbstract	*creature = smart_cast<CSE_ALifeCreatureAbstract*>(object);
	if (creature)	{
		if (smart_cast<CSE_ALifeCreatureActor*>(object))	return;
		CSE_ALifeTraderAbstract	*person = smart_cast<CSE_ALifeTraderAbstract*>(object);
		if (person && !person->m_SpecificCharacter.size())	xr_profile_faces(faces,person->character_profile(),away,all);
		else				xr_face(faces,creature->get_visual(),away);
		if (pSettings->line_exist(object->s_name,"Max_Phantoms_Count"))	xr_section_faces(faces,*object->s_name,away,all);
		return;
	}
	if (!object->m_ini_string.size() || !(strstr(*object->m_ini_string,"[respawn]") || strstr(*object->m_ini_string,"[logic]") || strstr(*object->m_ini_string,"sr_psy_antenna")))	return;
	IReader					text(const_cast<char*>(*object->m_ini_string),int(object->m_ini_string.size()));
	CInifile				ini(&text,FS.get_path("$game_config$")->m_Path);	// not spawn_ini(): that stays in the memory
	xr_phantom_faces		(faces,ini,away);
	if (ini.section_exist("logic") && ini.line_exist("logic","cfg"))	{
		string_path			file;
		if (FS.exist(file,"$game_config$",ini.r_string("logic","cfg")))	{ CInifile logic(file); xr_phantom_faces(faces,logic,away); }
	}
	if (!ini.section_exist("respawn") || !ini.line_exist("respawn","respawn_section"))	return;
	LPCSTR					list = ini.r_string("respawn","respawn_section");	// name, chance, name, chance; a chance may be missing
	string256				one;
	for (int i=0, n=_GetItemCount(list); i<n; i++)	{
		_GetItem			(list,i,one);
		if (char *more = strchr(one,'|'))	*more = 0;
		_Trim				(one);
		if (pSettings->section_exist(one) && pSettings->line_exist(one,"class") && pSettings->line_exist(one,"species"))
			xr_section_faces	(faces,one,away,all);
	}
}
// Things: barrels, chests, weapons with what is seen of them in the hands and their ammunition, and what is cut off a dead animal. They took 14 to 120 ms
// each when they came near (Vita, 2026-12-25)
static void	xr_section_visual	(xr_faces &faces, LPCSTR section, LPCSTR line, float away)	// the visual of the section that is named there, or of several
{
	if (!pSettings->line_exist(section,line))	return;
	LPCSTR					list = pSettings->r_string(section,line);
	string256				one;
	for (int i=0, n=list ? _GetItemCount(list) : 0; i<n; i++)	{
		_GetItem			(list,i,one);
		if (*one && pSettings->section_exist(one) && pSettings->line_exist(one,"visual"))	xr_face(faces,pSettings->r_string(one,"visual"),away);
	}
}
static void	xr_thing_faces		(xr_faces &faces, CSE_ALifeDynamicObject *object, float away)
{
	LPCSTR					section = *object->s_name;
	if (!pSettings->section_exist(section))	return;
	xr_section_visual		(faces,section,"Spawn_Inventory_Item_Section",away);
	if (smart_cast<CSE_ALifeCreatureAbstract*>(object))	return;
	CSE_Visual				*seen = object->visual();
	if (seen)				xr_face(faces,seen->get_visual(),away);
	xr_section_visual		(faces,section,"hud",away);
	xr_section_visual		(faces,section,"ammo_class",away);
	xr_section_visual		(faces,section,"grenade_class",away);
}
#ifdef __vita__
unsigned					xr_heap_unused	();				// app/spare_memory.cpp
void						xr_gl_unused	(unsigned &main, unsigned &video);	// app/game_main.cpp
#endif
int							xr_npc_ahead	= 1;			// "g_npc_ahead": 0: read each when it appears, as before
int							xr_npc_room		= 12;			// "g_npc_room", MB of the heap that stay free while reading them. With 20 not one was read in the Cordon
// "g_npc_most": this many at most while loading, if the rest are read ahead (xr_ahead_models.cpp). With all 203 of the Cordon GL's main memory had 0.2 MB left
// and the walk through it ran at 29 instead of 35 fps (2026-12-25, both on the Vita)
int							xr_npc_most		= 90;
extern int					xr_ahead_on;
bool		xr_npc_fits		()
{
#ifdef __vita__
	unsigned				main, video;
	xr_gl_unused			(main,video);
	return					(xr_heap_unused()>(u32(xr_npc_room)<<20) && main+video>(4u<<20));
#else
	return					(true);
#endif
}
bool		xr_ahead_fits	()								// less than for the above: whoever comes near gets their model anyway, only later and in one long frame
{
#ifdef __vita__
	unsigned				main, video;
	xr_gl_unused			(main,video);
	return					(xr_heap_unused()>(8u<<20) && main+video>(2u<<20));
#else
	return					(true);
#endif
}
static bool	xr_nearer		(const std::pair<float,shared_str> &a, const std::pair<float,shared_str> &b)	{ return a.first<b.first; }
// Called in each frame (Level.cpp), does it once: in the last frames before the picture appears. Before them 21 MB of the level's geometry are in the heap
// (guests_go_home in d3d9_gl.cpp), and on Radar only one model of 36 had room
static bool					xr_npc_wait		= false;
void						xr_ahead_forget	();				// xr_ahead_models.cpp
void						xr_ahead_face	(ALife::_OBJECT_ID id, bool maker, const shared_str &name);
void						xr_npcs_ahead	()
{
	if (!xr_npc_wait || Device.dwPrecacheFrame>2)	return;
	xr_npc_wait				= false;
	if (!ai().get_alife())	return;
	const u64				began = CPU::QPC();
	const GameGraph::_LEVEL_ID	level = ai().alife().graph().level().level_id();
	const CSE_ALifeCreatureActor	*actor = ai().alife().graph().actor();
	xr_faces				faces;
	xr_ahead_forget			();
	xr_vector<xr_character>	characters;
	u32						levels_people = 0;
	const CALifeObjectRegistry::OBJECT_REGISTRY	&all = ai().alife().objects().objects();
	for (CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator I=all.begin(); I!=all.end(); ++I)	{
		CSE_ALifeDynamicObject	*object = (*I).second;
		if (!ai().game_graph().valid_vertex_id(object->m_tGraphID) || ai().game_graph().vertex(object->m_tGraphID)->level_id()!=level)	continue;
		const float			away = actor ? actor->o_Position.distance_to(object->o_Position) : 0.f;
		xr_faces			own;
		xr_npc_faces		(own,object,away,characters);
		const bool			maker = !own.empty() && !smart_cast<CSE_ALifeCreatureAbstract*>(object);
		xr_thing_faces		(own,object,away);
		if (object!=actor)
			for (xr_faces::iterator F=own.begin(); F!=own.end(); ++F)	{ xr_face(faces,*F->first,away); xr_ahead_face(object->ID,maker,F->first); }
		if (smart_cast<CSE_ALifeCreatureAbstract*>(object) && object!=actor)	levels_people++;
	}
	xr_gl_fit				();
	xr_vector<std::pair<float,shared_str> >	order;
	for (xr_faces::iterator I=faces.begin(); I!=faces.end(); ++I)	order.push_back(std::make_pair(I->second,I->first));
	std::sort				(order.begin(),order.end(),xr_nearer);
	u32						done = 0;
	u32						most = xr_ahead_on ? u32(xr_npc_most) : u32(-1);
#ifndef __vita__
	if (getenv("XR_NPCS"))	most = atoi(getenv("XR_NPCS"));	// tests: as if the memory sufficed for that many
#endif
	for (; done<order.size() && done<most && xr_npc_fits(); done++)	{
		string_path			file, name;
		strconcat			(sizeof(name),name,*order[done].second,".ogf");
		if (!FS.exist(file,"$level$",name) && !FS.exist(file,"$game_meshes$",name))	{ Msg("! no such model: %s",name); continue; }
		IRender_Visual		*V = ::Render->model_Create(*order[done].second);
		::Render->model_Delete	(V,FALSE);
		if (xr_profile)		Msg("*   ready: %s, nearest %.0f m",*order[done].second,order[done].first);
	}
	Msg						("* people, creatures and things: %u living on the level, %u models, %u read, ready after %.0f ms",levels_people,u32(order.size()),done,float(CPU::QPC()-began)*1000.f/float(CPU::qpc_freq));
}
// All artefacts there are, with what is seen of them in the hands (the user's wish, 2026-12-25: none may be read in play, they took up to 490 ms each).
// Anomalies, the dead, stashes and scripts drop them by rules of their own, which mods change: so not only those of this level. 27 models
static void	xr_artefact_models	(xr_set<shared_str> &models)
{
	CInifile::Root			&all = pSettings->sections();
	for (CInifile::RootIt I=all.begin(); I!=all.end(); ++I)	{
		LPCSTR				section = *(*I)->Name;
		if (strncmp(section,"af_",3) || !pSettings->line_exist(section,"class") || !pSettings->line_exist(section,"visual"))	continue;
		models.insert		(pSettings->r_string(section,"visual"));
		if (!pSettings->line_exist(section,"hud"))	continue;
		LPCSTR				hud = pSettings->r_string(section,"hud");
		if (hud && *hud && pSettings->section_exist(hud) && pSettings->line_exist(hud,"visual"))	models.insert(pSettings->r_string(hud,"visual"));
	}
}
static void	xr_models_ahead	()
{
	if (!ai().get_alife())	return;
	xr_set<shared_str>		artefacts;
	xr_artefact_models		(artefacts);
	const u64				first = CPU::QPC();
	u32						of_all = 0;
	xr_gl_fit				();
	for (xr_set<shared_str>::iterator I=artefacts.begin(); I!=artefacts.end(); ++I)	{
		string_path			file, name;
		strcpy_s			(name,**I);
		if (!strext(name))	strcat_s(name,".ogf");
		if (!FS.exist(file,"$game_meshes$",name))	{ Msg("! no such model: %s",name); continue; }
		IRender_Visual		*V = ::Render->model_Create(**I);
		::Render->model_Delete	(V,FALSE);
		of_all++;
	}
	Msg						("* artefacts: %u models are in memory, %.0f ms",of_all,float(CPU::QPC()-first)*1000.f/float(CPU::qpc_freq));
	const u64				began = CPU::QPC();
	const GameGraph::_LEVEL_ID	level = ai().alife().graph().level().level_id();
	xr_set<shared_str>		zones, models, communities;
	const CALifeObjectRegistry::OBJECT_REGISTRY	&all = ai().alife().objects().objects();
	for (CALifeObjectRegistry::OBJECT_REGISTRY::const_iterator I=all.begin(); I!=all.end(); ++I)	{
		const CSE_ALifeDynamicObject	*object = (*I).second;
		if (!ai().game_graph().valid_vertex_id(object->m_tGraphID) || ai().game_graph().vertex(object->m_tGraphID)->level_id()!=level)	continue;
		const CSE_ALifeTraderAbstract	*person = smart_cast<const CSE_ALifeTraderAbstract*>(object);	// not specific_character(): that would choose one
		if (person && person->m_community_index!=NO_COMMUNITY_INDEX && smart_cast<const CSE_ALifeHumanAbstract*>(object))	communities.insert(person->CommunityName());
		if (!zones.insert(object->s_name).second)	continue;
		LPCSTR				section = *object->s_name;
		if (!pSettings->line_exist(section,"spawn_blowout_artefacts") || !pSettings->r_bool(section,"spawn_blowout_artefacts") || !pSettings->line_exist(section,"artefacts"))	continue;
		LPCSTR				list = pSettings->r_string(section,"artefacts");		// name, probability, name, probability
		string512			name;
		for (int i=0, n=_GetItemCount(list); i+1<n; i+=2)	{
			if (atof(_GetItem(list,i+1,name))<=0.)	continue;
			_GetItem		(list,i,name);
			if (pSettings->section_exist(name) && pSettings->line_exist(name,"visual"))	models.insert(pSettings->r_string(name,"visual"));
		}
	}
	const u32				of_zones = u32(models.size());
	xr_loot_models			(communities,models);
	for (xr_set<shared_str>::iterator I=models.begin(); I!=models.end(); ++I)	{
		IRender_Visual		*V = ::Render->model_Create(**I);
		::Render->model_Delete	(V,FALSE);
		if (xr_profile)			Msg("*   ready: %s",**I);
	}
	Msg						("* things that may appear: %u models of anomalies, %u with what %u communities may carry, ready after %.0f ms",of_zones,u32(models.size()),u32(communities.size()),float(CPU::QPC()-began)*1000.f/float(CPU::qpc_freq));
	xr_npc_wait				= xr_npc_ahead!=0;
}
#endif

bool	CLevel::net_start_client6				()
{
#ifdef XR_PORT
	if (connected_to_server)	xr_models_ahead();
#endif
	if(connected_to_server){
		// Sync
		if(g_hud)
			g_hud->OnConnected				();


		g_pGamePersistent->LoadTitle		("st_client_synchronising");
		Device.PreCache						(30);
		net_start_result_total				= TRUE;
	}else{
		net_start_result_total				= FALSE;
	}

	pApp->LoadEnd							(); 
	return true;
}