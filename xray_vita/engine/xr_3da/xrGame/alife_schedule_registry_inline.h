////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_schedule_registry_inline.h
//	Created 	: 15.01.2003
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife schedule registry inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

IC	CALifeScheduleRegistry::CALifeScheduleRegistry			()
{
	m_objects_per_update		= 1;
}

IC	const u32 &CALifeScheduleRegistry::objects_per_update	() const
{
	return						(m_objects_per_update);
}

IC	void CALifeScheduleRegistry::objects_per_update			(const u32 &objects_per_update)
{
	m_objects_per_update		= objects_per_update;
}

#ifdef XR_PORT
extern u16	xr_search_object;	// alife_monster_brain.cpp
extern u32	xr_search_frame;	// alife_update_manager.cpp
// Who is in the middle of the search for a smart terrain goes on with it. true: it is not done yet
IC	bool CALifeScheduleRegistry::xr_go_on					()
{
	xr_search_frame				= Device.dwFrame;
	if (xr_search_object==0xffff)
		return					(false);
	CSE_ALifeSchedulable		*waits = object(xr_search_object,true);
	xr_search_object			= 0xffff;
	if (waits)
		waits->update			();
	return						(xr_search_object!=0xffff);
}
#endif
IC	void CALifeScheduleRegistry::update						()
{
#ifdef XR_PORT
	if (xr_go_on())
		return;
#endif
//	u32							count = 
		objects().empty() ? 0 : inherited::update(CUpdatePredicate(m_objects_per_update));
#ifdef DEBUG
	if (psAI_Flags.test(aiALife)) {
//		Msg						("[LSS][SU][%d : %d]",count, objects().size());
	}
#endif
}

IC	CSE_ALifeSchedulable *CALifeScheduleRegistry::object	(const ALife::_OBJECT_ID &id, bool no_assert) const
{
	_const_iterator				I = objects().find(id);
	if (I == objects().end()) {
		THROW2					(no_assert,"The spesified object hasn't been found in the schedule registry!");
		return					(0);
	}
	return						((*I).second);
}
