#pragma once
// "r_slow MS": what each frame longer than MS did, step by step (Stats.cpp prints it). Any thread; only steps of 1 ms and more are kept.
extern int	xr_slow;
void		xr_slow_note	(const char* what, const char* name, u64 ticks);
struct xr_slow_kept		{ const char* what; char name[72]; u64 ticks; DWORD thread; };
extern xr_slow_kept		xr_slow_steps[96];
extern volatile long	xr_slow_count;
struct xr_slow_step			// from here to the end of the block; name is read at the end
{
	const char*	what; const char* name; u64 began;
	xr_slow_step	(const char* w, const char* n=0)	: what(w), name(n), began(xr_slow?CPU::QPC():0)	{}
	~xr_slow_step	()								{ if (began) xr_slow_note(what,name,CPU::QPC()-began); }
};

// Where the time goes in the first frame of a level, which makes all its objects (Level.cpp reports it, "[load]"). Main thread only.
// Each kind counts its own time, without what another kind took inside it.
struct xr_load_kind		{ char name[56]; u64 own; u32 times; };
extern int	xr_loading;		// 1 while that frame runs
extern u64	xr_load_inner;
extern DWORD	xr_load_thread;
void		xr_load_note	(const char* name, u64 own);
void		xr_load_report	();
struct xr_load_part
{
	const char*	name; u64 began, outer;
	xr_load_part	(const char* n)	: name(n), began(0)	{ if (xr_loading && GetCurrentThreadId()==xr_load_thread) { outer = xr_load_inner; xr_load_inner = 0; began = CPU::QPC(); } }
	~xr_load_part	()	{ if (began) { const u64 all = CPU::QPC()-began; xr_load_note(name,all-xr_load_inner); xr_load_inner = outer+all; } }
};
// The same for another stage of loading, from here to the end of the block: its parts are logged at the end, "the rest" is what no part covers
struct xr_load_stage
{
	const char*	name; u64 began;
	xr_load_stage	(const char* n)	: name(n), began(0)	{ if (!xr_loading) { xr_load_thread = GetCurrentThreadId(); xr_load_inner = 0; xr_loading = 1; began = CPU::QPC(); } }
	~xr_load_stage	()
	{
		if (!began)	return;
		const u64	all = CPU::QPC()-began;
		const float	ms = 1000.f/float(CPU::qpc_freq);
		xr_loading	= 0;
		Msg			("* [load] %s: %.0f ms, the rest %.0f ms",name,float(all)*ms,float(all-xr_load_inner)*ms);
		xr_load_report	();
	}
};
