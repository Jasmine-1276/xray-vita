#include "stdafx.h"
// Draws the level's pieces on the drawing thread (r_level_core). The game's thread hands over the sorted lists that it has collected, and
// what the shaders need besides: the values of their constants and the textures that change. The drawing thread then sorts and draws,
// while the game goes on. It uses no RCache and nothing else that the game's thread may change meanwhile:
// - the lists belong to the job until it is done; the game goes on collecting into those of an earlier one,
// - pieces, shaders and texture lists stay as they are while a level is loaded (level_Unload waits),
// - reference counts are not safe with two threads, so only plain pointers are used here.
// What is drawn, and in which order, is as in r_dsgraph_render_graph.
#ifdef XR_PORT
#include "r__see.h"
#include "r__level.h"
#include "../Fmesh.h"
#include "../IGame_Persistent.h"
#include "../Environment.h"
#include "FProgressive.h"
#include "FTreeVisual.h"
#include "../../../platform/include/xr_draw_core.h"
#include <atomic>

using namespace		R_dsgraph;

int					xr_level_core	= 0;			// the console's r_level_core
extern int			xr_draw_mode;					// platform/src/d3d9_gl.cpp
extern float		r_ssaHZBvsTEX, r_ssaGLOD_start, r_ssaGLOD_end;
extern float		ps_r__Tree_SBC;
extern u32			xr_textures_turn;				// SH_Texture.cpp: another number when a texture was loaded or let go
void				xr_tree_values	(float& scale, Fvector4& wave, Fvector4& wind);		// FTreeVisual.cpp

struct	xr_level_job	{
	struct table	{ R_constant_table* C; u32 at, vertex, pixel; };				// its values: "at" in regs, first those for vertices
	struct special	{ STextureList* T; IDirect3DBaseTexture9* s[8]; };				// films, and what else is not always the same picture
	mapNormalVS							map;
	xr_vector<table>					tables;
	xr_vector<Fvector4>					regs;
	xr_vector<special>					specials;
	xr_vector<xr_level_test>			tests;
	u32									test_set;
	float								glod_start, glod_end, hzb, tree_sbc, tree_scale;
	Fvector4							wave, wind;
	Fvector								ambient;
	bool								by_size;
	unsigned							place;
	bool								given;

	static void		run					(void* p)	{ ((xr_level_job*)p)->draw(); }
	void			draw				();
	void			pieces				(mapNormalItems& N);
	void			piece				(IRender_Visual* V, float ssa);
	void			tree				(FTreeVisual* V);
	void			window				(IRender_Mesh* M, const FSlideWindowItem& W, float lod);
	void			mesh				(IRender_Mesh* M, u32 vertices, u32 start, u32 triangles);
	void			constants			(R_constant_table* C);
	void			textures			(STextureList* T);
};
static xr_vector<xr_level_job*>			jobs;
static std::atomic<u32>					drawn_calls, drawn_verts, drawn_polys;		// for the statistics, a frame late
static shared_str						n_xform, n_consts, n_wave, n_wind, n_bias, n_scale, n_sun;

// --- The drawing thread. Only one job at a time is drawn, so what follows is there once
static R_constant_array					V_regs, P_regs;
static R_constant_table*				now_C;
static STextureList*					now_T;
static R_constant						*c_xform, *c_consts, *c_wave, *c_wind, *c_bias, *c_scale, *c_sun;
static bool								tree_known;
static xr_vector<mapNormalVS::TNode*>		sVS;
static xr_vector<mapNormalPS::TNode*>		sPS;
static xr_vector<mapNormalCS::TNode*>		sCS;
static xr_vector<mapNormalStates::TNode*>	sStates;
static xr_vector<mapNormalTextures::TNode*>	sTextures, sTexturesTemp;

