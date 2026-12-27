//----------------------------------------------------
// file: PSObject.cpp
//----------------------------------------------------
#include "StdAfx.h"
#pragma hdrstop

#include "ParticlesObject.h"
#include "../defines.h"
#include "../FBasicVisual.h"
#include "../ParticleCustom.h"
#include "../Render.h"
#include "../IGame_Persistent.h"

const Fvector zero_vel		= {0.f,0.f,0.f};
#ifdef XR_PORT
#include "../../../platform/include/xr_pool.h"
// The scheduler only notes which particle systems are due (mt_dt, so that Locked() keeps them alive). After it, all of them update
// at once on the helpers and this thread (GamePersistent.cpp), each with its own random numbers; what they share is locked
// (xr_particles_guard). Then, on this thread, their place among the spatial objects.
static xr_vector<CParticlesObject*>	xr_particles_due;
void								xr_particles_settle	();
static u32							xr_particles_made;
int									xr_ps_threads	= 2;	// the console's ps_threads: 0, all on this thread; 1, only those the scheduler finds due on several; 2, those in view too
static xr_vector<CParticlesObject*>	xr_particles_seen;		// drawn in the last picture
static u32							xr_particles_late, xr_particles_ticks;
#endif

CParticlesObject::CParticlesObject	(LPCSTR p_name, BOOL bAutoRemove, bool destroy_on_game_load) :
	inherited				(destroy_on_game_load)
{
	Init					(p_name,0,bAutoRemove);
#ifdef XR_PORT
	m_random.seed			(s32(++xr_particles_made*2654435761u>>1));	// the same each run, whatever core updates it
#endif
}

void CParticlesObject::Init	(LPCSTR p_name, IRender_Sector* S, BOOL bAutoRemove)
{
	m_bLooped				= false;
	m_bStopping				= false;
	m_bAutoRemove			= bAutoRemove;
	float time_limit		= 0.0f;

	if(!g_dedicated_server)
	{
		// create visual
		renderable.visual		= Render->model_CreateParticles(p_name);
		VERIFY					(renderable.visual);
		IParticleCustom* V		= smart_cast<IParticleCustom*>(renderable.visual);  VERIFY(V);
		time_limit				= V->GetTimeLimit();
	}else
	{
		time_limit					= 1.0f;
	}

	if(time_limit > 0.f)
	{
		m_iLifeTime			= iFloor(time_limit*1000.f);
	}
	else
	{
		if(bAutoRemove)
		{
			R_ASSERT3			(!m_bAutoRemove,"Can't set auto-remove flag for looped particle system.",p_name);
		}
		else
		{
			m_iLifeTime = 0;
			m_bLooped = true;
		}
	}


	// spatial
	spatial.type			= 0;
	spatial.sector			= S;
	
	// sheduled
	shedule.t_min			= 20;
	shedule.t_max			= 50;
#ifdef XR_PORT	// fires and smoke that nobody sees: see shedule_Scale
	if (m_bLooped)			shedule.t_max	= 250;
#endif
	shedule_register		();

	dwLastTime				= Device.dwTimeGlobal;
	mt_dt					= 0;
}

//----------------------------------------------------
CParticlesObject::~CParticlesObject()
{
#ifdef XR_PORT
	xr_particles_settle		();
	if (mt_dt)	{ xr_particles_due.erase(std::remove(xr_particles_due.begin(),xr_particles_due.end(),this),xr_particles_due.end()); mt_dt = 0; }
	if (m_listed)	xr_particles_seen.erase(std::remove(xr_particles_seen.begin(),xr_particles_seen.end(),this),xr_particles_seen.end());
#endif
	VERIFY					(0==mt_dt);

//	we do not need this since CPS_Instance does it
//	shedule_unregister		();
}

