// LightShadows.h: interface for the CLightShadows class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(AFX_LIGHTSHADOWS_H__CFA216D9_CACB_4515_9FBE_7C531649168F__INCLUDED_)
#define AFX_LIGHTSHADOWS_H__CFA216D9_CACB_4515_9FBE_7C531649168F__INCLUDED_
#pragma once

#include "../xrRender/light.h"
#include "../xrRender/r__dsgraph_types.h"
#ifdef XR_PORT
#include "../../../platform/include/xr_pool.h"
#endif

class	CLightShadows			
{
private:
	//
	typedef	R_dsgraph::_MatrixItem	NODE;		
	struct	caster			{
		IRenderable*		O;
		Fvector				C;
		float				D;
#ifdef XR_PORT
		float				part;	// how much of the shadow is there at this distance, 0..1
#endif
		xr_vector<NODE>		nodes;
	};
	struct	shadow			{
#ifdef	DEBUG
		float				dbg_HAT;
#endif
		IRenderable*		O;
		int					slot;
		Fvector				C;
		Fmatrix				M;
		light*				L;
		float				E;
#ifdef XR_PORT
		float				part;
		struct lit			{ struct { u32 type; } flags; Fvector position, direction; float range, power; } at;	// the light as it was at start()
		Fvector				Op;		// and where the caster was
#endif
	};
#ifdef XR_PORT
	// The picture of a caster seen from a light stays in its square of RT_temp and is drawn anew only now and then
	struct	picture			{
		IRenderable*		O;
		light*				L;
		Fvector				Op;		// where the caster was
		Fvector				D;		// from the light to it
		Fmatrix				M;
		u32					wanted, drawn, seen;	// frames
		picture()			{ O=0; L=0; wanted=drawn=seen=0; }
	};
#endif
	struct	tess_tri		{
		Fvector				v[3];
		Fvector				N;
	};
public:
	struct	cache_item		{
		IRenderable*		O;
		Fvector				Op;
		light*				L;
		Fvector				Lp;
		u32					time;
		tess_tri*			tris;
		u32					tcnt;
#ifdef XR_PORT
		float				shown;	// rises after the shadow appears, 0..1
		Fsphere				S;		// around tris
		cache_item()		{ O=0; L=0; tris=0; time=0; tcnt=0; shown=0; }
#else
	
		cache_item()		{ O=0; L=0; tris=0; }
#endif
	};
public:
#ifdef XR_PORT
	void					settle			();		// waits until the ground is ready, if it was begun
#endif
private:
	IRenderable*			current;
	xr_vector<caster*>		casters_pool;
	xr_vector<caster*>		casters;
	xr_vector<shadow>		shadows;
	xr_vector<tess_tri>		tess;
	xr_vector<cache_item>	cache;
	xrXRC					xrc;
#ifdef XR_PORT
	xr_vector<picture>		pictures;
	void*					cleared;	// the surface that was cleared as a whole
	int						find_picture	(IRenderable* O, light* L);
	// Which ground the shadows fall on is found and cut beside the main thread, between start() and render()
	struct	run				{ u32 count; BOOL dither; };	// vertices of 'ready' drawn at once
	// Two of them in turn: the drawing core may still have the last picture's to draw, and waits for them itself ("r1_shadow_late")
	struct	ground			{
		xr_beside			beside;
		xr_vector<FVF::LIT>	ready;
		u32					ready_count;
		xr_vector<run>		runs;
		unsigned			place;		// in the orders, behind the draws that read this
		bool				ordered;
		struct reader		{ ground* G; BOOL dither; u32 run, at, from; }	readers[2];
		ground()			: beside("ground under shadows")	{ ready_count=0; place=0; ordered=false; }
		static UINT			give			(void* reader, const void** vertices);
	};
	ground					grounds[2];
	int						ground_now;
	CFrustum				view;
	struct					{ Fvector P; u32 time, frame; float delta; } now;	// the camera and the time of this picture
	friend void				xr_shadows_show	(float frames);
	// Finding and cutting the ground of one shadow needs nothing of the others: the main thread takes some of them if it comes too early
	struct	cutter			{ xrXRC xrc, ray; xr_vector<tess_tri> tess; };
	struct	work			{ cache_item* CI; int part; bool fresh, valid, none; int same; };
	cutter					cutters[2];		// the one who prepares, and the main thread when it helps
	xr_vector<work>			works;			// for each shadow
	xr_vector<u32>			cuts;			// those of them to be cut
	int						cut_stage;		// 0: not begun, 1: begun, 2: cuts may be taken
	int						cut_next, cut_done;
	void					cut				(u32 s_it, cutter& with);
	void					cut_some		(cutter& with);
	static void				prepare_beside	(void* p)	{ ((CLightShadows*)p)->prepare(); }
	void					prepare			();
#endif

	ref_rt					RT;
	ref_rt					RT_temp;
	ref_shader				sh_BlurTR;
	ref_shader				sh_BlurRT;
	ref_geom				geom_Blur;
	ref_shader				sh_World;
	ref_geom				geom_World;
	ref_shader				sh_Screen;
	ref_geom				geom_Screen;
private:
public:
	void					set_object		(IRenderable*	O);
	void					add_element		(NODE&			N);
	void					calculate		();
	void					render			();
#ifdef XR_PORT
	void					start			();		// once the light on things is calculated, before anything is drawn
#endif

	CLightShadows			();
	~CLightShadows			();
};

#endif // !defined(AFX_LIGHTSHADOWS_H__CFA216D9_CACB_4515_9FBE_7C531649168F__INCLUDED_)