template <class M, class N> static void	all_of	(M& m, xr_vector<N*>& to)
{
	to.clear	();
	for (N *n=m.begin(), *e=m.end(); n!=e; n++)	to.push_back(n);
}
struct	larger	{ template <class N> bool operator()	(const N* a, const N* b) const { return a->val.ssa>b->val.ssa; } };
struct	by_lists	{												// as cmp_textures_lex2_nrm, 3 and N
	u32		amount;
	bool	operator()	(const mapNormalTextures::TNode* N1, const mapNormalTextures::TNode* N2) const
	{
		const STextureList	&a = *N1->key, &b = *N2->key;
		if (amount!=2 && amount!=3)	return std::lexicographical_compare(a.begin(),a.end(),b.begin(),b.end());
		for (u32 k=0; k+1<amount; k++)	{
			if (a[k]<b[k])	return true;
			if (a[k]>b[k])	return false;
		}
		return a[amount-1]<b[amount-1];
	}
};
static bool	by_buffer	(const _NormalItem& a, const _NormalItem& b)	// as cmp_normal_items
{
	if (a.pVisual->xr_buffer!=b.pVisual->xr_buffer)	return a.pVisual->xr_buffer<b.pVisual->xr_buffer;
	return a.pVisual->xr_indices<b.pVisual->xr_indices;
}
static bool	by_ssa		(const _NormalItem& a, const _NormalItem& b)	{ return a.ssa>b.ssa; }
static bool	by_state	(const xr_level_test& a, const xr_level_test& b)
{
	if (a.sh!=b.sh)							return a.sh<b.sh;
	if (a.V->xr_buffer!=b.V->xr_buffer)		return a.V->xr_buffer<b.V->xr_buffer;
	return a.V->xr_indices<b.V->xr_indices;
}

