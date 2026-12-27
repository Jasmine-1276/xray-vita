////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_schedule_registry.h
//	Created 	: 15.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife schedule registry
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "safe_map_iterator.h"
#include "xrServer_Objects_ALife.h"
#include "ai_debug.h"
#include "profiler.h"
#ifdef XR_PORT
#include "../../xrCore/xr_slow.h"
#endif

#ifdef XR_PORT
extern u16	xr_search_object;	// alife_monster_brain.cpp
#endif
class CALifeScheduleRegistry : public CSafeMapIterator<ALife::_OBJECT_ID,CSE_ALifeSchedulable,std::less<ALife::_OBJECT_ID>,false> {
private:
	struct CUpdatePredicate {
		u32								m_count;
		mutable u32						m_current;
#ifdef XR_PORT
		// The others wait for the next time: single updates took 16 ms and more on the Vita, ten of them in one go
		u64								m_began;
		IC	bool	time_over			() const	{	return ((xr_fixed_all?xr_clock():CPU::QPC())-m_began)*1000>CPU::qpc_freq*3;	}	// 3 ms
#endif

		IC			CUpdatePredicate	(const u32 &count)
		{
			m_count						= count;
			m_current					= 0;
#ifdef XR_PORT
			m_began						= xr_fixed_all?xr_clock():CPU::QPC();
#endif
		}

		IC	bool	operator()			(_iterator &i, u64 cycle_count, bool) const
		{
			if ((*i).second->m_schedule_counter	== cycle_count)
				return					(false);

			if (m_current >= m_count)
				return					(false);
#ifdef XR_PORT
			if (m_current && (xr_fixed && !xr_fixed_all ? m_current>=8 : time_over()))	// "-fixed": as many each time, whatever the clock says
				return					(false);
			if (m_current && xr_search_object!=0xffff)
				return					(false);
#endif

			++m_current;
			(*i).second->m_schedule_counter	= cycle_count;

			return						(true);
		}

		IC	void	operator()			(_iterator &i, u64 cycle_count) const
		{
			START_PROFILE("ALife/scheduled/update")
#ifdef XR_PORT
			extern void		xr_alife_begin		();							// alife_update_manager.cpp
			extern void		xr_alife_updated	(LPCSTR name, u64 ticks);
			extern ENGINE_API bool	xr_profile;
			if (xr_profile || xr_slow)	{
				string128		name;	// the object can be gone after its update
				strncpy			(name,(*i).second->base()->name_replace(),sizeof(name)-1);	name[sizeof(name)-1] = 0;
				xr_alife_begin	();
				const u64		began	= CPU::QPC();
				(*i).second->update	();
				xr_alife_updated	(name,CPU::QPC()-began);
			} else
				(*i).second->update	();
#else
			(*i).second->update			();
#endif
			STOP_PROFILE
		}
	};

protected:
	typedef CSafeMapIterator<ALife::_OBJECT_ID,CSE_ALifeSchedulable,std::less<ALife::_OBJECT_ID>,false> inherited;

protected:
	u32		m_objects_per_update;

public:
	IC								CALifeScheduleRegistry	();
	virtual							~CALifeScheduleRegistry	();
			void					add						(CSE_ALifeDynamicObject *object);
			void					remove					(CSE_ALifeDynamicObject *object, bool no_assert = false);
	IC		void					update					();
#ifdef XR_PORT
	IC		bool					xr_go_on				();
#endif
	IC		CSE_ALifeSchedulable	*object					(const ALife::_OBJECT_ID &id, bool no_assert = false) const;
	IC		const u32				&objects_per_update		() const;
	IC		void					objects_per_update		(const u32 &objects_per_update);
};

#include "alife_schedule_registry_inline.h"