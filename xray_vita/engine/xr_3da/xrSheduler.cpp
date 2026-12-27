#include "stdafx.h"
#include "xrSheduler.h"
#include "xr_object.h"
#ifdef XR_PORT
#include <typeinfo>
#include "../xrCore/xr_slow.h"
// Profiling ("profile" in now.txt): the time the updates of each class took
extern bool	xr_profile;
struct xr_update { const char* name; u64 ticks; u64 longest; u32 count; };
xr_update	xr_updates[48];
static void	xr_updated	(const char* name, u64 ticks)
{
	for (u32 i=0; i<48; i++)
	{
		xr_update&	u	= xr_updates[i];
		if (u.name && u.name!=name)	continue;
		u.name = name; u.ticks += ticks; u.count++; if (ticks>u.longest) u.longest = ticks;
		return;
	}
}
// One update that held the frame up: whose, and how much of it this thread really ran (the rest it waited)
ENGINE_API u64	xr_thread_run	();		// device.cpp
static void	xr_long		(ISheduled* o, const char* kind, u64 ticks, u64 run)
{
	const float	ms	= float(ticks)*1000.f/float(CPU::qpc_freq);
	if (ms>20.f)	Msg("* [long] %.1f ms, running %.1f: %s %s",ms,float(xr_thread_run()-run)/1000.f,kind,*o->shedule_Name());
}
#endif

//#define DEBUG_SCHEDULER

float			psShedulerCurrent		= 10.f	;
float			psShedulerTarget		= 10.f	;
const	float	psShedulerReaction		= 0.1f	;
#ifdef XR_PORT
extern ENGINE_API volatile bool	xr_second_runs;	// device.cpp
int				xr_schedule_even		= 0		;	// "schedule_even"
// The updates may take what the rest of the frame probably leaves of 33.3 ms: "schedule_room". Full frames so pass updates on to emptier ones. What is more than
// 60 ms late does not wait for that, only for the limit there always was.
int				xr_schedule_room		= 0		;
ENGINE_API u64	xr_frame_rest			= 0		;	// device.cpp: how long the last frames worked without the updates here, ticks
ENGINE_API u64	xr_schedule_took		= 0		;	// the updates of this frame
u32				xr_schedule_waits[2][3]			;	// without and with "schedule_room": updates, how late altogether, how many more than 100 ms
static u64		xr_tight						;
float			xr_schedule_max			= 66.f	;	// "schedule_max": most a frame may spend, ms
u32				xr_schedule_late[3];				// updates, how late they were altogether and at most (ms)
#endif
BOOL			g_bSheduleInProgress	= FALSE	;

//-------------------------------------------------------------------------------------
void CSheduler::Initialize		()
{
	m_processing_now	= false;
}

void CSheduler::Destroy			()
{
	internal_Registration		();

	for (u32 it=0; it<Items.size(); it++)
	{
		if (0==Items[it].Object)	
		{
			Items.erase(Items.begin()+it);
			it	--;
		}
	}
#ifdef DEBUG	
	if (!Items.empty())
	{
		string1024		_objects; _objects[0]=0;

		Msg				("! Sheduler work-list is not empty");
		for (u32 it=0; it<Items.size(); it++)
			Msg("%s",*Items[it].Object->shedule_Name().c_str());
	}
#endif // DEBUG
	ItemsRT.clear		();
	Items.clear			();
	ItemsProcessed.clear();
	Registration.clear	();
}

