#include "stdafx.h"
#include "FLOD.h"

#ifdef _EDITOR
#include "IGame_Persistent.h"
#include "Environment.h"
#else
#include "../IGame_Persistent.h"
#include "../Environment.h"
#endif

extern float	r_ssaLOD_A;
extern float	r_ssaLOD_B;

#ifdef XR_PORT
extern ENGINE_API int	xr_light_more;		// xrSheduler.cpp, console g_light_more
extern "C" { extern int xr_fast_check; }
u32						xr_trees_asked, xr_trees_wrong;
// The three largest, the largest first. false: two are equal, so it takes the sort to say which is which
ICF		bool	best_three		(const float* dot, u32 (&best)[3])
{
	u32		a = 0, b = 1, c = 2, t;
	if (dot[b]>dot[a])	{ t = a; a = b; b = t; }
	if (dot[c]>dot[b])	{ t = b; b = c; c = t; if (dot[b]>dot[a]) { t = a; a = b; b = t; } }
	for (u32 i=3; i<8; i++)	{
		if (!(dot[i]>dot[c]))		continue;
		if (!(dot[i]>dot[b]))		c = i;
		else if (!(dot[i]>dot[a]))	{ c = b; b = i; }
		else						{ c = b; b = a; a = i; }
	}
	best[0] = a; best[1] = b; best[2] = c;
	for (u32 i=0; i<8; i++)
		if ((i!=a && !(dot[i]<dot[a])) || (i!=a && i!=b && !(dot[i]<dot[b])) || (i!=a && i!=b && i!=c && !(dot[i]<dot[c])))	return false;
	return	true;
}
#endif
ICF		bool	pred_dot		(const std::pair<float,u32>& _1, const std::pair<float,u32>& _2)	{ return _1.first < _2.first; }
void R_dsgraph_structure::r_dsgraph_render_lods	(bool _setup_zb, bool _clear)
{
	if (_setup_zb)	mapLOD.getLR	(lstLODs)	;	// front-to-back
	else			mapLOD.getRL	(lstLODs)	;	// back-to-front
	if (lstLODs.empty())			return		;
 
	// *** Fill VB and generate groups
	u32		shid							= _setup_zb?SE_R1_LMODELS:SE_R1_NORMAL_LQ;
	FLOD*						firstV		= (FLOD*)lstLODs[0].pVisual;
	//Msg						("dbg_lods: shid[%d],firstV[%X]",shid,u32((void*)firstV));
	//Msg						("dbg_lods: shader[%X]",u32((void*)firstV->shader._get()));
	ref_selement				cur_S		= firstV->shader->E[shid];
	//Msg						("dbg_lods: shader_E[%X]",u32((void*)cur_S._get()));
	int							cur_count	= 0;
	u32							vOffset		;
	FLOD::_hw*					V			= (FLOD::_hw*)RCache.Vertex.Lock	(lstLODs.size()*4,firstV->geom->vb_stride, vOffset);
	float	ssaRange						= r_ssaLOD_A - r_ssaLOD_B;
	if		(ssaRange<EPS_S)	ssaRange	= EPS_S;
	for (u32 i=0; i<lstLODs.size(); i++)
	{
		// sort out redundancy
		R_dsgraph::_LodItem		&P		= lstLODs[i];
		if (P.pVisual->shader->E[shid]==cur_S)	cur_count++	;
		else {
			lstLODgroups.push_back	(cur_count);
			cur_S				= P.pVisual->shader->E[shid];
			cur_count			= 1;
		}

		// calculate alpha
		float	ssaDiff					= P.ssa - r_ssaLOD_B;
		float	scale					= ssaDiff/ssaRange	;
		int		iA						= iFloor	((1-scale)*255.f);	
		u32		uA						= u32		(clampr(iA,0,255));

		// calculate direction and shift
		FLOD*							lodV		=	(FLOD*)P.pVisual;
		Fvector							Ldir,shift	;
		Ldir.sub						(lodV->vis.sphere.P,Device.vCameraPosition).normalize();
		shift.mul						(Ldir,-.5f * lodV->vis.sphere.R);

		// gen geometry
		FLOD::_face*					facets		= lodV->facets;
		float							dot_best, dot_next, dot_next_2;
		u32								id_best, id_next;
#ifdef XR_PORT
		if (i+2<lstLODs.size())	{ const FLOD* next = (FLOD*)lstLODs[i+2].pVisual; xr_prefetch(&next->vis.sphere); xr_prefetch(next->normals); xr_prefetch((const char*)next->normals+32); xr_prefetch((const char*)next->normals+64); }
		float							dots	[8];
		u32								best	[3];
		for (u32 s=0; s<8; s++)			dots[s]		= Ldir.dotproduct(lodV->normals[s]);
		const bool						fast		= (xr_light_more&32) && best_three(dots,best);
		if (fast)	{
			id_best = best[0]; id_next = best[1];
			dot_best = dots[id_best]; dot_next = dots[id_next]; dot_next_2 = dots[best[2]];
			for (u32 k=0; k<2; k++)	{ const char* f = (const char*)&facets[best[k]]; xr_prefetch(f); xr_prefetch(f+32); xr_prefetch(f+64); xr_prefetch(f+96); }
		}
		if (!fast || xr_fast_check==1)
#endif
		{
		svector<std::pair<float,u32>,8>	selector	;
		for (u32 s=0; s<8; s++)			selector.push_back	(mk_pair(Ldir.dotproduct(lodV->normals[s]),s));
		std::sort						(selector.begin(),selector.end(),pred_dot);

#ifdef XR_PORT
		if (fast)	{
			xr_trees_asked++;
			if (id_best!=selector[7].second || id_next!=selector[6].second || dot_best!=selector[7].first || dot_next!=selector[6].first || dot_next_2!=selector[5].first)	xr_trees_wrong++;
		}
#endif
		dot_best	= selector	[selector.size()-1].first	;
		dot_next	= selector	[selector.size()-2].first	;
		dot_next_2	= selector	[selector.size()-3].first	;
		id_best		= selector	[selector.size()-1].second	;
		id_next		= selector	[selector.size()-2].second	;
		}

		// Now we have two "best" planes, calculate factor, and approx normal
		float	fA = dot_best, fB = dot_next, fC = dot_next_2;
		float	alpha	=	0.5f + 0.5f*(1-(fB-fC)/(fA-fC))	;
		int		iF		=	iFloor		(alpha*255.5f)		;
		u32		uF 		=	u32			(clampr	(iF,0,255))	;

		// Fill VB
		FLOD::_face&	FA				= facets[id_best]	;
		FLOD::_face&	FB				= facets[id_next]	;
		static int		vid [4]			= {3,0,2,1}			;
		for (u32 vit=0; vit<4; vit++)	{
			int			id	= vid[vit]			;
			V->p0.add	(FB.v[id].v,shift)		;
			V->p1.add	(FA.v[id].v,shift)		;
			V->n0		= lodV->normals[id_next]	;
			V->n1		= lodV->normals[id_best]	;
			V->sun_af	= color_rgba			(FB.v[id].c_sun,FA.v[id].c_sun,uA,uF);
			V->t0		= FB.v[id].t			;
			V->t1		= FA.v[id].t			;
			V->rgbh0	= FB.v[id].c_rgb_hemi	;
			V->rgbh1	= FA.v[id].c_rgb_hemi	;
			V++			;
		}
	}
	lstLODgroups.push_back		(cur_count);
	RCache.Vertex.Unlock		(lstLODs.size()*4,firstV->geom->vb_stride);

	// *** Render
	int current=0;
	RCache.set_xform_world		(Fidentity);
	for (u32 g=0; g<lstLODgroups.size(); g++)	{
		int p_count				= lstLODgroups[g];
		RCache.set_Element		(lstLODs[current].pVisual->shader->E[shid]);
		RCache.set_Geometry		(firstV->geom);
		RCache.Render			(D3DPT_TRIANGLELIST,vOffset,0,4*p_count,0,2*p_count);
		RCache.stat.r.s_flora_lods.add	(4*p_count);
		current	+=	p_count		;
		vOffset	+=	4*p_count	;
	}

	lstLODs.clear		();
	lstLODgroups.clear	();

	if (_clear)			mapLOD.clear			();
}
