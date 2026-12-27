#include "stdafx.h"
#include "Frustum.h"

#pragma warning(disable:4995)
// mmsystem.h
#define MMNOSOUND
#define MMNOMIDI
#define MMNOAUX
#define MMNOMIXER
#define MMNOJOY
#include <mmsystem.h>
// d3dx9.h
#include <d3dx9.h>
#pragma warning(default:4995)

#include "x_ray.h"
#include "Render.h"

ENGINE_API CRenderDevice Device;
ENGINE_API BOOL g_bRendering = FALSE; 

BOOL		g_bLoaded = FALSE;
ref_light	precache_light = 0;

BOOL CRenderDevice::Begin	()
{
#ifndef DEDICATED_SERVER
	HW.Validate		();
	HRESULT	_hr		= HW.pDevice->TestCooperativeLevel();
    if (FAILED(_hr))
	{
		// If the device was lost, do not render until we get it back
		if		(D3DERR_DEVICELOST==_hr)		{
			Sleep	(33);
			return	FALSE;
		}

		// Check if the device is ready to be reset
		if		(D3DERR_DEVICENOTRESET==_hr)
		{
			Reset	();
		}
	}

	CHK_DX					(HW.pDevice->BeginScene());
	RCache.OnFrameBegin		();
	RCache.set_CullMode		(CULL_CW);
	RCache.set_CullMode		(CULL_CCW);
	if (HW.Caps.SceneMode)	overdrawBegin	();
	FPU::m24r	();
	g_bRendering = 	TRUE;
#endif
	return		TRUE;
}

void CRenderDevice::Clear	()
{
	CHK_DX(HW.pDevice->Clear(0,0,
		D3DCLEAR_ZBUFFER|
		(psDeviceFlags.test(rsClearBB)?D3DCLEAR_TARGET:0)|
		(HW.Caps.bStencil?D3DCLEAR_STENCIL:0),
		D3DCOLOR_XRGB(0,0,0),1,0
		));
}

extern void CheckPrivilegySlowdown();
#include "ResourceManager.h"
#ifdef XR_PORT
#include "IGame_Level.h"
#endif

void CRenderDevice::End		(void)
{
#ifndef DEDICATED_SERVER

	VERIFY	(HW.pDevice);

	if (HW.Caps.SceneMode)	overdrawEnd		();

	// 
	if (dwPrecacheFrame)
	{
		::Sound->set_master_volume	(0.f);
		dwPrecacheFrame	--;
		pApp->load_draw_internal	();
		if (0==dwPrecacheFrame)
		{
			Gamma.Update		();

			if(precache_light) precache_light->set_active	(false);
			if(precache_light) precache_light.destroy		();
			::Sound->set_master_volume						(1.f);
			pApp->destroy_loading_shaders					();
			Resources->DestroyNecessaryTextures				();
#ifdef XR_PORT
			extern bool	xr_compact;
			xr_compact	= true;		// in Run(), when the second thread is parked: it makes strings, and this frees those that nobody has yet
#else
			Memory.mem_compact								();
#endif
			Msg												("* MEMORY USAGE: %d K",Memory.mem_usage()/1024);
			CheckPrivilegySlowdown							();
		}
	}

	g_bRendering		= FALSE;
	// end scene
#ifdef XR_PORT
	{ extern void xr_lap(const char*); xr_lap("end of the frame"); }
#endif
	RCache.OnFrameEnd	();
	Memory.dbg_check		();
    CHK_DX				(HW.pDevice->EndScene());

#ifdef XR_PORT
	extern void	xr_lap(const char*);
	xr_lap					("showing the picture");
#endif
	Statistic->TEST3.Begin	();		// showing the picture
	HRESULT _hr		= HW.pDevice->Present( NULL, NULL, NULL, NULL );
	Statistic->TEST3.End	();
#ifdef XR_PORT
	xr_lap					(0);
	extern void	xr_draw_core_allow(bool playing);	// platform/src/xr_draw_core.cpp
	xr_draw_core_allow		(g_pGameLevel && g_pGameLevel->bReady && !dwPrecacheFrame);
	extern void	xr_overlay_frame();
	xr_overlay_frame		();
#endif
	if				(D3DERR_DEVICELOST==_hr)	return;			// we will handle this later
	//R_ASSERT2		(SUCCEEDED(_hr),	"Presentation failed. Driver upgrade needed?");
#endif
}