void CParticlesObject::UpdateSpatial()
{
	if(g_dedicated_server)		return;

	// spatial	(+ workaround occasional bug inside particle-system)
	if (_valid(renderable.visual->vis.sphere))
	{
		Fvector	P;	float	R;
		renderable.xform.transform_tiny	(P,renderable.visual->vis.sphere.P);
		R								= renderable.visual->vis.sphere.R;
		if (0==spatial.type)	{
			// First 'valid' update - register
			spatial.type			= STYPE_RENDERABLE;
			spatial.sphere.set		(P,R);
			spatial_register		();
		} else {
			BOOL	bMove			= FALSE;
			if		(!P.similar(spatial.sphere.P,EPS_L*10.f))		bMove	= TRUE;
			if		(!fsimilar(R,spatial.sphere.R,0.15f))			bMove	= TRUE;
			if		(bMove)			{
				spatial.sphere.set	(P, R);
				spatial_move		();
			}
		}
	}
}

const shared_str CParticlesObject::Name()
{
	if(g_dedicated_server)	return "";

	IParticleCustom* V	= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
	return (V) ? V->Name() : "";
}

//----------------------------------------------------
void CParticlesObject::Play		()
{
#ifdef XR_PORT
	xr_mine					();
#endif
	if(g_dedicated_server)		return;

	IParticleCustom* V			= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
	V->Play						();
	dwLastTime					= Device.dwTimeGlobal-33ul;
	mt_dt						= 0;
	PerformAllTheWork			(0);
	m_bStopping					= false;
}

void CParticlesObject::play_at_pos(const Fvector& pos, BOOL xform)
{
#ifdef XR_PORT
	xr_mine					();
#endif
	if(g_dedicated_server)		return;

	IParticleCustom* V			= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
	Fmatrix m; m.translate		(pos); 
	V->UpdateParent				(m,zero_vel,xform);
	V->Play						();
	dwLastTime					= Device.dwTimeGlobal-33ul;
	mt_dt						= 0;
	PerformAllTheWork			(0);
	m_bStopping					= false;
}

void CParticlesObject::Stop		(BOOL bDefferedStop)
{
#ifdef XR_PORT
	xr_mine					();
#endif
	if(g_dedicated_server)		return;

	IParticleCustom* V			= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
	V->Stop						(bDefferedStop);
	m_bStopping					= true;
}

#ifdef XR_PORT
extern ENGINE_API bool	xr_profile;
extern ENGINE_API void	xr_named	(const char* group, const char* name, u64 ticks);	// Stats.cpp
#endif
void CParticlesObject::shedule_Update	(u32 _dt)
{
#ifdef XR_PORT
	xr_mine					();
#endif
	inherited::shedule_Update		(_dt);

	if(g_dedicated_server)		return;

	// Update
	if (m_bDead)					return;
	u32 dt							= Device.dwTimeGlobal - dwLastTime;
	if (dt)							{
		if (0){//.psDeviceFlags.test(mtParticles))	{    //. AlexMX comment this line// NO UNCOMMENT - DON'T WORK PROPERLY
			mt_dt					= dt;
			fastdelegate::FastDelegate0<>		delegate	(this,&CParticlesObject::PerformAllTheWork_mt);
			Device.seqParallel.push_back		(delegate);
		} else {
#ifdef XR_PORT
			if (!mt_dt)	xr_particles_due.push_back(this);
			mt_dt					+= dt;
			dwLastTime				= Device.dwTimeGlobal;
			return;					// xr_particles_update: OnFrame, then UpdateSpatial
#endif
			mt_dt					= 0;
			IParticleCustom* V		= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
#ifdef XR_PORT
			const u64	began		= CPU::QPC();
			V->OnFrame				(dt);
			if (xr_profile)	xr_named("particles",*V->Name(),CPU::QPC()-began);
#else
			V->OnFrame				(dt);
#endif
		}
		dwLastTime					= Device.dwTimeGlobal;
	}
	UpdateSpatial					();
}

