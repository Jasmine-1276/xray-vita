////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_monster_brain.cpp
//	Created 	: 06.10.2005
//  Modified 	: 22.11.2005
//	Author		: Dmitriy Iassenev
//	Description : ALife monster brain class
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "alife_monster_brain.h"
#include "object_broker.h"
#include "xrServer_Objects_ALife_Monsters.h"

#ifdef XRGAME_EXPORTS
#	include "alife_monster_movement_manager.h"
#	include "alife_monster_detail_path_manager.h"
#	include "alife_monster_patrol_path_manager.h"
#	include "ai_space.h"
#	include "ef_storage.h"
#	include "ef_primary.h"
#	include "alife_simulator.h"
#	include "alife_graph_registry.h"
#	include "movement_manager_space.h"
#	include "alife_smart_terrain_registry.h"
#	include "alife_time_manager.h"
#	include "date_time.h"
#	ifdef DEBUG
#		include "Level.h"
#		include "map_location.h"
#		include "map_manager.h"
#	endif
#endif

#define MAX_ITEM_FOOD_COUNT			3
#define MAX_ITEM_MEDIKIT_COUNT		3
#define MAX_AMMO_ATTACH_COUNT		10

CALifeMonsterBrain::CALifeMonsterBrain		(object_type *object)
{
	VERIFY							(object);
	m_object						= object;
	m_last_search_time				= 0;
	m_smart_terrain					= 0;
#ifdef XR_PORT
	m_search_next					= m_search_id = 0xffff;
	m_search_value					= 0;
#endif

#ifdef XRGAME_EXPORTS
	m_movement_manager				= xr_new<CALifeMonsterMovementManager>(object);
#endif
	
#ifdef XRGAME_EXPORTS
	u32								hours,minutes,seconds;
	sscanf							(pSettings->r_string(this->object().name(),"smart_terrain_choose_interval"),"%d:%d:%d",&hours,&minutes,&seconds);
	m_time_interval					= (u32)generate_time(1,1,1,hours,minutes,seconds);
#endif

	m_can_choose_alife_tasks		= true;
}

CALifeMonsterBrain::~CALifeMonsterBrain			()
{
#ifdef XRGAME_EXPORTS
	xr_delete						(m_movement_manager);
#endif
}

void CALifeMonsterBrain::on_state_write		(NET_Packet &packet)
{
}

void CALifeMonsterBrain::on_state_read		(NET_Packet &packet)
{
}

#ifdef XRGAME_EXPORTS

bool CALifeMonsterBrain::perform_attack		()
{
	return							(false);
}

ALife::EMeetActionType CALifeMonsterBrain::action_type	(CSE_ALifeSchedulable *tpALifeSchedulable, const int &iGroupIndex, const bool &bMutualDetection)
{
	return							(ALife::eMeetActionTypeIgnore);
}

void CALifeMonsterBrain::on_register			()
{
}

void CALifeMonsterBrain::on_unregister		()
{
}

void CALifeMonsterBrain::on_location_change	()
{
}

IC_KEPT	CSE_ALifeSmartZone &CALifeMonsterBrain::smart_terrain	()
{
	VERIFY							(object().m_smart_terrain_id != 0xffff);
	if (m_smart_terrain && (object().m_smart_terrain_id == m_smart_terrain->ID))
		return						(*m_smart_terrain);

	m_smart_terrain					= ai().alife().smart_terrains().object(object().m_smart_terrain_id);
	VERIFY							(m_smart_terrain);
	return							(*m_smart_terrain);
}

void CALifeMonsterBrain::process_task			()
{
	CALifeSmartTerrainTask			*task = smart_terrain().task(&object());
	THROW3							(task,"smart terrain returned nil task, while npc is registered in it",smart_terrain().name_replace());
	movement().path_type			(MovementManager::ePathTypeGamePath);
	movement().detail().target		(*task);
}