volatile u32	mt_Thread_marker		= 0x12345678;
#ifdef XR_PORT
bool			xr_compact				= false;
#endif
#ifdef XR_PORT
#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif
// "profile" in now.txt: the jobs of the second thread. Names: the distance from mt_Thread and nm
extern bool	xr_profile;
#include "../xrCore/xr_slow.h"
void		mt_Thread				(void*);
struct xr_job { size_t id; u64 ticks; u64 longest; u32 count; };
xr_job		xr_jobs[32];
u64			xr_second_late, xr_second_frame, xr_second_wall, xr_second_run;	// ticks, ticks, ticks, us
extern int	xr_overlay;			// Stats.cpp: "r_overlay 1"
extern u64	xr_second_ticks;
u32			xr_second_core[4], xr_second_changes;
static volatile u64	xr_second_go;
#ifdef __vita__
// Looks at the second thread each millisecond, from the fourth core if it is open: does it run, is it ready but has no core,
// or what does it wait for?
static SceUID			xr_second_id;
static volatile bool	xr_second_busy;
struct xr_wait { u32 type; SceUID id; u32 count; };
static xr_wait			xr_waits[24];
static u32				xr_samples, xr_running, xr_ready;
static int	xr_sampler		(SceSize, void*)
{
	for (;;)	{
		sceKernelDelayThread	(xr_profile?1000:200000);
		if (!xr_profile || !xr_second_busy)	continue;
		SceKernelThreadInfo	i; i.size = sizeof(i);
		if (sceKernelGetThreadInfo(xr_second_id,&i)<0)	continue;
		xr_samples++;
		if (i.status&SCE_THREAD_RUNNING)	{ xr_running++;	continue; }
		if (i.status&SCE_THREAD_READY)		{ xr_ready++;	continue; }
		for (u32 k=0; k<24; k++)	{
			if (xr_waits[k].count && (xr_waits[k].type!=u32(i.waitType) || xr_waits[k].id!=i.waitId))	continue;
			xr_waits[k].type = i.waitType; xr_waits[k].id = i.waitId; xr_waits[k].count++;
			break;
		}
	}
	return 0;
}
void		xr_waits_show	()
{
	extern void	xr_mt_parts_show();
	xr_mt_parts_show	();
	Msg	("* [time] second thread in %d samples: running %d, no core free %d, the rest waits",xr_samples,xr_running,xr_ready);
	for (u32 k=0; k<24 && xr_waits[k].count; k++)	{
		if (xr_waits[k].count*50<xr_samples)	continue;
		const char*				name	= "?";
		SceUID					owner	= 0;
		SceKernelMutexInfo		m; m.size = sizeof(m);
		SceKernelSemaInfo		s; s.size = sizeof(s);
		SceKernelThreadInfo		t; t.size = sizeof(t);
		if (sceKernelGetMutexInfo(xr_waits[k].id,&m)>=0)			{ name = m.name; owner = m.currentOwnerId; }
		else if (sceKernelGetSemaInfo(xr_waits[k].id,&s)>=0)		name = s.name;
		else	{
			static SceKernelEventFlagInfo	e; e.size = sizeof(e);
			if (sceKernelGetEventFlagInfo(xr_waits[k].id,&e)>=0)	name = e.name;
		}
		Msg	("* [time]   waits %d: type %x, %s (%x), held by %s",xr_waits[k].count,xr_waits[k].type,name,xr_waits[k].id,owner>0&&sceKernelGetThreadInfo(owner,&t)>=0?t.name:"-");
	}
	ZeroMemory(xr_waits,sizeof(xr_waits)); xr_samples = xr_running = xr_ready = 0;
}
static void	xr_sample		(bool busy)
{
	if (!xr_second_id)	{
		xr_second_id		= sceKernelGetThreadId();
		const SceUID	t	= sceKernelCreateThread("sampler",xr_sampler,0x10000100-32,16<<10,0,SCE_KERNEL_CPU_MASK_USER_2,0);
		if (t>=0)	{ sceKernelChangeThreadCpuAffinityMask(t,SCE_KERNEL_CPU_MASK_SYSTEM); sceKernelStartThread(t,0,0); }
	}
	xr_second_busy			= busy;
}
#else
void		xr_waits_show	()		{}
static void	xr_sample		(bool)	{}
#endif
u64			xr_thread_us	()			// the same without the counts of "profile"
{
#ifdef __vita__
	SceKernelThreadInfo	i; i.size = sizeof(i);
	return sceKernelGetThreadInfo(sceKernelGetThreadId(),&i)<0?0:i.runClocks;
#else
	timespec	t;
	clock_gettime	(CLOCK_THREAD_CPUTIME_ID,&t);
	return u64(t.tv_sec)*1000000+t.tv_nsec/1000;
#endif
}
static void __fastcall	xr_frame_slow	(void* p)	{ xr_slow_step s("each frame",typeid(*(pureFrame*)p).name()); rp_Frame(p); }
static void __fastcall	xr_render_slow	(void* p)	{ xr_slow_step s("render list",typeid(*(pureRender*)p).name()); rp_Render(p); }
static void		xr_job_slow		(fastdelegate::FastDelegate0<> job)
{
	size_t		id;	CopyMemory(&id,(const char*)&job+sizeof(void*),sizeof(id));
	if (id>4096)	id -= size_t(&mt_Thread);
	string32	name;	sprintf(name,"%d",int(id));
	xr_slow_step	s("job",name);
	job			();
}
ENGINE_API u64	xr_thread_run	()			// us this thread was running, not waiting
{
#ifdef __vita__
	SceKernelThreadInfo	i; i.size = sizeof(i);
	if (sceKernelGetThreadInfo(sceKernelGetThreadId(),&i)<0) return 0;
	xr_second_core[i.currentCpuId&3]++;
	xr_second_changes	= i.changeCpuCount;
	return i.runClocks;
#else
	return 0;
#endif
}
// "profile": each part of seqFrameMT (sound, physics, net) on its own, by its class
struct xr_mt_part { void* object; u64 ticks, longest; u32 count; };
static xr_mt_part	xr_mt_parts[8];
static void __fastcall	xr_frame_timed	(void* p)
{
	const u64	t	= CPU::QPC();
	rp_Frame		(p);
	const u64	d	= CPU::QPC()-t;
	for (u32 i=0; i<8; i++)	{
		xr_mt_part&	m	= xr_mt_parts[i];
		if (m.count && m.object!=p)	continue;
		m.object = p; m.ticks += d; m.count++; if (d>m.longest) m.longest = d;
		return;
	}
}
void		xr_mt_parts_show	()
{
	const float	ms	= 1000.f/float(CPU::qpc_freq);
	for (u32 i=0; i<8 && xr_mt_parts[i].count; i++)	{
		xr_mt_part&	m	= xr_mt_parts[i];
		Msg	("* [time]   part of the second thread %s: %.2f ms each time, %u times, longest %.1f ms",typeid(*(pureFrame*)m.object).name(),float(m.ticks)*ms/float(m.count),m.count,float(m.longest)*ms);
	}
	ZeroMemory(xr_mt_parts,sizeof(xr_mt_parts));
	extern u64	xr_sound_lock_waits, xr_sound_lock_us, xr_sound_lock_longest;
	extern u64	xr_sound_open_count, xr_sound_open_ticks, xr_sound_open_longest, xr_sound_open_kb;
	Msg	("* [time]   sound: waited for the mixer %u times, %.1f ms in all, longest %.1f ms; opened %u files, %u KB, %.1f ms in all, longest %.1f ms",
		u32(xr_sound_lock_waits),float(xr_sound_lock_us)/1000.f,float(xr_sound_lock_longest)/1000.f,
		u32(xr_sound_open_count),u32(xr_sound_open_kb),float(xr_sound_open_ticks)*ms,float(xr_sound_open_longest)*ms);
	xr_sound_lock_waits = xr_sound_lock_us = xr_sound_lock_longest = 0;
	xr_sound_open_count = xr_sound_open_ticks = xr_sound_open_longest = xr_sound_open_kb = 0;
}
static void	xr_job_done		(const void* job, u64 ticks)
{
	size_t		id;	CopyMemory(&id,(const char*)job+sizeof(void*),sizeof(id));
	if (id>4096)	id -= size_t(&mt_Thread);		// smaller: a place in a virtual table
	for (u32 i=0; i<32; i++)	{
		xr_job&	j	= xr_jobs[i];
		if (j.count && j.id!=id)	continue;
		j.id = id; j.ticks += ticks; j.count++; if (ticks>j.longest) j.longest = ticks;
		return;
	}
}
#endif
#ifdef XR_PORT
// Set by xrGame (CustomMonster.cpp): the last thing the second thread does in a frame
ENGINE_API void	(*xr_second_ends)() = 0;
// Set by xrGame (Level.cpp). The first: its jobs are done, physics and sound come. The second: a script may be called from here on
ENGINE_API void	(*xr_second_half)() = 0;
ENGINE_API void	(*xr_scripts_needed)() = 0;
#include "../../platform/include/xr_pool.h"
int				xr_main_helps	= 1;		// "r_main_helps"
static void		xr_nap			()
{
#ifdef __vita__
	sceKernelDelayThread	(60);
#else
	Sleep					(0);
#endif
}
#endif
#ifdef XR_PORT
static int		xr_second_back	= 1;	// the second thread has come through mt_csLeave and waits for its next turn ("-serial" below)
#endif
void			xr_sound_place	(int place);		// x_ray.cpp
void 			mt_Thread	(void *ptr)	{
	while (true) {
		// waiting for Device permission to execute
		Device.mt_csEnter.Enter	();

		if (Device.mt_bMustExit) {
			Device.mt_bMustExit = FALSE;				// Important!!!
			Device.mt_csEnter.Leave();					// Important!!!
			return;
		}
		// we has granted permission to execute
		mt_Thread_marker			= Device.dwFrame;
#ifdef XR_PORT
		xr_sound_place				(2);
#endif
 
#ifdef XR_PORT
		if (xr_profile)	{
			const u64	began	= CPU::QPC(), run = xr_thread_run();
			xr_sample			(true);
			if (xr_second_go && began>xr_second_go)	xr_second_late += began-xr_second_go;
			for (u32 pit=0; pit<Device.seqParallel.size(); pit++)	{
				fastdelegate::FastDelegate0<>	job	= Device.seqParallel[pit];
				const u64	t	= CPU::QPC();
				xr_fixed_seed	(Device.dwFrame,pit+1);
				job				();
				xr_job_done		(&job,CPU::QPC()-t);
			}
			Device.seqParallel.clear_not_free	();
			const u64	t		= CPU::QPC();
			xr_fixed_seed	(Device.dwFrame,1000);
			xr_sound_place(1);
			if (xr_second_half)	xr_second_half();
			Device.seqFrameMT.Process	(xr_frame_timed);
			if (xr_second_ends)	xr_second_ends();
			if (xr_scripts_needed)	xr_scripts_needed();
			const u64	ended	= CPU::QPC();
			xr_sample			(false);
			xr_second_frame		+= ended-t;
			xr_second_wall		+= ended-began;
			xr_second_ticks		+= ended-began;
			xr_second_run		+= xr_thread_run()-run;
		} else {
		const u64	xr_began	= xr_overlay?CPU::QPC():0;
#endif
		for (u32 pit=0; pit<Device.seqParallel.size(); pit++)
#ifdef XR_PORT
			if (xr_fixed_seed(Device.dwFrame,pit+1), xr_slow)	xr_job_slow	(Device.seqParallel[pit]);	else
#endif
			Device.seqParallel[pit]	();
		Device.seqParallel.clear_not_free	();
#ifdef XR_PORT
		xr_fixed_seed	(Device.dwFrame,1000);
		xr_sound_place(1);
		if (xr_second_half)	xr_second_half();
		Device.seqFrameMT.Process	(xr_slow?xr_frame_slow:rp_Frame);
		if (xr_second_ends)	xr_second_ends();
		if (xr_scripts_needed)	xr_scripts_needed();
#else
		Device.seqFrameMT.Process	(rp_Frame);
#endif
#ifdef XR_PORT
		if (xr_began)	xr_second_ticks	+= CPU::QPC()-xr_began;
		}
#endif

		// now we give control to device - signals that we are ended our work
		Device.mt_csEnter.Leave	();
		// waits for device signal to continue - to start again
		Device.mt_csLeave.Enter	();
		// returns sync signal to device
		Device.mt_csLeave.Leave	();
#ifdef XR_PORT
		__atomic_store_n		(&xr_second_back,1,__ATOMIC_RELEASE);
#endif
	}
}

