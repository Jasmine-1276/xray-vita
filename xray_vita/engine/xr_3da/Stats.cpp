#include "stdafx.h"
#include "GameFont.h"
#pragma hdrstop

#include "ISpatial.h"
#include "IGame_Persistent.h"
#include "Render.h"
#include "xr_object.h"
#include "IGame_Level.h"

int		g_ErrorLineCount	= 15;
Flags32 g_stats_flags		= {0};

// stats
DECLARE_RP(Stats);

class	optimizer	{
	float	average_	;
	BOOL	enabled_	;
public:
	optimizer	()		{
		average_	= 30.f;
//		enabled_	= TRUE;
//		disable		();
		// because Engine is not exist
		enabled_	= FALSE;
	}

	BOOL	enabled	()	{ return enabled_;	}
	void	enable	()	{ if (!enabled_)	{ Engine.External.tune_resume	();	enabled_=TRUE;	}}
	void	disable	()	{ if (enabled_)		{ Engine.External.tune_pause	();	enabled_=FALSE; }}
	void	update	(float value)	{
		if (value < average_*0.7f)	{
			// 25% deviation
			enable	();
		} else {
			disable	();
		};
		average_	= 0.99f*average_ + 0.01f*value;
	};
};
static	optimizer	vtune;

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////
BOOL			g_bDisableRedText	= FALSE;
CStats::CStats	()
{
	fFPS				= 30.f;
	fRFPS				= 30.f;
	fTPS				= 0;
	pFont				= 0;
	fMem_calls			= 0;
	RenderDUMP_DT_Count = 0;
	Device.seqRender.Add		(this,REG_PRIORITY_LOW-1000);
}

CStats::~CStats()
{
	Device.seqRender.Remove		(this);
	xr_delete		(pFont);
}

void _draw_cam_pos(CGameFont* pFont)
{
	float sz		= pFont->GetHeight();
	pFont->SetHeightI(0.02f);
	pFont->SetColor	(0xffffffff);
	pFont->Out		(10, 600, "CAMERA POSITION:  [%3.2f,%3.2f,%3.2f]",VPUSH(Device.vCameraPosition));
	pFont->SetHeight(sz);
	pFont->OnRender	();
}

#ifdef XR_PORT
extern bool	xr_profile;
#include "../xrCore/xr_slow.h"
// One thing after another on the main thread: xr_lap ends the one before and begins this one (0: none)
struct xr_stage { const char* name; u64 ticks; u32 calls, polys; };
static xr_stage	xr_stages[48];
static xr_stage*	xr_stage_now;
static u64		xr_stage_began;
static u32		xr_stage_calls, xr_stage_polys;
const char* volatile	xr_lap_last;	// the step the main thread is in, for the watchdog in app/game_main.cpp
void ENGINE_API	xr_lap	(const char* name)
{
	if (xr_slow)	{
		static u64	began;
		const u64	now	= CPU::QPC();
		if (xr_lap_last && began)	xr_slow_note("step",xr_lap_last,now-began);
		began		= now;
	}
	xr_lap_last		= name;
	if (!xr_profile && !xr_stage_now)	return;
	const u64	t = CPU::QPC();
	const u32	calls = RCache.stat.calls, polys = RCache.stat.polys;
	if (xr_stage_now)	{
		xr_stage_now->ticks	+= t-xr_stage_began;
		if (calls>=xr_stage_calls)	{ xr_stage_now->calls += calls-xr_stage_calls; xr_stage_now->polys += polys-xr_stage_polys; }
	}
	xr_stage_now	= 0;
	xr_stage_began	= t; xr_stage_calls = calls; xr_stage_polys = polys;
	if (!name || !xr_profile)	return;
	for (u32 k=0; k<48; k++)	if (!xr_stages[k].name || xr_stages[k].name==name)	{ xr_stages[k].name = name; xr_stage_now = &xr_stages[k]; return; }
}
// A texture or model read from the archive while the level is played, not while it loads: logged with its time ("-noprefetch" leaves
// the loading of the level's textures and of the prefetch lists to their first use)
void ENGINE_API	xr_loaded	(const char* what, const char* name, u64 began)
{
	if (!g_pGameLevel || Device.dwPrecacheFrame)	return;
	xr_slow_note	(what,name,CPU::QPC()-began);
	Msg	("* loaded while playing, frame %u: %s %s, %.1f ms",Device.dwFrame,what,name?name:"?",float(CPU::QPC()-began)*1000.f/float(CPU::qpc_freq));
}
extern void	xr_see_show		(float frames);		// r__see.cpp
extern void	xr_shadows_show	(float frames);		// LightShadows.cpp
extern void	xr_draw_times_show	(float frames);		// d3d9_gl.cpp
bool	xr_profile;			// "profile" in now.txt