void	xr_level_job::constants	(R_constant_table* C)
{
	if (now_C==C)	return;
	now_C				= C;
	tree_known			= false;
	for (u32 k=0; k<tables.size(); k++)	{
		const table&	t	= tables[k];
		if (t.C!=C)	continue;
		if (t.vertex)	{ CopyMemory(V_regs.c_f.access(0),&regs[t.at],t.vertex*sizeof(Fvector4)); V_regs.c_f.dirty(0,t.vertex); }
		if (t.pixel)	{ CopyMemory(P_regs.c_f.access(0),&regs[t.at+t.vertex],t.pixel*sizeof(Fvector4)); P_regs.c_f.dirty(0,t.pixel); }
		return;
	}
}
void	xr_level_job::textures	(STextureList* T)
{
	if (now_T==T)	return;
	now_T				= T;
	const special*	S	= 0;
	for (u32 k=0; k<specials.size(); k++)	if (specials[k].T==T)	{ S = &specials[k]; break; }
	u32				last	= 0;
	for (u32 k=0; k<T->size(); k++)	{
		const std::pair<u32,ref_texture>&	t	= (*T)[k];
		if (t.first>=8)	continue;
		last			= _max(last,t.first);
		const CTexture*	X	= t.second._get();
		if (X)			xr_direct::texture	(t.first,S?S->s[t.first]:X->pSurface);
	}
	for (last++; last<8; last++)	xr_direct::texture	(last,0);
}
static R_constant*	named	(const shared_str& n)
{
	for (u32 k=0; k<now_C->table.size(); k++)	if (now_C->table[k]._get()->name.equal(n))	return now_C->table[k]._get();
	return 0;
}
template <class A> static void	set_c	(R_constant* C, const A& a)
{
	if (!C)	return;
	if (C->destination&1)	P_regs.set	(C,C->ps,a);
	if (C->destination&2)	V_regs.set	(C,C->vs,a);
}
static void	set_c	(R_constant* C, float x, float y, float z, float w)	{ Fvector4 a; a.set(x,y,z,w); set_c(C,a); }
void	xr_level_job::tree		(FTreeVisual* V)
{
	if (!tree_known)	{
		tree_known		= true;
		c_xform = named(n_xform); c_consts = named(n_consts); c_wave = named(n_wave); c_wind = named(n_wind);
		c_bias = named(n_bias); c_scale = named(n_scale); c_sun = named(n_sun);
	}
	const float	s		= tree_sbc;
	const FTreeVisual::_5color	&scale = V->c_scale, &bias = V->c_bias;
	set_c				(c_xform,	V->xform);
	set_c				(c_consts,	tree_scale,tree_scale,0,0);
	set_c				(c_wave,	wave);
	set_c				(c_wind,	wind);
	set_c				(c_scale,	s*scale.rgb.x,				s*scale.rgb.y,				s*scale.rgb.z,				s*scale.hemi);
	set_c				(c_bias,	s*bias.rgb.x+ambient.x,		s*bias.rgb.y+ambient.y,		s*bias.rgb.z+ambient.z,		s*bias.hemi);
	set_c				(c_sun,		s*scale.sun,				s*bias.sun,0,0);
}
void	xr_level_job::mesh		(IRender_Mesh* M, u32 vertices, u32 start, u32 triangles)
{
	const SGeometry*	G	= M->rm_geom._get();
	xr_direct::geometry	(G->dcl._get()->dcl,G->vb,G->vb_stride,G->ib);
	if (const u32 n = P_regs.c_f.r_hi())	{ xr_direct::pixel_constants(&P_regs.c_f.access(0)->x,_min(n,u32(31))); P_regs.c_f.flush(); }	// as R_constants
	if (const u32 n = V_regs.c_f.r_hi())	{ xr_direct::vertex_constants(&V_regs.c_f.access(0)->x,n); V_regs.c_f.flush(); }
	xr_direct::triangles	(M->vBase,vertices,start,triangles);
	drawn_calls.fetch_add	(1,std::memory_order_relaxed);
	drawn_verts.fetch_add	(vertices,std::memory_order_relaxed);
	drawn_polys.fetch_add	(triangles,std::memory_order_relaxed);
}
void	xr_level_job::window	(IRender_Mesh* M, const FSlideWindowItem& W, float lod)
{
	const FSlideWindow&	SW	= W.sw[iFloor((1.f-lod)*float(W.count-1)+0.5f)];
	mesh				(M,SW.num_verts,M->iBase+SW.offset,SW.num_tris);
}
void	xr_level_job::piece		(IRender_Visual* V, float ssa)
{
	const float	lod		= _sqrt(clampr((ssa-glod_end)/(glod_start-glod_end),0.f,1.f));
	switch (V->Type)	{
	case MT_PROGRESSIVE:	{ FProgressive* P = static_cast<FProgressive*>(V); window(P,P->nSWI,lod); break; }
	case MT_TREE_ST:		{ FTreeVisual* T = static_cast<FTreeVisual*>(V); tree(T); mesh(T,T->vCount,T->iBase,T->dwPrimitives); break; }
	case MT_TREE_PM:		{ FTreeVisual_PM* T = static_cast<FTreeVisual_PM*>(V); tree(T); window(T,*T->pSWI,lod); break; }
	default:				{ Fvisual* F = static_cast<Fvisual*>(V); mesh(F,F->vCount,F->iBase,F->dwPrimitives); }
	}
}
void	xr_level_job::pieces	(mapNormalItems& N)
{
	std::sort			(N.begin(),N.end(),by_size?by_ssa:by_buffer);
	for (u32 k=0; k<N.size(); k++)	{
		piece			(N[k].pVisual,N[k].ssa);
	}
}
void	xr_level_job::draw		()
{
	xr_direct::begin	();
	now_C = 0; now_T = 0;
	V_regs.c_f.flush	(); P_regs.c_f.flush	();

	all_of				(map,sVS);
	std::sort			(sVS.begin(),sVS.end(),larger());
	for (u32 a=0; a<sVS.size(); a++)	{
		xr_direct::vertex_shader	(sVS[a]->key);
		mapNormalPS&		ps		= sVS[a]->val;		ps.ssa = 0;
		all_of				(ps,sPS);
		std::sort			(sPS.begin(),sPS.end(),larger());
		for (u32 b=0; b<sPS.size(); b++)	{
			xr_direct::pixel_shader		(sPS[b]->key);
			mapNormalCS&		cs		= sPS[b]->val;	cs.ssa = 0;
			all_of				(cs,sCS);
			std::sort			(sCS.begin(),sCS.end(),larger());
			for (u32 c=0; c<sCS.size(); c++)	{
				constants			(sCS[c]->key);
				mapNormalStates&	states	= sCS[c]->val;	states.ssa = 0;
				all_of				(states,sStates);
				std::sort			(sStates.begin(),sStates.end(),larger());
				for (u32 d=0; d<sStates.size(); d++)	{
					xr_direct::states	(sStates[d]->key);
					mapNormalTextures&	tex	= sStates[d]->val;	tex.ssa = 0;
					// As sort_tlist_nrm: the large ones by size, the others by texture
					const u32			amount	= tex.begin()->key->size();
					all_of				(tex,sTextures);
					if (amount<=1)		std::sort	(sTextures.begin(),sTextures.end(),larger());
					else	{
						sTexturesTemp.clear	();
						u32				n = 0;
						for (u32 e=0; e<sTextures.size(); e++)
							if (sTextures[e]->val.ssa>hzb)	sTextures[n++] = sTextures[e];
							else							sTexturesTemp.push_back	(sTextures[e]);
						std::sort		(sTextures.begin(),sTextures.begin()+n,larger());
						const by_lists	lists	= {amount};
						std::sort		(sTexturesTemp.begin(),sTexturesTemp.end(),lists);
						std::copy		(sTexturesTemp.begin(),sTexturesTemp.end(),sTextures.begin()+n);
					}
					for (u32 e=0; e<sTextures.size(); e++)	{
						textures		(sTextures[e]->key);
						mapNormalItems&	items	= sTextures[e]->val;	items.ssa = 0;
						pieces			(items);
						items.clear		();
					}
					tex.clear			();
				}
				states.clear		();
			}
			cs.clear			();
		}
		ps.clear			();
	}
	map.clear			();

	// Those that are tested, after all others: xr_see_draw
	if (tests.size())	{
		std::sort			(tests.begin(),tests.end(),by_state);
		xr_direct::see_frame	(test_set);
		for (u32 k=0; k<tests.size(); k++)	{
			const xr_level_test&	t	= tests[k];
			const SPass&	P	= *t.sh->passes[0]._get();
			xr_direct::states			(P.state._get()->state);
			xr_direct::pixel_shader		(P.ps._get()->ps);
			xr_direct::vertex_shader	(P.vs._get()->vs);
			constants					(P.constants._get());
			textures					(P.T._get());
			xr_direct::see_begin		(test_set,t.at);
			piece						(t.V,t.ssa);
			xr_direct::see_end			();
		}
	}
	xr_direct::end		();
}