void	CSheduler::internal_Registration()
{
	for (u32 it=0; it<Registration.size(); it++)
	{
		ItemReg&	R	= Registration	[it];
		if (R.OP)	{
			// register
			// search for paired "unregister"
			BOOL	bFoundAndErased		= FALSE;
			for (u32 pair=it+1; pair<Registration.size(); pair++)
			{
				ItemReg&	R_pair	= Registration	[pair];
				if	((!R_pair.OP)&&(R_pair.Object == R.Object))	{
					bFoundAndErased		= TRUE;
					Registration.erase	(Registration.begin()+pair	);
					break				;
				}
			}

			// register if non-paired
			if (!bFoundAndErased)		{
#ifdef DEBUG_SCHEDULER
				Msg						("SCHEDULER: internal register [%s][%x][%s]",*R.Object->shedule_Name(),R.Object,R.RT ? "true" : "false");
#endif // DEBUG_SCHEDULER
				internal_Register		(R.Object,R.RT);
			}
#ifdef DEBUG_SCHEDULER
			else 
				Msg						("SCHEDULER: internal register skipped, because unregister found [%s][%x][%s]","unknown",R.Object,R.RT ? "true" : "false");
#endif // DEBUG_SCHEDULER
		}
		else		{
			// unregister
			internal_Unregister			(R.Object,R.RT);
		}
	}
	Registration.clear	();
}

void CSheduler::internal_Register	(ISheduled* O, BOOL RT)
{
	VERIFY	(!O->shedule.b_locked)	;
	if (RT)
	{
		// Fill item structure
		Item						TNext;
		TNext.dwTimeForExecute		= Device.dwTimeGlobal;
		TNext.dwTimeOfLastExecute	= Device.dwTimeGlobal;
		TNext.Object				= O;
#ifndef XR_PORT
		TNext.scheduled_name		= O->shedule_Name();
#endif
		O->shedule.b_RT				= TRUE;

		ItemsRT.push_back			(TNext);
	} else {
		// Fill item structure
		Item						TNext;
		TNext.dwTimeForExecute		= Device.dwTimeGlobal;
		TNext.dwTimeOfLastExecute	= Device.dwTimeGlobal;
		TNext.Object				= O;
#ifndef XR_PORT
		TNext.scheduled_name		= O->shedule_Name();
#endif
		O->shedule.b_RT				= FALSE;

		// Insert into priority Queue
		Push						(TNext);
	}
}

bool CSheduler::internal_Unregister	(ISheduled* O, BOOL RT, bool warn_on_not_found)
{
	//the object may be already dead
	//VERIFY	(!O->shedule.b_locked)	;
	if (RT)
	{
		for (u32 i=0; i<ItemsRT.size(); i++)
		{
			if (ItemsRT[i].Object==O) {
#ifdef DEBUG_SCHEDULER
				Msg					("SCHEDULER: internal unregister [%s][%x][%s]","unknown",O,"true");
#endif // DEBUG_SCHEDULER
				ItemsRT.erase(ItemsRT.begin()+i);
				return				(true);
			}
		}
	} else {
		for (u32 i=0; i<Items.size(); i++)
		{
			if (Items[i].Object==O) {
#ifdef DEBUG_SCHEDULER
				Msg					("SCHEDULER: internal unregister [%s][%x][%s]",*Items[i].scheduled_name,O,"false");
#endif // DEBUG_SCHEDULER
				Items[i].Object	= NULL;
				return				(true);
			}
		}
	}

#ifdef DEBUG
	if (warn_on_not_found)
		Msg							("! scheduled object %s tries to unregister but is not registered",*O->shedule_Name());
#endif // DEBUG

	return							(false);
}