void CParticlesObject::PerformAllTheWork(u32 _dt)
{
	if(g_dedicated_server)		return;

	// Update
	u32 dt							= Device.dwTimeGlobal - dwLastTime;
	if (dt)							{
		IParticleCustom* V		= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
		V->OnFrame				(dt);
		dwLastTime				= Device.dwTimeGlobal;
	}
	UpdateSpatial					();
}

void CParticlesObject::PerformAllTheWork_mt()
{
	if(g_dedicated_server)		return;

	if (0==mt_dt)			return;	//???
	IParticleCustom* V		= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
	V->OnFrame				(mt_dt);
	mt_dt					= 0;
}

void CParticlesObject::SetXFORM			(const Fmatrix& m)
{
#ifdef XR_PORT
	xr_mine					();
#endif
	if(g_dedicated_server)		return;

	IParticleCustom* V	= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
	V->UpdateParent		(m,zero_vel,TRUE);
	renderable.xform.set(m);
	UpdateSpatial		();
}

void CParticlesObject::UpdateParent		(const Fmatrix& m, const Fvector& vel)
{
#ifdef XR_PORT
	xr_mine					();
#endif
	if(g_dedicated_server)		return;

	IParticleCustom* V	= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
	V->UpdateParent		(m,vel,FALSE);
	UpdateSpatial		();
}

Fvector& CParticlesObject::Position		()
{
#ifdef XR_PORT
	xr_mine					();
#endif
	if(g_dedicated_server) 
	{
		static Fvector _pos = Fvector().set(0,0,0);
		return _pos;
	}
	return renderable.visual->vis.sphere.P;
}

float CParticlesObject::shedule_Scale		()	
{ 
	if(g_dedicated_server)		return 5.0f;

#ifdef XR_PORT
	if (m_bLooped) {
		// not drawn for half a second: four updates a second will do, and renderable_Render updates it when it is drawn again
		if (Device.dwTimeGlobal-m_seen>500)	return 1.f;
		// otherwise as often as with the original's t_max of 50
		return _min(1.f,Device.vCameraPosition.distance_to(Position())/200.f)*30.f/230.f;
	}
#endif
	return Device.vCameraPosition.distance_to(Position())/200.f; 
}

void CParticlesObject::renderable_Render	()
{
#ifdef XR_PORT
	xr_mine					();
#endif
	VERIFY					(renderable.visual);
#ifdef XR_PORT
	m_seen					= Device.dwTimeGlobal;
	if (!m_listed)			{ m_listed = true; xr_particles_seen.push_back(this); }
#endif
	u32 dt					= Device.dwTimeGlobal - dwLastTime;	// 0 if it was in the last picture too: xr_particles_drawn
#ifdef XR_PORT
	if (dt)					xr_particles_late++;
#endif
	if (dt){
		IParticleCustom* V	= smart_cast<IParticleCustom*>(renderable.visual); VERIFY(V);
		V->OnFrame			(dt);
		dwLastTime			= Device.dwTimeGlobal;
	}
	::Render->set_Transform	(&renderable.xform);
	::Render->add_Visual	(renderable.visual);
}
bool CParticlesObject::IsAutoRemove			()
{
	if(m_bAutoRemove) return true;
	else return false;
}
void CParticlesObject::SetAutoRemove		(bool auto_remove)
{
	VERIFY(m_bStopping || !IsLooped());
	m_bAutoRemove = auto_remove;
}

//играются ли партиклы, отличается от PSI_Alive, тем что после
//остановки Stop партиклы могут еще доигрывать анимацию IsPlaying = true
bool CParticlesObject::IsPlaying()
{
#ifdef XR_PORT
	xr_mine					();
#endif
	if(g_dedicated_server)		return false;

	IParticleCustom* V	= smart_cast<IParticleCustom*>(renderable.visual); 
	VERIFY(V);
	return !!V->IsPlaying();
}

#ifdef XR_PORT
void xr_particles_job(void*, int i)
{
	CParticlesObject*	O	= xr_particles_due[i];
	xr_random_local			= &O->m_random;
	IParticleCustom*	V	= smart_cast<IParticleCustom*>(O->renderable.visual); VERIFY(V);
	V->OnFrame				(O->mt_dt);
	xr_random_local			= 0;
	__atomic_store_n		(&O->m_ready,1,__ATOMIC_RELEASE);
}