// --- The game's thread
static void	know_textures	(xr_level_job& J, STextureList* T)
{
	if (T->xr_plain==xr_textures_turn)	return;
	bool					plain	= true;
	xr_level_job::special	S		= {T};
	for (u32 k=0; k<T->size(); k++)	{
		const u32			stage	= (*T)[k].first;
		CTexture*			X		= (*T)[k].second._get();
		if (!X || stage>=8)	continue;
		if (!X->flags.bLoaded || X->pTheora || X->pAVI || X->seqDATA.size())	{
			X->bind			(stage);						// loads it, or finds the picture for now. And sets it, which nobody asked for:
			CTexture*		had	= RCache.get_ActiveTexture(stage);
			HW.pDevice->SetTexture	(stage,had?had->pSurface:0);
		}
		if (X->pTheora || X->pAVI || X->seqDATA.size() || X->flags.bUser)	plain = false;
		S.s[stage]			= X->pSurface;
	}
	if (plain)				T->xr_plain	= xr_textures_turn;
	else					J.specials.push_back	(S);
}
static void	know_constants	(xr_level_job& J, R_constant_table* C)
{
	for (u32 k=0; k<J.tables.size(); k++)	if (J.tables[k].C==C)	return;
	RCache.set_Constants	((R_constant_table*)0);
	RCache.set_Constants	(C);
	R_constant_array		&v = RCache.get_ConstantCache_Vertex(), &p = RCache.get_ConstantCache_Pixel();
	const xr_level_job::table	t	= {C,u32(J.regs.size()),v.c_f.r_hi(),p.c_f.r_hi()};
	for (u32 k=0; k<t.vertex; k++)	J.regs.push_back	(*v.c_f.access(k));
	for (u32 k=0; k<t.pixel; k++)	J.regs.push_back	(*p.c_f.access(k));
	v.c_f.flush				(); v.b_dirty = FALSE;
	p.c_f.flush				(); p.b_dirty = FALSE;
	J.tables.push_back		(t);
}
// The game draws some pieces once more, with a shadow on them, as fine as they were drawn before: "last_lod". The job may be late with that
void	xr_level_lod		(IRender_Visual* V, float lod)
{
	if (V->Type==MT_PROGRESSIVE)	{ FProgressive* P = static_cast<FProgressive*>(V); P->last_lod = iFloor((1.f-lod)*float(P->nSWI.count-1)+0.5f); }
	else	{ FTreeVisual_PM* T = static_cast<FTreeVisual_PM*>(V); T->last_lod = iFloor((1.f-lod)*float(T->pSWI->count-1)+0.5f); }
}
static bool	strange;										// a kind of piece this file cannot draw
void	xr_level_seen		(IRender_Visual* V, float ssa)
{
	if (!xr_level_core)	return;
	switch (V->Type)	{
	case MT_PROGRESSIVE: case MT_TREE_PM:
		xr_level_lod	(V,_sqrt(clampr((ssa-r_ssaGLOD_end)/(r_ssaGLOD_start-r_ssaGLOD_end),0.f,1.f)));
	case MT_NORMAL: case MT_TREE_ST:	return;
	}
	if (!strange)	Msg	("! [level] a piece of type %d",V->Type);
	strange			= true;
}
static xr_level_job*	free_job	()
{
	// All of them each time: places are only comparable for so long
	for (u32 k=0; k<jobs.size(); k++)	if (jobs[k]->given && xr_draw_passed(jobs[k]->place))	jobs[k]->given = false;
	for (u32 k=0; k<jobs.size(); k++)	if (!jobs[k]->given)	return jobs[k];
	if (jobs.size()>=16)	return 0;							// lamps upon lamps: the game draws this one itself
	xr_level_job*	J		= xr_new<xr_level_job>	();
	J->given				= false;
	jobs.push_back			(J);
	Msg						("* [level] %d sets of lists",jobs.size());
	return J;
}
void	xr_level_forget		()								// the level goes, and its pieces
{
	xr_draw_drain			();
	for (u32 k=0; k<jobs.size(); k++)	xr_delete	(jobs[k]);
	jobs.clear				();
	strange					= false;
}
void	xr_level_drain		()	{ xr_draw_drain(); }