#ifdef XR_PORT
int		xr_search_part	= 1;		// "g_search_part": 0 all at once, more than 1: so many terrains at a time, then compared with all at once
static u32	xr_search_checks[2];
u16		xr_search_object	= 0xffff;	// the distant creature that is in the middle of it
#endif
void CALifeMonsterBrain::select_task			()
{
	if (object().m_smart_terrain_id != 0xffff)
		return;

	if (!can_choose_alife_tasks())
		return;

#ifdef XR_PORT
	// Each of some 130 smart terrains is asked by script whether it takes this one: 18 to 59 ms at once on the Vita, 76 times a minute. Now it is 2 ms a frame;
	// meanwhile no other distant creature has its turn (alife_schedule_registry_inline.h), and in the end the best one is asked again, as others may have come
	if (xr_search_part || xr_searching())	{
		const u64						began = CPU::QPC();
		int								asked = 0;
		typedef CALifeSmartTerrainRegistry::OBJECTS::const_iterator	iterator;
		if (!xr_searching())	{
			const ALife::_TIME_ID		now = ai().alife().time_manager().game_time();
			if (m_last_search_time + m_time_interval > now)
				return;
			m_last_search_time			= now;
			m_search_next				= 0;
			m_search_id					= 0xffff;
			m_search_value				= flt_min;
		}
		const CALifeSmartTerrainRegistry::OBJECTS	&all = ai().alife().smart_terrains().objects();
		object().m_smart_terrain_id		= m_search_id;		// the scripts may look at it
		for (iterator i = all.lower_bound(m_search_next); i != all.end(); ++i) {
			if (xr_search_part==1 ? (xr_fixed ? asked++ >= 7 : (CPU::QPC() - began)*1000 > CPU::qpc_freq*2) : xr_search_part && asked++ >= xr_search_part)	{
				m_search_next			= (*i).first;
				object().m_smart_terrain_id	= 0xffff;
				return;
			}
			if (!(*i).second->enabled(&object()))
				continue;
			const float					value = (*i).second->suitable(&object());
			if (value > m_search_value) {
				m_search_value			= value;
				m_search_id				= (*i).second->ID;
				object().m_smart_terrain_id	= m_search_id;
			}
		}
		m_search_next					= 0xffff;
		if (xr_search_part > 1)	{		// a test: the same as all at once?
			float						value = flt_min;
			u16							id = 0xffff;
			object().m_smart_terrain_id	= 0xffff;
			for (iterator i = all.begin(); i != all.end(); ++i)
				if ((*i).second->enabled(&object()))	{
					const float			v = (*i).second->suitable(&object());
					if (v > value)		{ value = v; id = (*i).second->ID; object().m_smart_terrain_id = id; }
				}
			xr_search_checks[0]++;
			if (id != m_search_id)		{ xr_search_checks[1]++; Msg("! [search] %s: %d in parts, %d at once",object().name_replace(),m_search_id,id); }
			if (!(xr_search_checks[0]%5))	Msg("* [search] %u in parts and at once, %u different",xr_search_checks[0],xr_search_checks[1]);
			object().m_smart_terrain_id	= m_search_id;
		}
		if (m_search_id == 0xffff)
			return;
		iterator						best = all.find(m_search_id);
		if (best == all.end() || !(*best).second->enabled(&object()))	{
			object().m_smart_terrain_id	= 0xffff;			// tried again after the usual time
			return;
		}
		smart_terrain().register_npc	(&object());
		m_last_search_time				= 0;
		return;
	}
#endif
	ALife::_TIME_ID					current_time = ai().alife().time_manager().game_time();

	if (m_last_search_time + m_time_interval > current_time)
		return;

	m_last_search_time				= current_time;

	float							best_value = flt_min;
	CALifeSmartTerrainRegistry::OBJECTS::const_iterator	I = ai().alife().smart_terrains().objects().begin();
	CALifeSmartTerrainRegistry::OBJECTS::const_iterator	E = ai().alife().smart_terrains().objects().end();
	for ( ; I != E; ++I) {
		if (!(*I).second->enabled(&object()))
			continue;

		float						value = (*I).second->suitable(&object());
		if (value > best_value) {
			best_value				= value;
			object().m_smart_terrain_id	= (*I).second->ID;
		}
	}

	if (object().m_smart_terrain_id != 0xffff) {
		smart_terrain().register_npc	(&object());
		m_last_search_time				= 0;
	}
}

void CALifeMonsterBrain::update				()
{
#if 0//def DEBUG
	if (!Level().MapManager().HasMapLocation("debug_stalker",object().ID)) {
		CMapLocation				*map_location = 
			Level().MapManager().AddMapLocation(
				"debug_stalker",
				object().ID
			);

		map_location->SetHint		(object().name_replace());
	}
#endif

	select_task						();
#ifdef XR_PORT
	if (xr_searching())				{ xr_search_object = object().ID; return; }		// goes on in the next frame
#endif
	
	if (object().m_smart_terrain_id != 0xffff)
		process_task				();
	else
		default_behaviour			();

	movement().update				();
}

void CALifeMonsterBrain::default_behaviour	()
{
	movement().path_type			(MovementManager::ePathTypeNoPath);
}

void CALifeMonsterBrain::on_switch_online	()
{
	movement().on_switch_online		();
}

void CALifeMonsterBrain::on_switch_offline	()
{
	movement().on_switch_offline	();
}

#endif // XRGAME_EXPORTS