#ifdef DEBUG
bool CSheduler::Registered		(ISheduled *object) const
{
	u32							count = 0;
	typedef xr_vector<Item>		ITEMS;

	{
		ITEMS::const_iterator	I = ItemsRT.begin();
		ITEMS::const_iterator	E = ItemsRT.end();
		for ( ; I != E; ++I)
			if ((*I).Object == object) {
//				Msg				("0x%8x found in RT",object);
				count			= 1;
				break;
			}
	}
	{
		ITEMS::const_iterator	I = Items.begin();
		ITEMS::const_iterator	E = Items.end();
		for ( ; I != E; ++I)
			if ((*I).Object == object) {
//				Msg				("0x%8x found in non-RT",object);
				VERIFY			(!count);
				count			= 1;
				break;
			}
	}

	{
		ITEMS::const_iterator	I = ItemsProcessed.begin();
		ITEMS::const_iterator	E = ItemsProcessed.end();
		for ( ; I != E; ++I)
			if ((*I).Object == object) {
//				Msg				("0x%8x found in process items",object);
				VERIFY			(!count);
				count			= 1;
				break;
			}
	}

	typedef xr_vector<ItemReg>	ITEMS_REG;
	ITEMS_REG::const_iterator	I = Registration.begin();
	ITEMS_REG::const_iterator	E = Registration.end();
	for ( ; I != E; ++I) {
		if ((*I).Object == object) {
			if ((*I).OP) {
//				Msg				("0x%8x found in registration on register",object);
				VERIFY			(!count);
				++count;
			}
			else {
//				Msg				("0x%8x found in registration on UNregister",object);
				VERIFY			(count == 1);
				--count;
			}
		}
	}

	VERIFY						(!count || (count == 1));
	return						(count == 1);
}
#endif // DEBUG

#ifdef XR_PORT
// "crowd who": what comes to the scheduler and goes
int				xr_who_frame	= -1;		// app/game_lua.cpp: the frame of the record, -1 if it logs nothing
#ifndef __vita__
#include <execinfo.h>
#endif
static void		xr_who_step		(LPCSTR what, ISheduled* A)
{
	static int	last = -1, n;	if (last!=xr_who_frame) { last = xr_who_frame; n = 0; }
	Msg			("#who %d _%s_%d %s %d",xr_who_frame+1,what,n++,typeid(*A).name(),int(xr_second_runs));
#ifndef __vita__
	if (what[0]=='c')	{
		void*	by[14];	const int m = backtrace(by,14);	string512 s = "";
		for (int k=2; k<m; k++)	sprintf(s+strlen(s)," %p",by[k]);
		Msg	("#by %d%s",xr_who_frame+1,s);
	}
#endif
}
#endif
void	CSheduler::Register		(ISheduled* A, BOOL RT				)
{
#ifdef XR_PORT
	if (xr_who_frame>=0)	xr_who_step("comes",A);
#endif
	VERIFY		(!Registered(A));

	ItemReg		R;
	R.OP		= TRUE				;
	R.RT		= RT				;
	R.Object	= A					;
	R.Object->shedule.b_RT	= RT	;

#ifdef DEBUG_SCHEDULER
	Msg			("SCHEDULER: register [%s][%x]",*A->shedule_Name(),A);
#endif // DEBUG_SCHEDULER

	Registration.push_back	(R);
}

void	CSheduler::Unregister	(ISheduled* A						)
{
#ifdef XR_PORT
	if (xr_who_frame>=0)	xr_who_step("goes",A);
#endif
	VERIFY		(Registered(A));

#ifdef DEBUG_SCHEDULER
	Msg			("SCHEDULER: unregister [%s][%x]",*A->shedule_Name(),A);
#endif // DEBUG_SCHEDULER

	if (m_processing_now) {
		if (internal_Unregister(A,A->shedule.b_RT,false))
			return;
	}

	ItemReg		R;
	R.OP		= FALSE				;
	R.RT		= A->shedule.b_RT	;
	R.Object	= A					;

	Registration.push_back			(R);
}

void CSheduler::EnsureOrder		(ISheduled* Before, ISheduled* After)
{
	VERIFY(Before->shedule.b_RT && After->shedule.b_RT);

	for (u32 i=0; i<ItemsRT.size(); i++)
	{
		if (ItemsRT[i].Object==After) 
		{
			Item	A			= ItemsRT[i];
			ItemsRT.erase		(ItemsRT.begin()+i);
			ItemsRT.push_back	(A);
			return;
		}
	}
}

void CSheduler::Push				(Item& I)
{
	Items.push_back	(I);
	std::push_heap	(Items.begin(), Items.end());
}

void CSheduler::Pop					()
{
	std::pop_heap	(Items.begin(), Items.end());
	Items.pop_back	();
}