#include "IGame_Level.h"
void CRenderDevice::PreCache	(u32 amount)
{
	if (HW.Caps.bForceGPU_REF)	amount=0;
#ifdef DEDICATED_SERVER
	amount = 0;
#endif
	// Msg			("* PCACHE: start for %d...",amount);
	dwPrecacheFrame	= dwPrecacheTotal = amount;
	if(amount && !precache_light && g_pGameLevel)
	{
		precache_light					= ::Render->light_create();
		precache_light->set_shadow		(false);
		precache_light->set_position	(vCameraPosition);
		precache_light->set_color		(255,255,255);
		precache_light->set_range		(5.0f);
		precache_light->set_active		(true);
	}
}


int g_svDedicateServerUpdateReate = 100;

ENGINE_API xr_list<LOADING_EVENT>			g_loading_events;

#ifdef XR_PORT
ENGINE_API void			(*xr_second_after)() = 0;		// once the drawing and the second thread are both done. PHElement.cpp
ENGINE_API volatile bool	xr_second_runs	= false;	// the second thread is at work, perhaps on scripts (for the sampler of the PC test)
#endif
ENGINE_API extern u64	xr_frame_rest, xr_schedule_took;	// xrSheduler.cpp
void CRenderDevice::Run			()
{
//	DUMP_PHASE;
	g_bLoaded		= FALSE;
	MSG				msg;
    BOOL			bGotMsg;
	Log				("Starting engine...");
	thread_name		("X-RAY Primary thread");

	// Startup timers and calculate timer delta
	dwTimeGlobal				= 0;
	Timer_MM_Delta				= 0;
	{
		u32 time_mm			= timeGetTime	();
		while (timeGetTime()==time_mm);			// wait for next tick
		u32 time_system		= timeGetTime	();
		u32 time_local		= TimerAsync	();
		Timer_MM_Delta		= time_system-time_local;
	}

	// Start all threads
//	InitializeCriticalSection	(&mt_csEnter);
//	InitializeCriticalSection	(&mt_csLeave);
	mt_csEnter.Enter			();
	mt_bMustExit				= FALSE;
	thread_spawn				(mt_Thread,"X-RAY Secondary thread",0,0);

	// Message cycle
    PeekMessage					( &msg, NULL, 0U, 0U, PM_NOREMOVE );

	seqAppStart.Process			(rp_AppStart);

	CHK_DX(HW.pDevice->Clear(0,0,D3DCLEAR_TARGET,D3DCOLOR_XRGB(0,0,0),1,0));

#ifdef XR_PORT
	OnWM_Activate				(TRUE,0);	// there is no window to send it
#endif

#ifdef XR_PORT
	u64	xr_frame_began = 0, xr_shown = 0;
#endif
	while( WM_QUIT != msg.message  )
    {
        bGotMsg = PeekMessage( &msg, NULL, 0U, 0U, PM_REMOVE );
        if( bGotMsg )
        {
              TranslateMessage	( &msg );
              DispatchMessage	( &msg );
         }
        else
        {
			if (b_is_Ready) {

#ifdef DEDICATED_SERVER
				u32 FrameStartTime = TimerGlobal.GetElapsed_ms();
#endif
#ifdef XR_PORT
				extern bool	xr_profile;
				extern int	xr_overlay;
				if (xr_profile || xr_overlay)			g_bEnableStatGather	= TRUE; else
#endif
				if (psDeviceFlags.test(rsStatistic))	g_bEnableStatGather	= TRUE;
				else									g_bEnableStatGather	= FALSE;
				if(g_loading_events.size())
				{
					if( g_loading_events.front() () )
						g_loading_events.pop_front();
					
					pApp->LoadDraw				();
					continue;
				}else
#ifdef XR_PORT
				{ xr_frame_began = CPU::QPC(); xr_shown = 0; FrameMove(); }
#else
					FrameMove						( );
#endif

				// Precache
				if (dwPrecacheFrame)
				{
					float factor					= float(dwPrecacheFrame)/float(dwPrecacheTotal);
					float angle						= PI_MUL_2 * factor;
					vCameraDirection.set			(_sin(angle),0,_cos(angle));	vCameraDirection.normalize	();
					vCameraTop.set					(0,1,0);
					vCameraRight.crossproduct		(vCameraTop,vCameraDirection);

					mView.build_camera_dir			(vCameraPosition,vCameraDirection,vCameraTop);
				}

				// Matrices
				mFullTransform.mul			( mProject,mView	);
				RCache.set_xform_view		( mView				);
				RCache.set_xform_project	( mProject			);
				D3DXMatrixInverse			( (D3DXMATRIX*)&mInvFullTransform, 0, (D3DXMATRIX*)&mFullTransform);

				// *** Resume threads
				// Capture end point - thread must run only ONE cycle
				// Release start point - allow thread to run
#ifdef XR_PORT
				const u64	xr_render_began	= CPU::QPC();
#endif
#ifdef XR_PORT
				// "-fixed 33 -serial": draws only when the second thread is done, so that a sound started while drawing cannot come before its sounds one time and after
				// them the next
				static const bool	xr_serial	= xr_fixed && strstr(Core.Params,"-serial");
				if (xr_serial)	{ while (!__atomic_load_n(&xr_second_back,__ATOMIC_ACQUIRE)) Sleep(0); xr_second_back = 0; }
#endif
				mt_csLeave.Enter			();
#ifdef XR_PORT
				xr_second_go				= CPU::QPC();
				xr_second_runs				= true;
#endif
				mt_csEnter.Leave			();
				Sleep						(0);
#ifdef XR_PORT
				if (xr_serial)	{ while (mt_Thread_marker!=dwFrame) Sleep(0); mt_csEnter.Enter(); mt_csEnter.Leave(); }
#endif

#ifndef DEDICATED_SERVER
				Statistic->RenderTOTAL_Real.FrameStart	();
				Statistic->RenderTOTAL_Real.Begin		();
				if (b_is_Active)							{
					if (Begin())				{

#ifdef XR_PORT
						extern void	xr_lap(const char*);
						xr_lap									("other things in the render list");
#endif
#ifdef XR_PORT
						seqRender.Process						(xr_slow?xr_render_slow:rp_Render);
#else
						seqRender.Process						(rp_Render);
#endif
						if (psDeviceFlags.test(rsCameraPos) || psDeviceFlags.test(rsStatistic) || Statistic->errors.size())	
							Statistic->Show						();
#ifdef XR_PORT
						if (xr_overlay)							Statistic->Overlay	();
#endif
#ifdef XR_PORT
						const u64	xr_show		= CPU::QPC();
#endif
						End										();
#ifdef XR_PORT
						xr_shown	= CPU::QPC()-xr_show;		// may wait there for the screen: no work
#endif
#ifdef XR_PORT
						if (xr_profile)							Statistic->Profile	();
#endif
					}
				}
				Statistic->RenderTOTAL_Real.End			();
				Statistic->RenderTOTAL_Real.FrameEnd	();
				Statistic->RenderTOTAL.accum	= Statistic->RenderTOTAL_Real.accum;
#endif
				// *** Suspend threads
				// Capture startup point
				// Release end point - allow thread to wait for startup point
#ifdef XR_PORT
				extern u64	xr_ticks_wait, xr_ticks_render;
				const u64	xr_rendered	= CPU::QPC();
				xr_ticks_render			+= xr_rendered-xr_render_began;
#endif
#ifdef XR_PORT
				// Up to 13 ms in a fight with 30 people, and its core did nothing then: help with what is shared out. Between two looks it sleeps, for others to have the core
				if (xr_main_helps)	while (!mt_csEnter.TryEnter())	{ if (!xr_pool_help()) xr_nap(); }
				else
#endif
				mt_csEnter.Enter						();
#ifdef XR_PORT
				xr_second_runs							= false;
				if (xr_fixed)	{ extern void xr_boxes_take(); xr_boxes_take(); }	// SkeletonRigid.cpp
				if (xr_second_after)	xr_second_after();
#endif
#ifdef XR_PORT
				extern bool	xr_compact;
				if (xr_compact)	{ xr_compact = false; Memory.mem_compact(); }
#endif
				mt_csLeave.Leave						();
#ifdef XR_PORT
				xr_ticks_wait			+= CPU::QPC()-xr_rendered;
				xr_slow_note			("waiting","for the second thread",CPU::QPC()-xr_rendered);
				{
					const u64	all	= CPU::QPC()-xr_frame_began, other = xr_shown+xr_schedule_took;
					xr_frame_rest		= (xr_frame_rest + (all>other?all-other:0))/2;		// one frame is much like the next
				}
#endif

				// Ensure, that second thread gets chance to execute anyway
				if (dwFrame!=mt_Thread_marker)			{
					for (u32 pit=0; pit<Device.seqParallel.size(); pit++)
						Device.seqParallel[pit]			();
					Device.seqParallel.clear_not_free	();
					seqFrameMT.Process					(rp_Frame);
#ifdef XR_PORT
					if (xr_second_ends)	xr_second_ends();
					if (xr_scripts_needed)	xr_scripts_needed();
#endif
				}
#ifdef DEDICATED_SERVER
				u32 FrameEndTime = TimerGlobal.GetElapsed_ms();
				u32 FrameTime = (FrameEndTime - FrameStartTime);
				/*
				string1024 FPS_str = "";
				string64 tmp;
				strcat(FPS_str, "FPS Real - ");
				if (dwTimeDelta != 0)
					strcat(FPS_str, ltoa(1000/dwTimeDelta, tmp, 10));
				else
					strcat(FPS_str, "~~~");

				strcat(FPS_str, ", FPS Proj - ");
				if (FrameTime != 0)
					strcat(FPS_str, ltoa(1000/FrameTime, tmp, 10));
				else
					strcat(FPS_str, "~~~");
				
*/
				u32 DSUpdateDelta = 1000/g_svDedicateServerUpdateReate;
				if (FrameTime < DSUpdateDelta)
				{
					Sleep(DSUpdateDelta - FrameTime);
//					Msg("sleep for %d", DSUpdateDelta - FrameTime);
//					strcat(FPS_str, ", sleeped for ");
//					strcat(FPS_str, ltoa(DSUpdateDelta - FrameTime, tmp, 10));
				}

//				Msg(FPS_str);
#endif

			} else {
				Sleep		(100);
			}
			if (!b_is_Active)	Sleep	(1);
        }
    }
	seqAppEnd.Process		(rp_AppEnd);

	// Stop Balance-Thread
	mt_bMustExit			= TRUE;
	mt_csEnter.Leave		();
	while (mt_bMustExit)	Sleep(0);
//	DeleteCriticalSection	(&mt_csEnter);
//	DeleteCriticalSection	(&mt_csLeave);
}