// The same beside this thread (g_light_more 2). Both helpers take one system after the other while the main thread updates
// everything else, or finds what is in view. Whoever touches one of them waits for that one (xr_mine), and works along meanwhile;
// xr_particles_settle waits for all.
extern ENGINE_API int	xr_light_more;		// xrSheduler.cpp, console g_light_more
static xr_beside		xr_ps_beside[2] = {xr_beside("particles"),xr_beside("particles, second")};
static volatile int		xr_ps_next;
static int				xr_ps_count;
static bool				xr_ps_running, xr_ps_place;		// place: their place among the spatial objects follows
static u32				xr_ps_touched[2], xr_ps_waited, xr_ps_started;
static bool xr_ps_one	()
{
	const int	i		= __atomic_fetch_add(&xr_ps_next,1,__ATOMIC_ACQ_REL);
	if (i>=xr_ps_count)	return false;
	xr_particles_job	(0,i);
	return				true;
}
static void xr_ps_work	(void*)	{ while (xr_ps_one()) {} }
bool CParticlesObject::xr_alone	()
{
	if (m_alone<0)	{
		extern bool		xr_particles_dynamic	(IRender_Visual* V);	// ParticleGroup.cpp
		m_alone			= xr_particles_dynamic(renderable.visual);
	}
	return				!!m_alone;
}
bool xr_particles_start	(bool place)		// xr_particles_due; false: not beside
{
	extern int	xr_pool_helpers;
	extern int	xr_beside_on;
	if (!(xr_light_more&2) || xr_ps_threads<2 || xr_pool_helpers<=0 || !xr_beside_on || xr_particles_due.size()<2)	return false;
	const int	n		= int(xr_particles_due.size());
	int			alone	= 0;
	for (int i=0; i<n; i++)	{
		CParticlesObject*	O	= xr_particles_due[i];
		O->m_ready		= 0;
		if (O->xr_alone())	std::swap(xr_particles_due[i],xr_particles_due[alone++]);
	}
	for (int i=0; i<alone; i++)	xr_particles_job(0,i);
	xr_ps_next			= alone;
	xr_ps_count			= n;
	xr_ps_place			= place;
	xr_ps_running		= true;
	xr_particles_parallel	= true;
	xr_ps_started		+= n;
	for (int k=0; k<xr_pool_helpers && k<2; k++)	xr_beside_go(xr_ps_beside[k],&xr_ps_work,0);
	return				true;
}
void xr_particles_settle()
{
	if (!xr_ps_running)	return;
	const u64	began	= CPU::QPC();
	xr_ps_work			(0);
	for (int k=0; k<2; k++)	xr_beside_end(xr_ps_beside[k]);
	xr_ps_running		= false;
	xr_particles_parallel	= false;
	for (u32 i=0; i<xr_particles_due.size(); i++)	{
		CParticlesObject*	O	= xr_particles_due[i];
		if (!O->mt_dt)	continue;
		O->mt_dt		= 0;
		if (xr_ps_place)	O->UpdateSpatial();
	}
	xr_particles_due.clear_not_free	();
	xr_ps_waited		+= u32(CPU::QPC()-began);
}
void CParticlesObject::xr_mine	()
{
	if (!xr_ps_running || !mt_dt)	return;
	xr_ps_touched[!xr_ps_place]++;
	while (!__atomic_load_n(&m_ready,__ATOMIC_ACQUIRE))
		if (!xr_ps_one())	{ if (!__atomic_load_n(&m_ready,__ATOMIC_ACQUIRE)) { xr_particles_settle(); return; } break; }
	mt_dt				= 0;
	if (xr_ps_place)	UpdateSpatial();
}
static u32	xr_particles_systems, xr_particles_helped;
static void xr_particles_run()			// all of xr_particles_due
{
	const int	n			= int(xr_particles_due.size());
	if (n>1 && xr_ps_threads)	{
		extern unsigned			xr_pool_stat[2];
		const unsigned	before	= xr_pool_stat[1];
		xr_particles_parallel	= true;
		xr_pool_run				(&xr_particles_job,0,n);
		xr_particles_parallel	= false;
		xr_particles_helped		+= xr_pool_stat[1]-before;	// physics may run on the helpers too, from the second thread: roughly
	} else
		for (int i=0; i<n; i++)	xr_particles_job(0,i);
	xr_particles_systems		+= n;
}
void xr_particles_update()
{
	xr_particles_settle		();
	if (xr_particles_due.empty())	return;
	const int	n			= int(xr_particles_due.size());
	const u64	began		= CPU::QPC();
	if (xr_particles_start(true))	{ xr_particles_ticks += u32(CPU::QPC()-began); return; }
	xr_particles_run		();
	for (int i=0; i<n; i++)	{
		CParticlesObject*	O	= xr_particles_due[i];
		O->mt_dt				= 0;
		O->UpdateSpatial		();
	}
	xr_particles_due.clear_not_free	();
	xr_particles_ticks			+= u32(CPU::QPC()-began);
}
// The scheduler does not find each system due in each frame, but one that is drawn is always brought up to date first. That was
// done one by one while collecting what is visible. Those of the last picture are now updated all at once, after everything
// they hang on has moved (the end of CLevel::OnFrame); only what comes into view anew is still updated in renderable_Render.
void xr_particles_drawn()
{
	static u32	frames;
	xr_particles_settle		();
	const u64	began		= CPU::QPC();
	for (u32 i=0; i<xr_particles_seen.size(); i++)	{
		CParticlesObject*	O	= xr_particles_seen[i];
		O->m_listed				= false;
		const u32	dt			= Device.dwTimeGlobal-O->dwLastTime;
		if (!dt || O->m_bDead || O->mt_dt || xr_ps_threads<2)	continue;
		O->mt_dt				= dt;
		O->dwLastTime			= Device.dwTimeGlobal;
		xr_particles_due.push_back	(O);
	}
	xr_particles_seen.clear_not_free	();
	if (!xr_particles_due.empty() && !xr_particles_start(false))	{
		xr_particles_run		();
		for (u32 i=0; i<xr_particles_due.size(); i++)	xr_particles_due[i]->mt_dt = 0;
		xr_particles_due.clear_not_free	();
	}
	xr_particles_ticks			+= u32(CPU::QPC()-began);
	if (++frames>=150)	{
		if (xr_profile)
			Msg	("* [time] particle systems: %.1f a frame, %.0f%% of them by helpers, %.2f ms a frame; %.1f more while drawing",float(xr_particles_systems)/frames,
				100.f*xr_particles_helped/_max(xr_particles_systems,1u),1000.f*xr_particles_ticks/float(CPU::qpc_freq)/frames,float(xr_particles_late)/frames);
		if (xr_profile)	{
			extern u32	xr_effects_made, xr_effects_again;	// ParticleEffect.cpp
			Msg	("* [time] beside this thread: %.1f particle systems a frame, %.2f ms waited; touched meanwhile %.2f, in the second part %.2f; effects made %.2f a frame, %.0f%% used again",float(xr_ps_started)/frames,
				1000.f*xr_ps_waited/float(CPU::qpc_freq)/frames,float(xr_ps_touched[0])/frames,float(xr_ps_touched[1])/frames,float(xr_effects_made)/frames,100.f*xr_effects_again/_max(xr_effects_made,1u));
			xr_effects_made = xr_effects_again = 0;
		}
		xr_ps_started = xr_ps_waited = xr_ps_touched[0] = xr_ps_touched[1] = 0;
		xr_particles_systems = xr_particles_helped = frames = xr_particles_ticks = xr_particles_late = 0;
	}
}
#endif