#ifdef XR_PORT
ENGINE_API int	xr_fight	= 1;	// console g_light_fight: 0 the old ways of the rays, script functions by name and movement limits; 2 asks both and counts differences (xr_fight_check)
ENGINE_API int	xr_light_ai	= 1;	// console g_light_ai: 0 asks the scripts for all that xr_pose.cpp answers since then (talk, wounds, anomalies, stance), and the aim check as it was
ENGINE_API int	xr_light_more	= 127;	// console g_light_more, a sum: 1 bullet marks, 2 shot effects, 4 more of the soldiers' scripts, 8 their memory, 16 the muzzle's place, 32 flat trees, 64 what hides is found beside the updates. 0: all as before
ENGINE_API u32	xr_fight_asked[4], xr_fight_wrong[4];	// rays with solid triangles, functions by name, movement limits, ray tests
ENGINE_API int	xr_light	= 1;	// console g_light_updates: 0 brings back the dearer ways of the updates, to compare them
#endif
#ifdef XR_PORT
// "-fixed": what the updates cost on the Vita on average, in place of the clock. With the clock a run that was a little slower gave the soldiers fewer updates, the
// fight went another way, and two runs could not be compared
u32				xr_step_seen[4];				// for "crowd who": updates of this frame, waiting ones, a number made of who they were, particles among them
static float	xr_usual_cost			(ISheduled* o)
{
	const char*	kind	= typeid(*o).name();
	return	strstr(kind,"CAI_Stalker") ? 1.4f : strstr(kind,"CActorMemory") || strstr(kind,"CActor") ? .9f : .05f;
}
#endif
void CSheduler::ProcessStep			()
{
#ifdef XR_PORT
	float	xr_usual			= 0;
	const bool	xr_by_usual		= xr_fixed && !xr_fixed_all;
#endif
	// Normal priority
	u32		dwTime					= Device.dwTimeGlobal;
	CTimer							eTimer;
	for (int i=0;!Items.empty() && Top().dwTimeForExecute < dwTime; ++i) {
		u32		delta_ms			= dwTime - Top().dwTimeForExecute;
#ifdef XR_PORT
		xr_schedule_late[0]++; xr_schedule_late[1] += delta_ms; xr_schedule_late[2] = _max(xr_schedule_late[2],delta_ms);
		if (xr_schedule_room && !xr_fixed && delta_ms<=60 && CPU::QPC()>xr_tight)	{ psShedulerTarget += psShedulerReaction; break; }
		{ u32* w = xr_schedule_waits[xr_schedule_room?1:0]; w[0]++; w[1] += delta_ms; w[2] += delta_ms>100; }
#endif

		// Update
		Item	T					= Top	();
#ifdef DEBUG_SCHEDULER
		Msg		("SCHEDULER: process step [%s][%x][false]",*T.scheduled_name,T.Object);
#endif // DEBUG_SCHEDULER
		u32		Elapsed				= dwTime-T.dwTimeOfLastExecute;
		bool	condition;
		
#ifndef DEBUG
		__try {
#endif // DEBUG
			condition				= (NULL==T.Object || !T.Object->shedule_Needed());
#ifndef DEBUG
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {
			Msg						("Scheduler tried to update object %p",T.Object);
			FlushLog				();
			T.Object				= 0;
			continue;
		}
#endif // DEBUG

		if (condition) {
			// Erase element
#ifdef DEBUG_SCHEDULER
			Msg						("SCHEDULER: process unregister [%s][%x][%s]",*T.scheduled_name,T.Object,"false");
#endif // DEBUG_SCHEDULER
//			if (T.Object)
//				Msg					("0x%08x UNREGISTERS because shedule_Needed() returned false",T.Object);
//			else
//				Msg					("UNREGISTERS unknown object");
			Pop						();
			continue;
		}

		// Insert into priority Queue
		Pop							();

#ifndef DEBUG
		__try {
#endif // DEBUG
			// Real update call
			// Msg						("------- %d:",Device.dwFrame);
#ifdef DEBUG
			T.Object->dbg_startframe	= Device.dwFrame;
			eTimer.Start				();
			LPCSTR		_obj_name		= T.Object->shedule_Name().c_str();
#endif // DEBUG

			// Calc next update interval
			u32		dwMin				= _max(u32(30),T.Object->shedule.t_min);
			u32		dwMax				= (1000+T.Object->shedule.t_max)/2;
			float	scale				= T.Object->shedule_Scale	(); 
			u32		dwUpdate			= dwMin+iFloor(float(dwMax-dwMin)*scale);
			clamp	(dwUpdate,u32(_max(dwMin,u32(20))),dwMax);


//			try {
#ifdef XR_PORT
				const char*	kind			= xr_profile?typeid(*T.Object).name():0;
				const u64	xr_run			= xr_profile?xr_thread_run():0;
				const u64	began			= CPU::QPC();
				if (xr_by_usual)	{
					xr_usual += xr_usual_cost(T.Object);
					xr_step_seen[0]++; xr_step_seen[1] = Items.size(); if (strstr(typeid(*T.Object).name(),"Particles")) xr_step_seen[3]++;
					for (LPCSTR c = *T.Object->shedule_Name()?*T.Object->shedule_Name():""; *c; c++)	xr_step_seen[2] = xr_step_seen[2]*31+u8(*c);
				}
#endif
				T.Object->shedule_Update	(clampr(Elapsed,u32(1),u32(_max(u32(T.Object->shedule.t_max),u32(1000)))) );
#ifdef XR_PORT
				if (kind)	{ const u64 took = CPU::QPC()-began; xr_updated(kind,took); xr_long(T.Object,kind,took,xr_run); }
				if (xr_slow)	xr_slow_note("scheduled",*T.Object->shedule_Name(),CPU::QPC()-began);
#endif
//			} catch (...) {
#ifdef DEBUG
//				Msg		("! xrSheduler: object '%s' raised an exception", _obj_name);
//				throw	;
#endif
//			}
#ifdef DEBUG
			u32	execTime				= eTimer.GetElapsed_ms		();
#endif

			// Fill item structure
			Item						TNext;
			TNext.dwTimeForExecute		= dwTime+dwUpdate;
			TNext.dwTimeOfLastExecute	= dwTime;
			TNext.Object				= T.Object;
#ifndef XR_PORT
			TNext.scheduled_name		= T.Object->shedule_Name();
#endif

			ItemsProcessed.push_back	(TNext);
#ifdef DEBUG
//		u32	execTime				= eTimer.GetElapsed_ms		();
			// VERIFY3					(T.Object->dbg_update_shedule == T.Object->dbg_startframe, "Broken sequence of calls to 'shedule_Update'", _obj_name );
			if (delta_ms> 3*dwUpdate)	{
				//Msg	("! xrSheduler: failed to shedule object [%s] (%dms)",	_obj_name, delta_ms	);
			}
			if (execTime> 15)			{
				Msg	("* xrSheduler: too much time consumed by object [%s] (%dms)",	_obj_name, execTime	);
			}
#endif
#ifndef DEBUG
		}
		__except(EXCEPTION_EXECUTE_HANDLER) {
			Msg						("Scheduler tried to update object %p",T.Object);
			FlushLog				();
			T.Object				= 0;
			continue;
		}
#endif // DEBUG

		// 
#ifdef XR_PORT
		// Looked at after each update, not each third: three soldiers in a row took 4 to 6 ms more than the frame had for them. The time that is allowed grows
		// by itself until all get their turn, so no less is done, only more evenly
		if ((xr_schedule_even && !xr_fixed_all) ? false : (i % 3) != (3 - 1))
#else
		if ((i % 3) != (3 - 1))
#endif
			continue;

#ifdef XR_PORT
		if (!xr_fixed_all && (xr_by_usual ? xr_usual > float(iCeil(psShedulerCurrent)) : CPU::QPC() > cycles_limit))		{
#else
		if (CPU::QPC() > cycles_limit)		{
#endif
			// we have maxed out the load - increase heap
			psShedulerTarget		+= (psShedulerReaction * 3);
			break;
		}
	}

	// Push "processed" back
	while (ItemsProcessed.size())	{
		Push	(ItemsProcessed.back())	;
		ItemsProcessed.pop_back		()	;
	}

	// always try to decrease target
	psShedulerTarget	-= psShedulerReaction;
}
/*
void CSheduler::Switch				()
{
	if (fibered)	
	{
		fibered						= FALSE;
		SwitchToFiber				(fiber_main);
	}
}
*/
void CSheduler::Update				()
{
	R_ASSERT						(Device.Statistic);
	// Initialize
	Device.Statistic->Sheduler.Begin();
	cycles_start					= CPU::QPC			();
	cycles_limit					= CPU::qpc_freq * u64 (iCeil(psShedulerCurrent)) / 1000LL + cycles_start;
	internal_Registration			();
#ifdef XR_PORT
	{
		const u64	most			= CPU::qpc_freq*315/10000, least = CPU::qpc_freq*3/2000;
		xr_tight					= cycles_start + (xr_frame_rest+least<most ? most-xr_frame_rest : least);
	}
#endif
	g_bSheduleInProgress			= TRUE;

#ifdef DEBUG_SCHEDULER
	Msg								("SCHEDULER: PROCESS STEP %d",Device.dwFrame);
#endif // DEBUG_SCHEDULER
	// Realtime priority
	m_processing_now				= true;
	u32	dwTime						= Device.dwTimeGlobal;
	for (u32 it=0; it<ItemsRT.size(); it++)
	{
		Item&	T					= ItemsRT[it];
		R_ASSERT					(T.Object);
#ifdef DEBUG_SCHEDULER
		Msg							("SCHEDULER: process step [%s][%x][true]",*T.Object->shedule_Name(),T.Object);
#endif // DEBUG_SCHEDULER
		if(!T.Object->shedule_Needed()){
#ifdef DEBUG_SCHEDULER
			Msg						("SCHEDULER: process unregister [%s][%x][%s]",*T.Object->shedule_Name(),T.Object,"false");
#endif // DEBUG_SCHEDULER
			T.dwTimeOfLastExecute	= dwTime;
			continue;
		}

		u32	Elapsed					= dwTime-T.dwTimeOfLastExecute;
#ifdef DEBUG
		VERIFY						(T.Object->dbg_startframe != Device.dwFrame);
		T.Object->dbg_startframe	= Device.dwFrame;
#endif
#ifdef XR_PORT
		const char*	kind			= xr_profile?typeid(*T.Object).name():0;
		const u64	xr_run			= xr_profile?xr_thread_run():0;
		const u64	began			= CPU::QPC();
#endif
		T.Object->shedule_Update	(Elapsed);
#ifdef XR_PORT
		if (kind)	{ const u64 took = CPU::QPC()-began; xr_updated(kind,took); xr_long(T.Object,kind,took,xr_run); }
				if (xr_slow)	xr_slow_note("scheduled",*T.Object->shedule_Name(),CPU::QPC()-began);
#endif
		T.dwTimeOfLastExecute		= dwTime;
	}

	// Normal (sheduled)
	ProcessStep						();
	m_processing_now				= false;
#ifdef DEBUG_SCHEDULER
	Msg								("SCHEDULER: PROCESS STEP FINISHED %d",Device.dwFrame);
#endif // DEBUG_SCHEDULER
#ifdef XR_PORT
	clamp							(psShedulerTarget,3.f,xr_schedule_max);
#else
	clamp							(psShedulerTarget,3.f,66.f);
#endif
	psShedulerCurrent				= 0.9f*psShedulerCurrent + 0.1f*psShedulerTarget;
	Device.Statistic->fShedulerLoad	= psShedulerCurrent;

	// Finalize
	g_bSheduleInProgress			= FALSE;
	internal_Registration			();
#ifdef XR_PORT
	xr_schedule_took				= CPU::QPC()-cycles_start;
#endif
	Device.Statistic->Sheduler.End	();
}