void ProcessLoading(RP_FUNC *f);
#if defined(XR_PORT) && !defined(__vita__)
int xr_still = 0;
#endif
void CRenderDevice::FrameMove()
{
	dwFrame			++;
#ifdef XR_PORT
	if (xr_fixed)	{ xr_fixed_clock = xr_fixed_clock+CPU::qpc_freq*xr_fixed/1000; xr_fixed_seed(dwFrame,0); }
#endif

	dwTimeContinual	= TimerMM.GetElapsed_ms	();
#if defined(XR_PORT) && !defined(__vita__)
	extern int	xr_still;						// a test (game_pc.cpp): time stands still, so that pictures can be compared
	if (xr_still)	{
		Timer.Start		();
		fTimeDelta		=	0.f;
		dwTimeDelta		=	0;
	} else
#endif
	if (psDeviceFlags.test(rsConstantFPS))	{
		// 20ms = 50fps
		fTimeDelta		=	0.020f;			
		fTimeGlobal		+=	0.020f;
		dwTimeDelta		=	20;
		dwTimeGlobal	+=	20;
	} else {
		// Timer
		float fPreviousFrameTime = Timer.GetElapsed_sec(); Timer.Start();	// previous frame
		fTimeDelta = 0.1f * fTimeDelta + 0.9f*fPreviousFrameTime;			// smooth random system activity - worst case ~7% error
		if (fTimeDelta>.1f) fTimeDelta=.1f;									// limit to 15fps minimum

		if(Paused())		fTimeDelta = 0.0f;

//		u64	qTime		= TimerGlobal.GetElapsed_clk();
		fTimeGlobal		= TimerGlobal.GetElapsed_sec(); //float(qTime)*CPU::cycles2seconds;
		u32	_old_global	= dwTimeGlobal;
		dwTimeGlobal	= TimerGlobal.GetElapsed_ms	();	//u32((qTime*u64(1000))/CPU::cycles_per_second);
		dwTimeDelta		= dwTimeGlobal-_old_global;
	}

	// Frame move
	Statistic->EngineTOTAL.Begin	();
	if(!g_bLoaded) 
		ProcessLoading				(rp_Frame);
	else
#ifdef XR_PORT
		seqFrame.Process			(xr_slow?xr_frame_slow:rp_Frame);
#else
		seqFrame.Process			(rp_Frame);
#endif
	Statistic->EngineTOTAL.End	();
}

