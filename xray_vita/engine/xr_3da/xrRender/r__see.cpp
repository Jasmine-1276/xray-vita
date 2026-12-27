#include "stdafx.h"
// Leaves out the pieces of the level that had no visible pixel a short time ago.
// Each frame some pieces are tested: they are drawn after all the others of the level, and the GPU counts their visible pixels.
// The answer comes about two frames later. A piece without pixels is then not drawn until its next test.
// Things that move, and the hands, are drawn after the tests: so nothing is left out for being behind them.
// Transparent pieces, those of the second pass and things that lie still ("other") are tested where they are drawn anyway,
// so their order stays; they can be behind things that move, so they are tested more often. People and animals never are.
// Particle effects flicker: they are left out after three tests in a row without a pixel, and never within 10 m.
// Heat haze is drawn later, into another target: an effect of haze only is tested by drawing it once more without colour.
#ifdef XR_PORT
#include "r__see.h"
#include "r__level.h"
#include "../IRenderable.h"
#include "../Fmesh.h"
#include "../SkeletonAnimated.h"

extern void	xr_see_frame	(unsigned set);			// d3d9_gl.cpp: begins a set of at most XR_SEE_TESTS tests
extern void	xr_see_begin	(unsigned set, unsigned test);
extern void	xr_see_end		();
extern bool	xr_see_result	(unsigned set, unsigned tests, unsigned* pixels);	// false: not yet
#ifndef __vita__
extern bool	xr_piece_begin	(IRender_Visual* V, const Fmatrix* M);	// r__pieces.cpp
extern void	xr_piece_end	();
extern void	xr_pieces_kind	(const char* kind);
extern int	xr_pieces_wanted;
#endif
extern float	r_ssaGLOD_start, r_ssaGLOD_end;

int			xr_see_off;								// "see_off" in now.txt
int			xr_see_still	= 12;					// frames between two tests of a hidden piece, standing
int			xr_see_moving	= 3;					// and moving
u32			xr_see_corner	= 30;					// pixels of a piece that comes back while the camera moves
int			xr_see_visible	= 16;					// of a visible piece
bool		xr_see_on;								// the level is being collected for the picture
int			xr_see_hidden	= 6;					// of a hidden "other" one, standing
int			xr_see_others	= 1;					// "r__see_others": 0 leaves out pieces of the level's first pass only
int			xr_see_few		= 12;					// a piece over 10 m away with no more pixels than this is not worth a draw
int			xr_see_all;								// "r__see_all 1": every piece in every frame, to load the GPU with tests
bool		xr_see_things;
u32			xr_see_skipped, xr_see_tested, xr_see_back, xr_see_corners;

struct test { IRender_Visual* V; ShaderElement* sh; float ssa; u32 frame; bool other, drawn, far; bool effect, haze; Fmatrix M; IRenderable* O; };
const u32	SETS			= 4;
static xr_vector<test>	sets[SETS];
static bool				waits[SETS];
static u32				set_now, oldest;
static bool				can_test;
static xr_vector<test>	left_out;					// only for the PC test
struct late { test t; Fmatrix M; IRenderable* O; };
static xr_vector<late>	left_late;					// the same of "other"
static u32				epoch	= 1;				// what was known before counts no more
static Fvector			eye, look;
static float			fov;
static bool				moves, turns;
static u32				calm;						// after a corner nothing is left out until this frame, unless the camera stops