// "r_overlay 1": a few lines at the top of the screen, worked out twice a second. The platform gives cores and memory
// (app/game_main.cpp on the Vita, tests/gl_pc.cpp on the PC).
int		xr_overlay;
// "profile": what "find: objects" spends, by kind of thing (FStaticRender.cpp)
u32		xr_found_count[3];		// in the list, drawn
static struct { const char* kind; u64 ticks; u32 count; } xr_found[32];
void	xr_found_object		(const char* kind, u64 ticks)
{
	for (u32 i=0; i<32; i++)	{
		if (xr_found[i].kind && xr_found[i].kind!=kind)	continue;
		xr_found[i].kind = kind; xr_found[i].ticks += ticks; xr_found[i].count++;
		return;
	}
}
u64		xr_second_ticks;		// device.cpp: ticks the second thread worked
bool	xr_perf_cores		(float use[4]);				// percent since the last call
void	xr_perf_memory		(char* text, u32 size);
static const u32	xr_frames_kept	= 300;				// 10 s at 30 fps, for the 1% lows
static float		xr_frame_ms[xr_frames_kept];
static u32			xr_frame_n;
static u64			xr_frame_last;
u64		xr_thread_us		();		// device.cpp
extern "C" { extern unsigned long long xr_gc_ticks; }
// The frame that ends here, if it was longer than "r_slow": its steps, the longest first. A step may be part of another one.
extern int		xr_slow_least;
static void	xr_slow_frame	()
{
	static u64		began, ran, gc;
	if (!xr_slow)	{ began = 0; return; }
	const float		ms		= 1000.f/float(CPU::qpc_freq);
	const float		all		= began?float(CPU::QPC()-began)*ms:0;
	if (all>float(xr_slow) && !Device.dwPrecacheFrame)	{
		const float	mine	= float(xr_thread_us()-ran)/1000.f;
		int			n		= _min(int(xr_slow_count),96);
		Msg	("* [slow] frame %u: %.1f ms, the main thread ran for %.1f; %u draws, scripts cleaned %.1f ms, %d steps over 1 ms",Device.dwFrame,all,mine,RCache.stat.calls,float(xr_gc_ticks-gc)*ms,n);
		for (int k=0; k<(xr_slow_least<1000?96:16); k++)	{
			int		b		= -1;
			for (int i=0; i<n; i++)	if (xr_slow_steps[i].ticks && (b<0 || xr_slow_steps[i].ticks>xr_slow_steps[b].ticks))	b = i;
			if (b<0)		break;
			xr_slow_kept&	s	= xr_slow_steps[b];
			Msg	(xr_slow_least<1000?"* [slow]   %.3f ms%s %s: %s":"* [slow]   %.1f ms%s %s: %s",float(s.ticks)*ms,s.thread==GetCurrentThreadId()?"":" (beside)",s.what,s.name);
			s.ticks			= 0;
		}
	}
	xr_slow_count	= 0;
	ran = xr_thread_us(); gc = xr_gc_ticks; began = CPU::QPC();		// without the time of this report
}
void	xr_overlay_frame	()		// device.cpp: after each picture is handed over
{
	xr_slow_frame	();
	if (!xr_overlay)	{ xr_frame_last = 0; xr_frame_n = 0; return; }
	const u64	now		= CPU::QPC();
	if (xr_frame_last)	xr_frame_ms[xr_frame_n++%xr_frames_kept] = float(double(now-xr_frame_last)*1000.0/double(CPU::qpc_freq));
	xr_frame_last		= now;
}
void CStats::Overlay()
{
	static CTimer	t;
	static u32		frames0;
	static bool		started;
	static string256	lines[5];
	// what the lines add up, each time: the stat timers are also emptied by "profile" every 5 s, so a smaller value starts again
	extern u64		xr_ticks_wait;
	u64* const		sums[]	= {&EngineTOTAL.accum,&Sheduler.accum,&UpdateClient.accum,&Physics.accum,&AI_Think.accum,&AI_Vis.accum,
								&RenderCALC.accum,&RenderDUMP.accum,&xr_ticks_wait,&TEST3.accum,&xr_second_ticks};
	const u32		n		= sizeof(sums)/sizeof(sums[0]);
	static u64		before[n];
	if (!xr_frame_n)	started = false;		// just turned on, perhaps again: no frame counted yet
	if (!started || t.GetElapsed_ms()>=500)	{
		const u32	frames	= xr_frame_n-frames0;
		if (started && frames)	{
			float	ms[n];
			for (u32 i=0; i<n; i++)	{
				const u64	v	= *sums[i];
				ms[i]			= float(double(v>=before[i]?v-before[i]:v)*1000.0/double(CPU::qpc_freq))/float(frames);
			}
			const float	wall	= float(t.GetElapsed_ms());
			// 1% lows: the slowest 1% of the frames kept, as fps
			const u32	kept	= _min(xr_frame_n,xr_frames_kept);
			float		sorted[xr_frames_kept];
			CopyMemory	(sorted,xr_frame_ms,kept*sizeof(float));
			std::sort	(sorted,sorted+kept);
			const u32	worst	= _max(1u,kept/100);
			float		slow	= 0;
			for (u32 i=kept-worst; i<kept; i++)	slow += sorted[i];
			slow		/= float(worst);
			sprintf		(lines[0],"%.1f fps  1%% low %.1f  frame %.1f ms  (longest of %u: %.1f ms)",1000.f*float(frames)/wall,1000.f/slow,wall/float(frames),kept,sorted[kept-1]);
			float		use[4];
			if (xr_perf_cores(use))	sprintf(lines[1],"cores %.0f%%  %.0f%%  %.0f%%  %.0f%%",use[0],use[1],use[2],use[3]);
			else					sprintf(lines[1],"cores -");
			sprintf		(lines[2],"update %.1f (schedule %.1f, objects %.1f, physics %.1f, AI %.1f)",ms[0],ms[1],ms[2],ms[3],ms[4]+ms[5]);
			sprintf		(lines[3],"find %.1f  draw %.1f  wait %.1f  show %.1f  2nd thread %.1f ms",ms[6],ms[7],ms[8],ms[9],ms[10]);
			xr_perf_memory	(lines[4],sizeof(lines[4]));
		}	else	{
			for (u32 i=0; i<5; i++)	lines[i][0] = 0;
			float		use[4];
			xr_perf_cores	(use);		// start counting
		}
		for (u32 i=0; i<n; i++)	before[i] = *sums[i];
		frames0		= xr_frame_n;
		started		= true;
		t.Start		();
	}
	CGameFont&	F	= *pFont;
	const float	h	= F.GetHeight();
	F.SetHeightI	(0.025f);
	F.OutSet		(float(Device.dwWidth)*0.30f,4.f);
	for (u32 i=0; i<5; i++)	{
		F.SetColor	(i==0?0xFFFFFF60:0xFFFFFFFF);
		F.OutNext	("%s",lines[i]);
	}
	F.OnRender		();
	F.SetHeight		(h);
}
extern "C" { extern int xr_gc_watch; unsigned long long xr_lua_clock() { return CPU::QPC(); } extern unsigned long long xr_gc_ticks; extern unsigned xr_gc_steps, xr_gc_rounds, xr_gc_bytes; extern unsigned long long xr_gc_longest[6], xr_gc_atomic[4]; }
u64		xr_gc_ticks_apart;
u64		xr_ticks_wait, xr_ticks_render;	// device.cpp: waiting for the second thread, all of the drawing
struct	xr_update { const char* name; u64 ticks; u64 longest; u32 count; };
extern	xr_update	xr_updates[48];		// xrSheduler.cpp
extern	u64			xr_ticks_static, xr_ticks_objects, xr_ticks_bones;	// r__dsgraph_build.cpp
struct	xr_job { size_t id; u64 ticks; u64 longest; u32 count; };
extern	xr_job		xr_jobs[32];		// device.cpp: the second thread
extern	u64			xr_second_late, xr_second_frame, xr_second_wall, xr_second_run;
extern	u32			xr_second_core[4], xr_second_changes;
extern	u32			xr_bones_done, xr_bones_kept, xr_small_count;
// The marks of xrGame/profiler.h. Only the main thread counts; own: without the marks inside
struct xr_mark { const char* name; u64 own, all; u32 count; bool known; xr_mark* next; };
static xr_mark*	xr_marks;
static DWORD	xr_mark_thread;
static u64		xr_mark_inside;			// ticks of the finished marks inside the present one
void ENGINE_API xr_mark_begin(xr_mark* m, u64* state)
{
	state[2]	= GetCurrentThreadId()==xr_mark_thread;
	if (!state[2])	return;
	state[1]	= xr_mark_inside; xr_mark_inside = 0;
	state[0]	= CPU::QPC();
}
void ENGINE_API xr_mark_end(xr_mark* m, u64* state)
{
	if (!state[2])	return;
	const u64	all	= CPU::QPC()-state[0];
	if (!m->known)	{ m->known = true; m->next = xr_marks; xr_marks = m; }
	m->all += all; m->own += all-_min(all,xr_mark_inside); m->count++;
	xr_mark_inside	= state[1]+all;
}
// The same by name: which object's script, which particles. name must be a shared_str's text: told apart by address
struct xr_name { const char* group; const char* name; u64 ticks; u64 longest; u32 count; };
static xr_name	xr_names[192];
void ENGINE_API xr_named(const char* group, const char* name, u64 ticks)
{
	if (GetCurrentThreadId()!=xr_mark_thread)	return;
	for (u32 i=0; i<192; i++)	{
		xr_name&	n	= xr_names[i];
		if (n.group && (n.group!=group || n.name!=name))	continue;
		n.group = group; n.name = name; n.ticks += ticks; n.count++; if (ticks>n.longest) n.longest = ticks;
		return;
	}
}
static void xr_names_show(float ms, float a)
{
	for (u32 k=0; k<40; k++)	{
		xr_name*	b	= 0;
		for (u32 i=0; i<192; i++)	if (xr_names[i].ticks && (!b || xr_names[i].ticks>b->ticks))	b = xr_names+i;
		if (!b || float(b->ticks)*ms<0.05f)	break;
		Msg	("* [time]   %s %.2f ms, %.1f a frame, longest %.1f ms: %s",b->group,float(b->ticks)*ms,float(b->count)*a,float(b->longest)*1000.f/float(CPU::qpc_freq),b->name?b->name:"?");
		b->ticks	= 0;
	}
	Memory.mem_fill	(xr_names,0,sizeof(xr_names));
}
static void xr_marks_show(float ms, float a)
{
	for (u32 k=0; k<32; k++)	{
		xr_mark*	b	= 0;
		for (xr_mark* m=xr_marks; m; m=m->next)	if (m->own && (!b || m->own>b->own))	b = m;
		if (!b || float(b->own)*ms<0.05f)	break;
		Msg	("* [time]   mark %.2f ms (with inner %.2f), %.1f a frame: %s",float(b->own)*ms,float(b->all)*ms,float(b->count)*a,b->name);
		b->own	= 0;
	}
	for (xr_mark* m=xr_marks; m; m=m->next)	{ m->own = m->all = 0; m->count = 0; }
}
void CStats::Profile()
{
	xr_mark_thread	= GetCurrentThreadId();
	static CTimer	t;
	static u32		frames, calls, polys, scenes;
	const struct { const char* name; CStatTimer* t; } all[] = {
		{"engine",&EngineTOTAL}, {"schedule",&Sheduler}, {"objects",&UpdateClient}, {"physics",&Physics}, {"AI think",&AI_Think}, {"AI see",&AI_Vis},
		{"find visible",&RenderCALC}, {"hidden test",&RenderCALC_HOM}, {"bones",&Animation}, {"draw",&RenderDUMP}, {"level",&RenderDUMP_HUD}, {"grass",&RenderDUMP_DT_Render},
		{"grass find",&RenderDUMP_DT_VIS}, {"lights",&RenderDUMP_Lights}, {"skin",&RenderDUMP_SKIN}, {"rest",&TEST2}, {"projector",&RenderDUMP_Pcalc}, {"shadows",&RenderDUMP_Scalc}, {"show",&TEST3}, {"wait",&RenderDUMP_Wait}, {"sound",&Sound}};
	const u32	n	= sizeof(all)/sizeof(all[0]);
	if (frames++)		{ calls += RCache.stat.calls; polys += RCache.stat.polys; }
	if (frames>1 && t.GetElapsed_ms()<5000)	return;
	if (frames>1)	{
		const float	f	= float(frames-1);
		string1024	s;	s[0] = 0;
		for (u32 i=0; i<n; i++)
			sprintf	(s+xr_strlen(s)," %s %.1f,",all[i].name,1000.f*float(double(all[i].t->accum)/double(CPU::qpc_freq))/f);
		Msg	("* [time] frame %.1f ms:%s %.0f draws, %.0f triangles",float(t.GetElapsed_ms())/f,s,calls/f,polys/f);
	}
	if (frames>1)	{
		const float	ms	= 1000.f/float(CPU::qpc_freq)/float(frames-1);
		Msg	("* [time] all drawing %.1f ms, waiting for the second thread %.1f ms, updates may take %.1f ms",float(xr_ticks_render)*ms,float(xr_ticks_wait)*ms,fShedulerLoad);
		const float	a	= 1.f/float(frames-1);
		extern u32	xr_schedule_late[3];
		extern int	xr_fight;	extern u32	xr_fight_asked[4], xr_fight_wrong[4];		// xrSheduler.cpp
		if (xr_fight==2)	Msg	("* [check] rays to the first solid thing: %u asked, %u different; functions by name: %u, %u; movement limits: %u, %u",
			xr_fight_asked[0],xr_fight_wrong[0],xr_fight_asked[1],xr_fight_wrong[1],xr_fight_asked[2],xr_fight_wrong[2]);
		extern u64	xr_fight_ticks[2][2];	extern u32	xr_fight_rays[2];		// xr_area_raypick.cpp
		if (xr_fight==2)	for (int k=0; k<2; k++)	if (xr_fight_rays[k])	{
			const float	us	= 1000000.f/float(CPU::qpc_freq)/float(xr_fight_rays[k]);
			Msg		("* [check] %s: %u rays, whole %.2f us each, to the first solid thing %.2f",k?"crosshair":"sight and aim",xr_fight_rays[k],float(xr_fight_ticks[k][0])*us,float(xr_fight_ticks[k][1])*us);
			xr_fight_ticks[k][0] = xr_fight_ticks[k][1] = 0; xr_fight_rays[k] = 0;
		}
		Msg	("* [time] script memory: %.1f MB, cleaning %.1f ms a frame within scripts, %.1f ms beside the drawing, %.0f steps a frame, %u rounds",float(xr_gc_bytes)/1048576.f,float(xr_gc_ticks-xr_gc_ticks_apart)*a*1000.f/float(CPU::qpc_freq),float(xr_gc_ticks_apart)*a*1000.f/float(CPU::qpc_freq),float(xr_gc_steps)*a,xr_gc_rounds);
		const float	gms	= 1000.f/float(CPU::qpc_freq);
		Msg	("* [time] longest cleaning at once %.1f ms; pieces: start %.1f, marking %.1f, end of marking %.1f (marks left %.1f, userdata %.1f, its marks %.1f, weak tables %.1f), strings %.1f, sweeping %.1f",xr_gc_longest[5]*gms,xr_gc_longest[0]*gms,xr_gc_longest[1]*gms,(xr_gc_atomic[0]+xr_gc_atomic[1]+xr_gc_atomic[2]+xr_gc_atomic[3])*gms,xr_gc_atomic[0]*gms,xr_gc_atomic[1]*gms,xr_gc_atomic[2]*gms,xr_gc_atomic[3]*gms,xr_gc_longest[2]*gms,_max(xr_gc_longest[3],xr_gc_longest[4])*gms);
		xr_gc_watch	= 1;
		for (int k=0; k<6; k++)	xr_gc_longest[k] = 0;
		for (int k=0; k<4; k++)	xr_gc_atomic[k] = 0;
		xr_gc_ticks = xr_gc_ticks_apart = 0; xr_gc_steps = xr_gc_rounds = 0;
		Msg	("* [time] updates: %.1f a frame, on average %.0f ms late, at most %u ms",float(xr_schedule_late[0])*a,float(xr_schedule_late[1])/float(_max(1u,xr_schedule_late[0])),xr_schedule_late[2]);
		xr_schedule_late[0] = xr_schedule_late[1] = xr_schedule_late[2] = 0;
		Msg	("* [time] find visible: level %.1f ms, objects %.1f ms (bones %.1f ms: %.1f models calculated, %.1f kept), %.0f too small",float(xr_ticks_static)*ms,float(xr_ticks_objects)*ms,float(xr_ticks_bones)*ms,float(xr_bones_done)*a,float(xr_bones_kept)*a,float(xr_small_count)*a);
		{
			extern u32	xr_bones_all;	extern u64	xr_ticks_bones_all;		// SkeletonRigid.cpp
			Msg	("* [time] bones of all models: %.1f a frame, %.2f ms; of these for drawing %.1f",float(xr_bones_all)*a,float(xr_ticks_bones_all)*ms,float(xr_bones_done)*a);
			extern u32	xr_ahead_done;	Msg	("* [time] bones calculated ahead by helpers: %.1f characters a frame",float(xr_ahead_done)*a);	xr_ahead_done = 0;
			xr_bones_all = 0; xr_ticks_bones_all = 0;
			extern u32	xr_far_updates[4];	// xr_object_list.cpp
			Msg	("* [time] characters over 150 m updated: %.1f a frame; asked for by a child of theirs %.1f, by drawing %.1f, by their scheduled update %.1f",float(xr_far_updates[0])*a,float(xr_far_updates[1])*a,float(xr_far_updates[2])*a,float(xr_far_updates[3])*a);
			xr_far_updates[0] = xr_far_updates[1] = xr_far_updates[2] = xr_far_updates[3] = 0;
			Msg	("* [time] find objects: %.1f in the list, %.1f drawn a frame",float(xr_found_count[0])*a,float(xr_found_count[1])*a);
			extern u64	xr_find_ticks[2][3];	extern u32	xr_find_checks[2], xr_find_frames[2];
			for (u32 w=0; w<2; w++)	if (xr_find_frames[w])	{
				const float	f	= 1000.f/float(CPU::qpc_freq)/float(xr_find_frames[w]);
				Msg	("* [time] find objects, %s way: asking the tree %.4f ms, sorting and asking all %.4f, the rest without the drawing %.4f; %u frames; %u compared, %u different",w?"new":"old",float(xr_find_ticks[w][0])*f,float(xr_find_ticks[w][1])*f,float(xr_find_ticks[w][2])*f,xr_find_frames[w],xr_find_checks[0],xr_find_checks[1]);
			}
			extern u64	xr_find_part[5];	extern u32	xr_find_got[5];
			if (xr_find_frames[1])	{
				const float	f	= 1000.f/float(CPU::qpc_freq)/float(xr_find_frames[1]), g = 1.f/float(xr_find_frames[1]);
				Msg	("* [time] asked for: sector %.1f (%.1f anew) %.4f ms, view %.1f %.4f, size %.1f %.4f, hidden %.1f (%.1f tested) %.4f",xr_find_got[0]*g,xr_find_got[4]*g,float(xr_find_part[0])*f,xr_find_got[1]*g,float(xr_find_part[1])*f,xr_find_got[2]*g,float(xr_find_part[2])*f,xr_find_got[3]*g,float(xr_find_part[4])*g,float(xr_find_part[3])*f);
			}
			extern u32	xr_find_spared[2];	extern ENGINE_API u32	xr_sector_count[3];
			Msg	("* [time] sectors: %.1f a frame looked for, %.1f known (%u wrong), not needed: %.1f too small, %.1f out of view",xr_sector_count[0]*a,xr_sector_count[1]*a,xr_sector_count[2],xr_find_spared[0]*a,xr_find_spared[1]*a);
			ZeroMemory(xr_sector_count,sizeof xr_sector_count); ZeroMemory(xr_find_spared,sizeof xr_find_spared);
			ZeroMemory(xr_find_part,sizeof xr_find_part); ZeroMemory(xr_find_got,sizeof xr_find_got);
			ZeroMemory(xr_find_ticks,sizeof xr_find_ticks); ZeroMemory(xr_find_checks,sizeof xr_find_checks); ZeroMemory(xr_find_frames,sizeof xr_find_frames);
			for (u32 k=0; k<6; k++)	{
				u32	best = 32;
				for (u32 i=0; i<32; i++)	if (xr_found[i].kind && xr_found[i].count && (best==32 || xr_found[i].ticks>xr_found[best].ticks))	best = i;
				if (best==32)	break;
				Msg	("* [time]   %s: %.2f ms, %.1f a frame",xr_found[best].kind,float(xr_found[best].ticks)*ms,float(xr_found[best].count)*a);
				xr_found[best].count = 0;
			}
			for (u32 i=0; i<32; i++)	{ xr_found[i].ticks = 0; xr_found[i].count = 0; }
			xr_found_count[0] = xr_found_count[1] = 0;
			extern u32	xr_rain_count[3];	// Rain.cpp
			if (xr_rain_count[0])	Msg	("* [time] rain: %.0f drops, %.1f born a frame, %.1f rays a frame",float(xr_rain_count[0])*a,float(xr_rain_count[1])*a,float(xr_rain_count[2])*a);
			xr_rain_count[0] = xr_rain_count[1] = xr_rain_count[2] = 0;
		}
		Msg	("* [time] second thread: starts %.1f ms late, works %.1f ms, of these running %.1f ms; sound, physics and net %.1f ms; on cores %d/%d/%d/%d, moved %d times",float(xr_second_late)*ms,float(xr_second_wall)*ms,float(xr_second_run)/1000.f*a,float(xr_second_frame)*ms,xr_second_core[0],xr_second_core[1],xr_second_core[2],xr_second_core[3],xr_second_changes);
		for (u32 k=0; k<48 && xr_stages[k].name; k++)	{
			Msg	("* [stage] %.2f ms, %.0f draws, %.0f triangles: %s",float(xr_stages[k].ticks)*ms,float(xr_stages[k].calls)*a,float(xr_stages[k].polys)*a,xr_stages[k].name);
			xr_stages[k].ticks = 0; xr_stages[k].calls = xr_stages[k].polys = 0;
		}
		xr_draw_times_show	(float(frames-1));
		xr_see_show			(float(frames-1));
		xr_shadows_show		(float(frames-1));
		extern void	xr_waits_show();	xr_waits_show	();
		for (u32 k=0; k<7; k++)	{
			u32	b	= 0;
			for (u32 i=1; i<32; i++)	if (xr_jobs[i].ticks>xr_jobs[b].ticks)	b = i;
			if (!xr_jobs[b].ticks)	break;
			Msg	("* [time]   job %d: %.1f ms a frame, %.1f a frame, longest %.1f ms",int(xr_jobs[b].id),float(xr_jobs[b].ticks)*ms,float(xr_jobs[b].count)*a,float(xr_jobs[b].longest)*1000.f/float(CPU::qpc_freq));
			xr_jobs[b].ticks	= 0;
		}
		for (u32 k=0; k<20; k++)	{		// the most expensive classes
			u32	b	= 0;
			for (u32 i=1; i<48; i++)	if (xr_updates[i].ticks>xr_updates[b].ticks)	b = i;
			if (!xr_updates[b].ticks)	break;
			Msg	("* [time]   %s: %.1f ms a frame, %.1f updates a frame, longest %.1f ms",xr_updates[b].name,float(xr_updates[b].ticks)*ms,float(xr_updates[b].count)/float(frames-1),float(xr_updates[b].longest)*1000.f/float(CPU::qpc_freq));
			xr_updates[b].ticks	= 0;
		}
	}
	if (frames>1)	xr_marks_show	(1000.f/float(CPU::qpc_freq)/float(frames-1),1.f/float(frames-1));
	if (frames>1)	xr_names_show	(1000.f/float(CPU::qpc_freq)/float(frames-1),1.f/float(frames-1));
	Memory.mem_fill	(xr_updates,0,sizeof(xr_updates));
	xr_ticks_wait	= xr_ticks_render = xr_ticks_static = xr_ticks_objects = xr_ticks_bones = 0;
	xr_bones_done	= xr_bones_kept = xr_small_count = 0;
	Memory.mem_fill	(xr_jobs,0,sizeof(xr_jobs));
	xr_second_late	= xr_second_frame = xr_second_wall = xr_second_run = 0;
	Memory.mem_fill	(xr_second_core,0,sizeof(xr_second_core));
	for (u32 i=0; i<n; i++)	{ all[i].t->accum = 0; all[i].t->count = 0; }
	frames = 1; calls = polys = 0;	t.Start();
}
#endif
void CStats::Show() 
{
	// Stop timers
	{
		EngineTOTAL.FrameEnd		();	
		Sheduler.FrameEnd			();	
		UpdateClient.FrameEnd		();	
		Physics.FrameEnd			();	
		ph_collision.FrameEnd		();
		ph_core.FrameEnd			();
		Animation.FrameEnd			();	
		AI_Think.FrameEnd			();
		AI_Range.FrameEnd			();
		AI_Path.FrameEnd			();
		AI_Node.FrameEnd			();
		AI_Vis.FrameEnd				();
		AI_Vis_Query.FrameEnd		();
		AI_Vis_RayTests.FrameEnd	();
		
		RenderTOTAL.FrameEnd		();
		RenderCALC.FrameEnd			();
		RenderCALC_HOM.FrameEnd		();
		RenderDUMP.FrameEnd			();	
		RenderDUMP_RT.FrameEnd		();
		RenderDUMP_SKIN.FrameEnd	();	
		RenderDUMP_Wait.FrameEnd	();	
		RenderDUMP_Wait_S.FrameEnd	();	
		RenderDUMP_HUD.FrameEnd		();	
		RenderDUMP_Glows.FrameEnd	();	
		RenderDUMP_Lights.FrameEnd	();	
		RenderDUMP_WM.FrameEnd		();	
		RenderDUMP_DT_VIS.FrameEnd	();	
		RenderDUMP_DT_Render.FrameEnd();	
		RenderDUMP_DT_Cache.FrameEnd();
		RenderDUMP_Pcalc.FrameEnd	();	
		RenderDUMP_Scalc.FrameEnd	();	
		RenderDUMP_Srender.FrameEnd	();	
		
		Sound.FrameEnd				();
		Input.FrameEnd				();
		clRAY.FrameEnd				();	
		clBOX.FrameEnd				();
		clFRUSTUM.FrameEnd			();
		
		netClient1.FrameEnd			();
		netClient2.FrameEnd			();
		netServer.FrameEnd			();
		
		TEST0.FrameEnd				();
		TEST1.FrameEnd				();
		TEST2.FrameEnd				();
		TEST3.FrameEnd				();

		g_SpatialSpace->stat_insert.FrameEnd		();
		g_SpatialSpace->stat_remove.FrameEnd		();
		g_SpatialSpacePhysic->stat_insert.FrameEnd	();
		g_SpatialSpacePhysic->stat_remove.FrameEnd	();
	}

	// calc FPS & TPS
	if (Device.fTimeDelta>EPS_S) {
		float fps  = 1.f/Device.fTimeDelta;
		//if (Engine.External.tune_enabled)	vtune.update	(fps);
		float fOne = 0.3f;
		float fInv = 1.f-fOne;
		fFPS = fInv*fFPS + fOne*fps;

		if (RenderTOTAL.result>EPS_S) {
			fTPS = fInv*fTPS + fOne*float(RCache.stat.polys)/(RenderTOTAL.result*1000.f);
			fRFPS= fInv*fRFPS+ fOne*1000.f/RenderTOTAL.result;
		}
	}
	{
		float mem_count		= float	(Memory.stat_calls);
		if (mem_count>fMem_calls)	fMem_calls	=	mem_count;
		else						fMem_calls	=	.9f*fMem_calls + .1f*mem_count;
		Memory.stat_calls	= 0		;
	}

	////////////////////////////////////////////////
	if (g_dedicated_server) return;
	////////////////////////////////////////////////
	int frm = 2000;
	div_t ddd = div(Device.dwFrame,frm);
	if( ddd.rem < frm/2.0f ){
		pFont->SetColor	(0xFFFFFFFF	);
		pFont->OutSet	(0,0);
		pFont->OutNext	(*eval_line_1);
		pFont->OutNext	(*eval_line_2);
		pFont->OutNext	(*eval_line_3);
		pFont->OnRender	();
	}

	CGameFont& F = *pFont;
	float		f_base_size	= 0.01f;
				F.SetHeightI	(f_base_size);

	if (vtune.enabled())	{
		float sz		= pFont->GetHeight();
		pFont->SetHeightI(0.02f);
		pFont->SetColor	(0xFFFF0000	);
		pFont->OutSet	(Device.dwWidth/2.0f+(pFont->SizeOf_("--= tune =--")/2.0f),Device.dwHeight/2.0f);
		pFont->OutNext	("--= tune =--");
		pFont->OnRender	();
		pFont->SetHeight(sz);
	};

	// Show them
	if (psDeviceFlags.test(rsStatistic))
	{
		static float	r_ps		= 0;
		static float	b_ps		= 0;
		r_ps						= .99f*r_ps + .01f*(clRAY.count/clRAY.result);
		b_ps						= .99f*b_ps + .01f*(clBOX.count/clBOX.result);

		CSound_stats				snd_stat;
		::Sound->statistic			(&snd_stat,0);
		F.SetColor	(0xFFFFFFFF	);

		F.OutSet	(0,0);
		F.OutNext	("FPS/RFPS:    %3.1f/%3.1f",fFPS,fRFPS);
		F.OutNext	("TPS:         %2.2f M",	fTPS);
		F.OutNext	("VERT:        %d/%d",		RCache.stat.verts,RCache.stat.calls?RCache.stat.verts/RCache.stat.calls:0);
		F.OutNext	("POLY:        %d/%d",		RCache.stat.polys,RCache.stat.calls?RCache.stat.polys/RCache.stat.calls:0);
		F.OutNext	("DIP/DP:      %d",			RCache.stat.calls);
#ifdef DEBUG
		F.OutSkip	();
		F.OutNext	("mapped:      %d",			g_file_mapped_memory);
		F.OutSkip	();
		F.OutNext	("SH/T/M/C:    %d/%d/%d/%d",RCache.stat.states,RCache.stat.textures,RCache.stat.matrices,RCache.stat.constants);
		F.OutNext	("RT/PS/VS:    %d/%d/%d",	RCache.stat.target_rt,RCache.stat.ps,RCache.stat.vs);
		F.OutNext	("DCL/VB/IB:   %d/%d/%d",   RCache.stat.decl,RCache.stat.vb,RCache.stat.ib);
#endif
		F.OutNext	("xforms:      %d",			RCache.stat.xforms);
		F.OutSkip	();

#define PPP(a) (100.f*float(a)/float(EngineTOTAL.result))
		F.OutNext	("*** ENGINE:  %2.2fms",EngineTOTAL.result);	
		F.OutNext	("Memory:      %2.2fa",fMem_calls);
		F.OutNext	("uClients:    %2.2fms, %2.1f%%, crow(%d)/active(%d)/total(%d)",UpdateClient.result,PPP(UpdateClient.result),UpdateClient_crows,UpdateClient_active,UpdateClient_total);
		F.OutNext	("uSheduler:   %2.2fms, %2.1f%%",Sheduler.result,		PPP(Sheduler.result));
		F.OutNext	("uSheduler_L: %2.2fms",fShedulerLoad);
		F.OutNext	("uParticles:  Qstart[%d] Qactive[%d] Qdestroy[%d]",	Particles_starting,Particles_active,Particles_destroy);
		F.OutNext	("spInsert:    o[%.2fms, %2.1f%%], p[%.2fms, %2.1f%%]",	g_SpatialSpace->stat_insert.result, PPP(g_SpatialSpace->stat_insert.result),	g_SpatialSpacePhysic->stat_insert.result, PPP(g_SpatialSpacePhysic->stat_insert.result));
		F.OutNext	("spRemove:    o[%.2fms, %2.1f%%], p[%.2fms, %2.1f%%]",	g_SpatialSpace->stat_remove.result, PPP(g_SpatialSpace->stat_remove.result),	g_SpatialSpacePhysic->stat_remove.result, PPP(g_SpatialSpacePhysic->stat_remove.result));
		F.OutNext	("Physics:     %2.2fms, %2.1f%%",Physics.result,		PPP(Physics.result));	
		F.OutNext	("  collider:  %2.2fms", ph_collision.result);	
		F.OutNext	("  solver:    %2.2fms, %d",ph_core.result,ph_core.count);	
		F.OutNext	("aiThink:     %2.2fms, %d",AI_Think.result,AI_Think.count);	
		F.OutNext	("  aiRange:   %2.2fms, %d",AI_Range.result,AI_Range.count);
		F.OutNext	("  aiPath:    %2.2fms, %d",AI_Path.result,AI_Path.count);
		F.OutNext	("  aiNode:    %2.2fms, %d",AI_Node.result,AI_Node.count);
		F.OutNext	("aiVision:    %2.2fms, %d",AI_Vis.result,AI_Vis.count);
		F.OutNext	("  Query:     %2.2fms",	AI_Vis_Query.result);
		F.OutNext	("  RayCast:   %2.2fms",	AI_Vis_RayTests.result);
		F.OutSkip	();
								   
#undef  PPP
#define PPP(a) (100.f*float(a)/float(RenderTOTAL.result))
		F.OutNext	("*** RENDER:  %2.2fms",RenderTOTAL.result);
		F.OutNext	("R_CALC:      %2.2fms, %2.1f%%",RenderCALC.result,	PPP(RenderCALC.result));	
		F.OutNext	("  HOM:       %2.2fms, %d",RenderCALC_HOM.result,	RenderCALC_HOM.count);
		F.OutNext	("  Skeletons: %2.2fms, %d",Animation.result,		Animation.count);
		F.OutNext	("R_DUMP:      %2.2fms, %2.1f%%",RenderDUMP.result,	PPP(RenderDUMP.result));	
		F.OutNext	("  Wait-L:    %2.2fms",RenderDUMP_Wait.result);	
		F.OutNext	("  Wait-S:    %2.2fms",RenderDUMP_Wait_S.result);	
		F.OutNext	("  Skinning:  %2.2fms",RenderDUMP_SKIN.result);	
		F.OutNext	("  DT_Vis/Cnt:%2.2fms",RenderDUMP_DT_VIS.result,RenderDUMP_DT_Count);	
		F.OutNext	("  DT_Render: %2.2fms",RenderDUMP_DT_Render.result);	
		F.OutNext	("  DT_Cache:  %2.2fms",RenderDUMP_DT_Cache.result);	
		F.OutNext	("  Wallmarks: %2.2fms, %d/%d - %d",RenderDUMP_WM.result,RenderDUMP_WMS_Count,RenderDUMP_WMD_Count,RenderDUMP_WMT_Count);
		F.OutNext	("  Glows:     %2.2fms",RenderDUMP_Glows.result);	
		F.OutNext	("  Lights:    %2.2fms, %d",RenderDUMP_Lights.result,RenderDUMP_Lights.count);
		F.OutNext	("  RT:        %2.2fms, %d",RenderDUMP_RT.result,RenderDUMP_RT.count);
		F.OutNext	("  HUD:       %2.2fms",RenderDUMP_HUD.result);	
		F.OutNext	("  P_calc:    %2.2fms",RenderDUMP_Pcalc.result);
		F.OutNext	("  S_calc:    %2.2fms",RenderDUMP_Scalc.result);
		F.OutNext	("  S_render:  %2.2fms, %d",RenderDUMP_Srender.result,RenderDUMP_Srender.count);
		F.OutSkip	();
		F.OutNext	("*** SOUND:   %2.2fms",Sound.result);
		F.OutNext	("  TGT/SIM/E: %d/%d/%d",  snd_stat._rendered, snd_stat._simulated, snd_stat._events);
		F.OutNext	("  HIT/MISS:  %d/%d",  snd_stat._cache_hits, snd_stat._cache_misses);
		F.OutSkip	();
		F.OutNext	("Input:       %2.2fms",Input.result);
		F.OutNext	("clRAY:       %2.2fms, %d, %2.0fK",clRAY.result,		clRAY.count,r_ps);
		F.OutNext	("clBOX:       %2.2fms, %d, %2.0fK",clBOX.result,		clBOX.count,b_ps);
		F.OutNext	("clFRUSTUM:   %2.2fms, %d",		clFRUSTUM.result,	clFRUSTUM.count	);
		F.OutSkip	();
		F.OutNext	("netClientRecv:   %2.2fms, %d",	netClient1.result,netClient1.count);
		F.OutNext	("netClientSend:   %2.2fms, %d",	netClient2.result,netClient2.count);
		F.OutNext	("netServer:   %2.2fms, %d",		netServer.result,netServer.count);
		F.OutSkip	();

		F.OutSkip	();
		F.OutNext	("TEST 0:      %2.2fms, %d",TEST0.result,TEST0.count);
		F.OutNext	("TEST 1:      %2.2fms, %d",TEST1.result,TEST1.count);
		F.OutNext	("TEST 2:      %2.2fms, %d",TEST2.result,TEST2.count);
		F.OutNext	("TEST 3:      %2.2fms, %d",TEST3.result,TEST3.count);
#ifdef DEBUG_MEMORY_MANAGER
		F.OutSkip	();
		F.OutNext	("str: cmp[%3d], dock[%3d], qpc[%3d]",Memory.stat_strcmp,Memory.stat_strdock,CPU::qpc_counter);
		Memory.stat_strcmp	=	0		;
		Memory.stat_strdock	=	0		;
		CPU::qpc_counter	=	0		;
#else // DEBUG_MEMORY_MANAGER
		F.OutSkip	();
		F.OutNext	("qpc[%3d]",CPU::qpc_counter);
		CPU::qpc_counter	=	0		;
#endif // DEBUG_MEMORY_MANAGER
//		F.OutSet	(640,0);
		F.OutSkip	();
		F.OutNext	("static:        %3.1f/%d",	RCache.stat.r.s_static.verts/1024.f,		RCache.stat.r.s_static.dips );
		F.OutNext	("flora:         %3.1f/%d",	RCache.stat.r.s_flora.verts/1024.f,			RCache.stat.r.s_flora.dips );
		F.OutNext	("  flora_lods:  %3.1f/%d",	RCache.stat.r.s_flora_lods.verts/1024.f,	RCache.stat.r.s_flora_lods.dips );
		F.OutNext	("dynamic:       %3.1f/%d",	RCache.stat.r.s_dynamic.verts/1024.f,		RCache.stat.r.s_dynamic.dips );
		F.OutNext	("  dynamic_sw:  %3.1f/%d",	RCache.stat.r.s_dynamic_sw.verts/1024.f,	RCache.stat.r.s_dynamic_sw.dips );
		F.OutNext	("  dynamic_inst:%3.1f/%d",	RCache.stat.r.s_dynamic_inst.verts/1024.f,	RCache.stat.r.s_dynamic_inst.dips );
		F.OutNext	("  dynamic_1B:  %3.1f/%d",	RCache.stat.r.s_dynamic_1B.verts/1024.f,	RCache.stat.r.s_dynamic_1B.dips );
		F.OutNext	("  dynamic_2B:  %3.1f/%d",	RCache.stat.r.s_dynamic_2B.verts/1024.f,	RCache.stat.r.s_dynamic_2B.dips );
		F.OutNext	("details:       %3.1f/%d",	RCache.stat.r.s_details.verts/1024.f,		RCache.stat.r.s_details.dips );

		//////////////////////////////////////////////////////////////////////////
		// Renderer specific
		F.SetHeightI						(f_base_size);
		F.OutSet						(200,0);
		Render->Statistics				(&F);

		//////////////////////////////////////////////////////////////////////////
		// Game specific
		F.SetHeightI						(f_base_size);
		F.OutSet						(400,0);
		g_pGamePersistent->Statistics	(&F);

		//////////////////////////////////////////////////////////////////////////
		// process PURE STATS
		F.SetHeightI						(f_base_size);
		seqStats.Process				(rp_Stats);
		pFont->OnRender					();
	};

	if( psDeviceFlags.test(rsStatistic) || psDeviceFlags.test(rsCameraPos) ){
		_draw_cam_pos					(pFont);
		pFont->OnRender					();
	};
#ifdef DEBUG
	//////////////////////////////////////////////////////////////////////////
	// PERF ALERT
	if (!g_bDisableRedText)
	{
		CGameFont&	F = *((CGameFont*)pFont);
		F.SetColor						(color_rgba(255,16,16,255));
		F.OutSet						(300,300);
		F.SetHeightI						(f_base_size*2);
		if (fFPS<30)					F.OutNext	("FPS       < 30:   %3.1f",	fFPS);
		if (RCache.stat.verts>500000)	F.OutNext	("Verts     > 500k: %d",	RCache.stat.verts);
		//if (RCache.stat.polys>500000)	F.OutNext	("Polys     > 500k: %d",	RCache.stat.polys);
		if (psDeviceFlags.test(rsStatistic))
		{
			if (RCache.stat.calls>1000)		F.OutNext	("DIP/DP    > 1k:   %d",	RCache.stat.calls);
			//if (RCache.stat.textures>1000)F.OutNext	("T_change  > 500:  %d",	RCache.stat.textures);
			if (RenderDUMP_DT_Count>1000)	F.OutNext	("DT_count  > 1000: %u",	RenderDUMP_DT_Count);
			F.OutSkip						();
			//if (fMem_calls>1500)			F.OutNext	("MMGR calls > 1500:%3.1f",	fMem_calls);
			if (Sheduler.result>3.f)		F.OutNext	("Update     > 3ms:	%3.1f",	Sheduler.result);
			if (UpdateClient.result>3.f)	F.OutNext	("UpdateCL   > 3ms: %3.1f",	UpdateClient.result);
			if (Physics.result>5.f)			F.OutNext	("Physics    > 5ms: %3.1f",	Physics.result);	
		}
	}

	//////////////////////////////////////////////////////////////////////////
	// Show errors
	if (!g_bDisableRedText && errors.size())
	{
		CGameFont&	F = *((CGameFont*)pFont);
		F.SetColor	(color_rgba(255,16,16,191));
		F.OutSet	(200,0);
		F.SetHeightI	(f_base_size);
#if 0
		for (u32 it=0; it<errors.size(); it++)
			F.OutNext("%s",errors[it].c_str());
#else
		for (u32 it=(u32)_max(int(0),(int)errors.size() - g_ErrorLineCount); it<errors.size(); it++)
			F.OutNext("%s",errors[it].c_str());
#endif
		F.OnRender	();
	}
#endif

	{
		EngineTOTAL.FrameStart		();	
		Sheduler.FrameStart			();	
		UpdateClient.FrameStart		();	
		Physics.FrameStart			();	
		ph_collision.FrameStart		();
		ph_core.FrameStart			();
		Animation.FrameStart		();	
		AI_Think.FrameStart			();
		AI_Range.FrameStart			();
		AI_Path.FrameStart			();
		AI_Node.FrameStart			();
		AI_Vis.FrameStart			();
		AI_Vis_Query.FrameStart		();
		AI_Vis_RayTests.FrameStart	();
		
		RenderTOTAL.FrameStart		();
		RenderCALC.FrameStart		();
		RenderCALC_HOM.FrameStart	();
		RenderDUMP.FrameStart		();	
		RenderDUMP_RT.FrameStart	();
		RenderDUMP_SKIN.FrameStart	();	
		RenderDUMP_Wait.FrameStart	();	
		RenderDUMP_Wait_S.FrameStart();	
		RenderDUMP_HUD.FrameStart	();	
		RenderDUMP_Glows.FrameStart	();	
		RenderDUMP_Lights.FrameStart();	
		RenderDUMP_WM.FrameStart	();	
		RenderDUMP_DT_VIS.FrameStart();	
		RenderDUMP_DT_Render.FrameStart();	
		RenderDUMP_DT_Cache.FrameStart();	
		RenderDUMP_Pcalc.FrameStart	();	
		RenderDUMP_Scalc.FrameStart	();	
		RenderDUMP_Srender.FrameStart();	
		
		Sound.FrameStart			();
		Input.FrameStart			();
		clRAY.FrameStart			();	
		clBOX.FrameStart			();
		clFRUSTUM.FrameStart		();
		
		netClient1.FrameStart		();
		netClient2.FrameStart		();
		netServer.FrameStart		();

		TEST0.FrameStart			();
		TEST1.FrameStart			();
		TEST2.FrameStart			();
		TEST3.FrameStart			();

		g_SpatialSpace->stat_insert.FrameStart		();
		g_SpatialSpace->stat_remove.FrameStart		();

		g_SpatialSpacePhysic->stat_insert.FrameStart();
		g_SpatialSpacePhysic->stat_remove.FrameStart();
	}
	dwSND_Played = dwSND_Allocated = 0;
	Particles_starting = Particles_active = Particles_destroy = 0;
}