void ProcessLoading				(RP_FUNC *f)
{
	Device.seqFrame.Process				(rp_Frame);
	g_bLoaded							= TRUE;
}

ENGINE_API BOOL bShowPauseString = TRUE;
#include "IGame_Persistent.h"

void CRenderDevice::Pause(BOOL bOn, BOOL bTimer, BOOL bSound, LPCSTR reason)
{
	static int snd_emitters_ = -1;

	if (g_bBenchmark)	return;


#ifdef DEBUG
	Msg("pause [%s] timer=[%s] sound=[%s] reason=%s",bOn?"ON":"OFF", bTimer?"ON":"OFF", bSound?"ON":"OFF", reason);
#endif // DEBUG

#ifndef DEDICATED_SERVER	

	if(bOn)
	{
		if(!Paused())						
			bShowPauseString				= TRUE;

		if( bTimer && g_pGamePersistent->CanBePaused() )
			g_pauseMngr.Pause				(TRUE);
	
		if(bSound){
			snd_emitters_ =					::Sound->pause_emitters(true);
#ifdef DEBUG
			Log("snd_emitters_[true]",snd_emitters_);
#endif // DEBUG
		}
	}else
	{
		if( bTimer && /*g_pGamePersistent->CanBePaused() &&*/ g_pauseMngr.Paused() )
			g_pauseMngr.Pause				(FALSE);
		
		if(bSound)
		{
			if(snd_emitters_>0) //avoid crash
			{
				snd_emitters_ =				::Sound->pause_emitters(false);
#ifdef DEBUG
				Log("snd_emitters_[false]",snd_emitters_);
#endif // DEBUG
			}else {
#ifdef DEBUG
				Log("Sound->pause_emitters underflow");
#endif // DEBUG
			}
		}
	}

#endif

}

BOOL CRenderDevice::Paused()
{
	return g_pauseMngr.Paused();
};

void CRenderDevice::OnWM_Activate(WPARAM wParam, LPARAM lParam)
{
	u16 fActive						= LOWORD(wParam);
	BOOL fMinimized					= (BOOL) HIWORD(wParam);
	BOOL bActive					= ((fActive!=WA_INACTIVE) && (!fMinimized))?TRUE:FALSE;

	if (bActive!=Device.b_is_Active)
	{
		Device.b_is_Active				= bActive;

		if (Device.b_is_Active)	
		{
			Device.seqAppActivate.Process(rp_AppActivate);
#ifndef DEDICATED_SERVER
				ShowCursor			(FALSE);
#endif
		}else	
		{
			Device.seqAppDeactivate.Process(rp_AppDeactivate);
			ShowCursor				(TRUE);
		}
	}
}