void	xr_see_forget	()							// the level goes
{
	for (u32 k=0; k<SETS; k++)	{ sets[k].clear(); waits[k] = false; }
	left_out.clear		();
	left_late.clear		();
	epoch				++;
}
void	xr_see_gone		(IRender_Visual* V)			// deleted: its answers are not to be written into it
{
	if (Device.dwFrame-V->xr_see.tested>64)	return;
	for (u32 k=0; k<SETS; k++)	for (u32 i=0; i<sets[k].size(); i++)	if (sets[k][i].V==V)	sets[k][i].V = 0;
}
void	xr_see_collect	()							// before the level is collected
{
	const float	step	= eye.distance_to(Device.vCameraPosition);
	moves				= step>.01f;
	turns				= look.dotproduct(Device.vCameraDirection)<.99999f;
	if (step>2.f || _abs(fov-Device.fFOV)>.01f)	epoch++;
	eye = Device.vCameraPosition; look = Device.vCameraDirection; fov = Device.fFOV;

	static unsigned		pixels[XR_SEE_TESTS];
	for (u32 n=0; n<SETS; n++, oldest=(oldest+1)%SETS)	{
		if (!waits[oldest])	continue;
		xr_vector<test>&	s	= sets[oldest];
		if (!xr_see_result(oldest,s.size(),pixels))	break;
		bool				corner	= false;
		for (u32 k=0; k<s.size(); k++)	{
			if (!s[k].V)	continue;
			xr_seen&		see	= s[k].V->xr_see;
			if (see.epoch!=epoch || s[k].frame<see.since || !s[k].drawn)	continue;
			if (s[k].far && pixels[k]<=u32(xr_see_few))	pixels[k] = 0;
			if (pixels[k] && see.hidden)	{ xr_see_back++; if (see.back<4) see.back++; if (moves && pixels[k]>xr_see_corner) corner = true; }
			if (s[k].effect)	{
				see.none	= pixels[k] ? 0 : u8(_min(int(see.none)+1,3));
				see.hidden	= see.none==3;
			} else see.hidden = !pixels[k];
		}
		waits[oldest]		= false;
		// Around a corner much comes into view together: draw all of it, and find out anew what is hidden
		if (corner)			{ epoch++; xr_see_corners++; calm = Device.dwFrame+10; }
	}
	can_test			= !waits[(set_now+1)%SETS];
	if (can_test)	{ set_now = (set_now+1)%SETS; sets[set_now].clear(); if (!waits[oldest]) oldest = set_now; }
	left_out.clear		();
	left_late.clear		();
	xr_see_on			= !xr_see_off;
}
static bool	is_far		(const Fvector& P, float R)	{ return Device.vCameraPosition.distance_to_sqr(P)>_sqr(R+10.f); }
// True: the piece is not to be put into the lists of the level
bool	xr_see_static	(IRender_Visual* V, ShaderElement* sh, float ssa)
{
	// Near and large: the ground and the walls around the camera can come into view at once, and fill it
	const Fsphere&	B	= V->vis.sphere;
	if (Device.vCameraPosition.distance_to_sqr(B.P)<_sqr(B.R+2.f))	{ V->xr_see.hidden = 0; return false; }
	const u32	F		= Device.dwFrame;
	if (moves && F<calm)	{ V->xr_see.hidden = 0; return false; }	// and "view" gets old: it counts as new then
	xr_seen&	see		= V->xr_see;
	const u32	turn	= u32(size_t(V)>>5)*2654435761u>>28;		// so that not all are tested at once
	const bool	fresh	= see.epoch!=epoch || F-see.view>1;
	see.view			= F;
	if (fresh)	{
		see.epoch		= epoch;
		see.since		= F;
		see.hidden		= 0;
		see.back		= 0;
		see.tested		= F-u32(xr_see_visible)-turn%8+(turn&3);	// in the next 3 frames
	}
	// Only the part inside the picture was tested
	if (see.partly && (turns||moves))	see.hidden = 0;
	// Pieces that keep coming back (behind leaves in the wind) are tested less often while they are visible
	const u32	wait	= !see.hidden ? (u32(xr_see_visible)<<see.back)+turn%8 : u32(moves?xr_see_moving:xr_see_still);
	if (xr_see_all)	see.tested = F-1000;
	if (F-see.tested>=wait)	{
		if (can_test && sets[set_now].size()<XR_SEE_TESTS)	{
			u32		planes	= RImplementation.ViewBase.getMask();
			test	t		= {V,sh,ssa,F,false,false,is_far(B.P,B.R)};
			sets[set_now].push_back	(t);
			see.tested		= F;
			see.partly		= fcvFully!=RImplementation.ViewBase.testSphere(V->vis.sphere.P,V->vis.sphere.R,planes);
			return true;
		}
		if (see.hidden && F-see.tested>wait+6)	see.hidden = 0;
	}
	if (!see.hidden)	return false;
	xr_see_skipped		++;
	V->vis.accept_frame	= 0;									// not for lamps either
#ifndef __vita__
	if (xr_pieces_wanted>0)	{ test t = {V,sh,ssa,F}; left_out.push_back(t); }
#endif
	return true;
}
// True: the piece is not to be put into the lists. If a test is due it is put there, and tested when it is drawn.
bool	xr_see_other	(IRender_Visual* V, ShaderElement* sh, float ssa, const Fvector& P, const Fmatrix* M, IRenderable* O, ShaderElement* haze)
{
	if (!xr_see_others)	return false;
	const bool	effect	= V->Type==MT_PARTICLE_EFFECT;
	if (V->Type==MT_PARTICLE_GROUP)	return false;
	if (!effect && O && O->renderable.visual && O->renderable.visual->dcast_PKinematicsAnimated())	return false;
	xr_seen&	see		= V->xr_see;
	const u32	F		= Device.dwFrame;
	const float	R		= V->vis.sphere.R;
	if (Device.vCameraPosition.distance_to_sqr(P)<_sqr(R+(effect?10.f:2.f)))	{ see.hidden = see.none = 0; return false; }
	if (moves && F<calm)	{ see.hidden = see.none = 0; return false; }
	const u32	turn	= u32(size_t(V)>>5)*2654435761u>>28;
	u32			where	= 0;
	if (M && !effect)	{ const u32* m = (const u32*)M; for (u32 k=0; k<16; k++) where = (where^m[k])*16777619u; }
	if (see.epoch!=epoch || F-see.view>1 || see.where!=where)	{
		const bool	moved = see.epoch==epoch && F-see.view<=1;
		see.epoch		= epoch;
		see.where		= where;
		see.since		= F;
		see.hidden		= 0;
		see.back		= 0;
		see.none		= 0;
		see.tested		= moved ? F-8 : F-u32(xr_see_visible)-turn%8+(turn&3);	// what moves is not tested until it lies still
	}
	see.view			= F;
	if (see.partly && (turns||moves))	see.hidden = 0;
	const u32	wait	= see.hidden ? u32(moves?xr_see_moving:xr_see_hidden) : see.none ? 3 : (u32(xr_see_visible)<<see.back)+turn%8;
	if (xr_see_all)	see.tested = F-1000;
	if (F-see.tested>=wait)	{
		if (can_test && sets[set_now].size()<XR_SEE_TESTS)	{
			u32			planes	= RImplementation.ViewBase.getMask();
			Fvector		C		= P;
			test		t		= {V,sh?sh:haze,ssa,F,true,false,is_far(P,R),effect,!sh,M?*M:Fidentity,O};
			see.at				= u8(sets[set_now].size());
			sets[set_now].push_back	(t);
			see.tested			= F;
			see.partly			= fcvFully!=RImplementation.ViewBase.testSphere(C,V->vis.sphere.R,planes);
			return false;
		}
		if (see.hidden && F-see.tested>wait+6)	see.hidden = 0;
	}
	if (!see.hidden)	return false;
	xr_see_skipped		++;
	V->vis.accept_frame	= 0;
#ifndef __vita__
	if (xr_pieces_wanted>0 && sh)	{ late l = {{V,sh,ssa,F},M?*M:Fidentity,O}; left_late.push_back(l); }
#endif
	return true;
}
bool	xr_see_begins	(IRender_Visual* V)
{
	const xr_seen&	see	= V->xr_see;
	if (!waits[set_now] || see.tested!=Device.dwFrame || see.at>=sets[set_now].size())	return false;
	test&		t		= sets[set_now][see.at];
	if (t.V!=V || !t.other || t.drawn || t.frame!=Device.dwFrame)	return false;
	t.drawn				= true;
	xr_see_begin		(set_now,see.at);
	return true;
}
void	xr_see_ends		()	{ xr_see_end(); }
static xr_vector<u32>	order;
static bool	by_state	(u32 x, u32 y)
{
	const test	&a = sets[set_now][x], &b = sets[set_now][y];
	if (a.sh!=b.sh)							return a.sh<b.sh;
	if (a.V->xr_buffer!=b.V->xr_buffer)		return a.V->xr_buffer<b.V->xr_buffer;
	return a.V->xr_indices<b.V->xr_indices;
}
static void	draw		(const test& t)
{
	RCache.set_Element				(t.sh);
	RImplementation.apply_lmaterial	();
	t.V->Render						(_sqrt(clampr((t.ssa-r_ssaGLOD_end)/(r_ssaGLOD_start-r_ssaGLOD_end),0.f,1.f)));
}
u32		xr_see_give		(xr_vector<xr_level_test>& to)	// instead of xr_see_draw: r__level.cpp draws them
{
	if (!xr_see_on)	return 0;
	xr_see_on			= false;
	xr_vector<test>&	s	= sets[set_now];
	if (!can_test || s.empty())	return 0;
	for (u32 k=0; k<s.size(); k++)	{
		if (s[k].other || !s[k].V)	continue;
		const xr_level_test	t	= {s[k].V,s[k].sh,s[k].ssa,k};
		to.push_back		(t);
		s[k].drawn			= true;
	}
	if (to.empty())			xr_see_frame	(set_now);	// the set is there for the "other" ones
	waits[set_now]			= true;
	xr_see_tested			+= s.size();
	return set_now;
}
void	xr_see_draw		()							// after the rest of the level, before what moves
{
	if (!xr_see_on)	return;
	xr_see_on			= false;
	xr_vector<test>&	s	= sets[set_now];
	if (can_test && s.size())	{
		RCache.set_xform_world	(Fidentity);
		// The "other" ones keep their numbers
		order.clear				();
		for (u32 k=0; k<s.size(); k++)	if (!s[k].other && s[k].V)	order.push_back(k);
		std::sort				(order.begin(),order.end(),by_state);
		xr_see_frame			(set_now);
		for (u32 n=0; n<order.size(); n++)	{
			const u32	k		= order[n];
			s[k].drawn			= true;
#ifndef __vita__
			xr_piece_begin		(s[k].V,0);
#endif
			xr_see_begin		(set_now,k);
			draw				(s[k]);
			xr_see_end			();
#ifndef __vita__
			xr_piece_end		();
#endif
		}
		waits[set_now]			= true;
		xr_see_tested			+= s.size();
	}
#ifndef __vita__
	// What would have been visible of the pieces that were left out
	if (left_out.size())	{
		RCache.set_xform_world	(Fidentity);
		xr_pieces_kind			("left out");
		for (u32 k=0; k<left_out.size(); k++)	{ xr_piece_begin(left_out[k].V,0); draw(left_out[k]); xr_piece_end(); }
		xr_pieces_kind			("level");
	}
#endif
}
void	xr_see_late		()
{
	if (waits[set_now])	{
		xr_vector<test>&	s	= sets[set_now];
		bool				any	= false;
		for (u32 k=0; k<s.size(); k++)	{
			test&		t		= s[k];
			if (!t.V || !t.haze || t.drawn || t.frame!=Device.dwFrame)	continue;
			any					= true;
			RCache.set_Element	(t.sh);
			RCache.set_xform_world	(t.M);
			RImplementation.apply_object	(t.O);
			RImplementation.apply_lmaterial	();
			RCache.set_ColorWriteEnable	(0);
			t.drawn				= true;
			xr_see_begin		(set_now,k);
			t.V->Render			(1.f);
			xr_see_end			();
		}
		if (any)	RCache.set_ColorWriteEnable	();
	}
#ifndef __vita__
	if (left_late.empty())	return;
	xr_pieces_kind				("left out");
	for (u32 k=0; k<left_late.size(); k++)	{
		late&		l			= left_late[k];
		if (!xr_piece_begin(l.t.V,&l.M))	continue;
		RCache.set_Element		(l.t.sh);
		RCache.set_xform_world	(l.M);
		RImplementation.apply_object	(l.O);
		RImplementation.apply_lmaterial	();
		l.t.V->Render			(_sqrt(clampr((l.t.ssa-r_ssaGLOD_end)/(r_ssaGLOD_start-r_ssaGLOD_end),0.f,1.f)));
		xr_piece_end			();
	}
	left_late.clear				();
#endif
}
void	xr_see_show		(float frames)				// "profile", see Stats.cpp
{
	Msg	("* [see] a frame: %.0f pieces left out, %.0f tested, %.1f came back; %u corners",xr_see_skipped/frames,xr_see_tested/frames,xr_see_back/frames,xr_see_corners);
	xr_see_skipped = xr_see_tested = xr_see_back = xr_see_corners = 0;
}
#endif