// True: "map" is drawn, and empty again
bool	xr_level_give		(mapNormalVS& map)
{
	if (!xr_level_core || strange || xr_d3d_watched())	return false;
	for (mapNormalVS::TNode *a=map.begin(), *e=map.end(); a!=e; a++)	if (!a->key)	return false;	// no shader: needs matrices

	if (!n_xform.size())	{ n_xform = "m_xform"; n_consts = "consts"; n_wave = "wave"; n_wind = "wind"; n_bias = "c_bias"; n_scale = "c_scale"; n_sun = "c_sun"; }
	xr_level_job*	free	= free_job	();
	if (!free)				return false;
	xr_level_job&	J		= *free;
	J.tables.clear			(); J.regs.clear(); J.specials.clear(); J.tests.clear();
	J.test_set				= xr_see_give	(J.tests);
	if (!map.size() && J.tests.empty())	return true;

	RCache.xr_flush_constants	();								// what was set, but not yet used
	for (mapNormalVS::TNode *a=map.begin(), *ae=map.end(); a!=ae; a++)
	for (mapNormalPS::TNode *b=a->val.begin(), *be=a->val.end(); b!=be; b++)
	for (mapNormalCS::TNode *c=b->val.begin(), *ce=b->val.end(); c!=ce; c++)	{
		know_constants		(J,c->key);
		for (mapNormalStates::TNode *d=c->val.begin(), *de=c->val.end(); d!=de; d++)
		for (mapNormalTextures::TNode *t=d->val.begin(), *te=d->val.end(); t!=te; t++)	know_textures	(J,t->key);
	}
	for (u32 k=0; k<J.tests.size(); k++)	{
		const SPass&	P	= *J.tests[k].sh->passes[0]._get();
		know_constants		(J,P.constants._get());
		know_textures		(J,P.T._get());
	}
	RCache.set_Constants	((R_constant_table*)0);

	J.map.swap				(map);
	J.glod_start			= r_ssaGLOD_start;
	J.glod_end				= r_ssaGLOD_end;
	J.hzb					= r_ssaHZBvsTEX;
	J.by_size				= xr_draw_mode==1;
	J.tree_sbc				= ps_r__Tree_SBC;
	xr_tree_values			(J.tree_scale,J.wave,J.wind);
	J.ambient				= g_pGamePersistent->Environment().CurrentEnv.ambient;
	J.given					= true;
	RCache.stat.calls		+= drawn_calls.exchange	(0,std::memory_order_relaxed);
	RCache.stat.verts		+= drawn_verts.exchange	(0,std::memory_order_relaxed);
	RCache.stat.polys		+= drawn_polys.exchange	(0,std::memory_order_relaxed);
	const bool	tested		= !J.tests.empty();
	const u32	test_set	= J.test_set;					// from the next line on the job belongs to the other thread
	xr_d3d_work				(xr_level_job::run,&J);
	J.place					= xr_draw_place	();
	if (tested)				xr_see_given	(test_set);
	return true;
}
#endif