void	_LogCallback				(LPCSTR string)
{
	if (string && '!'==string[0] && ' '==string[1])
		Device.Statistic->errors.push_back	(shared_str(string));
}

void CStats::OnDeviceCreate			()
{
	g_bDisableRedText				= strstr(Core.Params,"-xclsx")?TRUE:FALSE;

//	if (!strstr(Core.Params, "-dedicated"))
#ifndef DEDICATED_SERVER
	pFont	= xr_new<CGameFont>		("stat_font", CGameFont::fsDeviceIndependent);
#endif
	
	if(!pSettings->section_exist("evaluation")
		||!pSettings->line_exist("evaluation","line1")
		||!pSettings->line_exist("evaluation","line2")
		||!pSettings->line_exist("evaluation","line3") )
		FATAL	("");

	eval_line_1 = pSettings->r_string_wb("evaluation","line1");
	eval_line_2 = pSettings->r_string_wb("evaluation","line2");
	eval_line_3 = pSettings->r_string_wb("evaluation","line3");

	// 
#ifdef DEBUG
	if (!g_bDisableRedText)			SetLogCB	(_LogCallback);
#endif
}

void CStats::OnDeviceDestroy		()
{
	xr_delete	(pFont);
}

void CStats::OnRender				()
{
#ifdef DEBUG
	if (g_stats_flags.is(st_sound)){
		CSound_stats_ext				snd_stat_ext;
		::Sound->statistic				(0,&snd_stat_ext);
		CSound_stats_ext::item_vec_it	_I = snd_stat_ext.items.begin();
		CSound_stats_ext::item_vec_it	_E = snd_stat_ext.items.end();
		for (;_I!=_E;_I++){
			const CSound_stats_ext::SItem& item = *_I;
			if (item._3D){
				RCache.set_xform_world(Fidentity);
				RCache.set_Shader		(Device.m_SelectionShader);
				RCache.set_c			("tfactor",1,1,1,1);
				DU.DrawCross			(item.params.position, 0.5f, 0xFF0000FF, true );
				if (g_stats_flags.is(st_sound_min_dist))
					DU.DrawSphere		(Fidentity, item.params.position, item.params.min_distance, 0x400000FF,	0xFF0000FF, true, true);
				if (g_stats_flags.is(st_sound_max_dist))
					DU.DrawSphere		(Fidentity, item.params.position, item.params.max_distance, 0x4000FF00,	0xFF008000, true, true);
				xr_string out_txt		= (g_stats_flags.is(st_sound_info_name))?item.name.c_str():"";
				if (item.game_object){
					if (g_stats_flags.is(st_sound_ai_dist))
						DU.DrawSphere	(Fidentity, item.params.position, item.params.max_ai_distance, 0x80FF0000,0xFF800000,true,true);
					if (g_stats_flags.is(st_sound_info_object)){
						out_txt			+= "  (";
						out_txt			+= item.game_object->cNameSect().c_str();
						out_txt			+= ")";
					}
				}
				if (g_stats_flags.is_any(st_sound_info_name|st_sound_info_object))
					DU.OutText			(item.params.position, out_txt.c_str(),0xFFFFFFFF,0xFF000000);
			}
		}
	}
#endif
}
