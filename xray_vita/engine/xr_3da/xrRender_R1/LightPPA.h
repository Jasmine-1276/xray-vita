// LightPPA.h: interface for the CLightPPA class.
//
//////////////////////////////////////////////////////////////////////

#if !defined(AFX_LIGHTPPA_H__E5B97AC9_84A6_4773_9FEF_3BC5D1CEF8B6__INCLUDED_)
#define AFX_LIGHTPPA_H__E5B97AC9_84A6_4773_9FEF_3BC5D1CEF8B6__INCLUDED_
#pragma once

#include "../xrRender/light.h"
#ifdef XR_PORT
#include "../../../platform/include/xr_pool.h"
#endif

struct	CLightR_Vertex
{
	Fvector			P;
	Fvector			N;
	float			u0,v0;
	float			u1,v1;
};

class	CLightR_Manager
{
	xrXRC							xrc;
#ifdef XR_PORT
	// What a stalker's beam reaches, drawn by itself in place of the whole level once more: "r1_lamp_far".
	// Another core looks for these triangles; until it has them the beam is drawn in full
	struct	patch_vertex	{ Fvector P; u32 N,T,B,C; s16 u,v; };	// as the level's with light in its vertices: its programs are there
	struct	patch_face		{ Fvector n; float d; Fvector c; float r; };		// plane and sphere: all that each picture asks of most of them
	struct	patch	{
		light*						L;
		Fvector						P,D;			// where the lamp was when they were looked for
		float						range,cone;
		u32							used;			// ms
		xr_vector<patch_vertex>		v;				// three for each
		xr_vector<patch_face>		faces;
		float			moved		(const light* N) const;		// 1: as far as the list is good for
	};
	struct	search	{								// for one lamp at a time
		xr_beside					beside;
		xrXRC						xrc;
		patch						to;
		Fvector						up;
		bool						begun;
		u32							frame;
		xr_vector<std::pair<u32,u32> >	corners;	// vertex, corner
		xr_vector<Fvector>		normals;			// as long as the area
		search						() : beside("lamps' ground"), begun(false), frame(0)	{}
		static void	work			(void* self);
	};
	search							looking;
	xr_vector<patch*>				patches;
	ref_shader						patch_shader;
	ref_geom						patch_geom;
	bool			is_torch		(light* L);
	void			patch_take		();				// what the other core has found
	void			patch_ask		(light* L);
	bool			render_patch	(patch* W, light* L, const Fmatrix& real, float scale);
public:
	void			level_begin		();
	void			level_end		();
	void			show			(float frames);		// "profile"
private:
#endif
	xr_vector<light*>				selected_point;
	xr_vector<light*>				selected_spot;
public:
	CLightR_Manager					();
	virtual ~CLightR_Manager		();

	void			add				(light* L);
	void			render			();
	void			render_point	();
	void			render_spot		();
};

//////////////////////////////////////////////////////////////////////////
// binders for lighting
//////////////////////////////////////////////////////////////////////////
class cl_light_PR		: public R_constant_setup		{	virtual void setup	(R_constant* C);	};
class cl_light_C		: public R_constant_setup		{	virtual void setup	(R_constant* C);	};
class cl_light_XFORM	: public R_constant_setup		{	virtual void setup	(R_constant* C);	};

#endif // !defined(AFX_LIGHTPPA_H__E5B97AC9_84A6_4773_9FEF_3BC5D1CEF8B6__INCLUDED_)
