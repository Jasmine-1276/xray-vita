// LightPPA.cpp: implementation of the CLightPPA class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "LightPPA.h"
#include "../IGame_Persistent.h"
#include "../Environment.h"
#include "../FBasicVisual.h"
#include "../CustomHUD.h"

const u32	MAX_POLYGONS			=	1024*8;
const float MAX_DISTANCE			=	50.f;
const float	SSM_near_plane			=	.1f;
const float	SSM_tex_size 			=	32.f;

//////////////////////////////////////////////////////////////////////////
// binders for lighting
//////////////////////////////////////////////////////////////////////////
void cl_light_PR::setup		(R_constant* C)					{
	Fvector&	P	= RImplementation.r1_dlight_light->position;
	float		R	= RImplementation.r1_dlight_light->range;
	if (RImplementation.phase==CRender::PHASE_POINT)		RCache.set_c	(C,P.x,P.y,P.z,.5f/R);
	else													RCache.set_c	(C,P.x,P.y,P.z,1.f/R);
}
void cl_light_C::setup		(R_constant* C)					{
	Fcolor		_C	= RImplementation.r1_dlight_light->color;
				_C.mul_rgb	(RImplementation.r1_dlight_scale);
	RCache.set_c	(C,_C.r,_C.g,_C.b,1.f);
}
void cl_light_XFORM::setup	(R_constant* C)					{
	RCache.set_c	(C,RImplementation.r1_dlight_tcgen);
}

//////////////////////////////////////////////////////////////////////////
/*
IC void mk_vertex					(CLightR_Vertex& D, Fvector& P, Fvector& N, Fvector& C, float r2)
{
	D.P.set	(P);
	D.N.set	(P);
	D.u0	= (P.x-C.x)/r2+.5f; 
	D.v0	= (P.z-C.z)/r2+.5f;
	D.u1	= (P.y-C.y)/r2+.5f;
	D.v1	=.5f;
}

void CLightR_Manager::render_point	()
{
	// Implementation banned / non-working ?
	// return;

	// World/View/Projection
	float _43					 = Device.mProject._43;
	Device.mProject._43			-= 0.001f; 
	RCache.set_xform_world		(Fidentity);
	RCache.set_xform_project	(Device.mProject);

	RImplementation.r1_dlight_light		= selected_point.front();
	RCache.set_Shader					(hShader);
	for (xr_vector<light*>::iterator it=selected_point.begin(); it!=selected_point.end(); it++)
	{
		//		2. Set global light-params to be used by shading
		RImplementation.r1_dlight_light		= *it;
		light&	PPL							= *(*it);

		// Culling
		if (PPL.range<0.05f)														continue;
		if (PPL.color.magnitude_sqr_rgb()<EPS)										continue;
		float	alpha		= Device.vCameraPosition.distance_to(PPL.position)/MAX_DISTANCE;
		if (alpha>=1)																continue;
		if (!RImplementation.ViewBase.testSphere_dirty (PPL.position,PPL.range))	continue;

		// Calculations and rendering
		Device.Statistic->RenderDUMP_Lights.Begin();
		Fcolor				factor;
		factor.mul_rgba		(PPL.color,(1-alpha));
		RCache.set_c		(hPPAcolor,factor.r,factor.g,factor.b,1);
		{
			// Build bbox
			float				size_f	= PPL.range+EPS_L;
			Fvector				size;	
			size.set			(size_f,size_f,size_f);

			// Query collision DB (Select polygons)
			xrc.box_options		(0);
			xrc.box_query		(g_pGameLevel->ObjectSpace.GetStaticModel(),PPL.position,size);
			u32	triCount		= xrc.r_count	();
			if	(0==triCount)	return;
			CDB::TRI* tris		= g_pGameLevel->ObjectSpace.GetStaticTris();
			Fvector* verts		= g_pGameLevel->ObjectSpace.GetStaticVerts();

			// Lock
			RCache.set_Geometry		(hGeom);
			u32 triLock				= _min(256u,triCount);
			u32	vOffset;
			CLightR_Vertex* VB		= (CLightR_Vertex*)RCache.Vertex.Lock(triLock*3,hGeom->vb_stride,vOffset);

			// Cull and triangulate polygons
			Fvector	cam		= Device.vCameraPosition;
			float	r2		= PPL.range*2;
			u32		actual	= 0;
			for (u32 t=0; t<triCount; t++)
			{
				CDB::TRI&	T	= tris	[xrc.r_begin()[t].id];

				Fvector	V1		= verts[T.verts[0]];
				Fvector V2		= verts[T.verts[1]];
				Fvector V3		= verts[T.verts[2]];
				Fplane  Poly;	Poly.build(V1,V2,V3);

				// Test for poly facing away from light or camera
				if (Poly.classify(PPL.position)<0)	continue;
				if (Poly.classify(cam)<0)			continue;

				// Triangulation and UV0/UV1
				mk_vertex(*VB,V1,Poly.n,PPL.position,r2);	VB++;
				mk_vertex(*VB,V2,Poly.n,PPL.position,r2);	VB++;
				mk_vertex(*VB,V3,Poly.n,PPL.position,r2);	VB++;
				actual++;

				if (actual>=triLock)
				{
					RCache.Vertex.Unlock		(actual*3,hGeom->vb_stride);
					if (actual) RCache.Render	(D3DPT_TRIANGLELIST,vOffset,actual);
					actual						= 0;
					triLock						= _min(256u,triCount-t);
					VB							= (CLightR_Vertex*)RCache.Vertex.Lock(triLock*3,hGeom->vb_stride,vOffset);
				}
			}

			// Unlock and render
			RCache.Vertex.Unlock		(actual*3,hGeom->vb_stride);
			if (actual) RCache.Render	(D3DPT_TRIANGLELIST,vOffset,actual);
		}
		Device.Statistic->RenderDUMP_Lights.End	();
	}

	// Projection
	Device.mProject._43 = _43;
	RCache.set_xform_project	(Device.mProject);
}
*/

#ifdef XR_PORT
int			xr_lamp_cut	= 15;	// "r1_lamp_cut", a sum: 1 lamps whose light is out of the picture are left out, 2 the others draw only into their part of it,
								// 4 a lamp to all sides draws what is within its range, not all in a column 10 m wide,
								// 8 pieces of the level outside of the box around what is both lit and in view are left out. 0: as before
u32			xr_lamps	= 1;	// "r1_lamps", in the options menu: stalkers' flashlights. 0: as the game has them, 1: "r1_lamp_far" and "r1_lamp_glow" count, 2: they give no light (xrGame/Torch.cpp)
int			xr_lamp_glow = 5;	// "r1_lamp_glow": the small light around a stalker's head, beside the beam of the lamp, ends this many metres away. 0: always there
static xr_vector<Fvector>	xr_lamp_beams;	// where this frame's beams start
// How much of that light is left: it fades over the last 30% of the distance. Other lights to all sides, fires and artefacts, have no beam at their place
static float	xr_lamp_left	(light* L, const Fvector& eye)
{
	if (xr_lamps!=1 || xr_lamp_glow<=0 || L->range>2.f)	return 1.f;
	const float		left	= (1.f-eye.distance_to(L->position)/float(xr_lamp_glow))/.3f;
	if (left>=1.f)	return 1.f;
	for (u32 k=0; k<xr_lamp_beams.size(); k++)
		if (xr_lamp_beams[k].distance_to_sqr(L->position)<.01f)	return _max(left,0.f);
	return 1.f;
}
int			xr_lamp_log	= 0;	// "r1_lamp_log": that many lamps are written to the log
// The part of the picture that the light can reach, from the corners of its volume (bit 0 right, 1 up, 2 far). false: none
static bool	xr_lamp_rect	(const Fvector* C, Irect& R)
{
	const Fmatrix&	X	= Device.mFullTransform;
	const float		near_w = .05f;
	float			x[8],y[8],w[8], x0=1e9f,y0=1e9f,x1=-1e9f,y1=-1e9f;
	for (u32 k=0; k<8; k++)	{
		const Fvector&	P	= C[k];
		x[k]	= P.x*X._11+P.y*X._21+P.z*X._31+X._41;
		y[k]	= P.x*X._12+P.y*X._22+P.z*X._32+X._42;
		w[k]	= P.x*X._14+P.y*X._24+P.z*X._34+X._44;
	}
	#define XR_ADD(a,b,c)	{ const float sx=(a)/(c), sy=(b)/(c); x0=_min(x0,sx); x1=_max(x1,sx); y0=_min(y0,sy); y1=_max(y1,sy); }
	for (u32 k=0; k<8; k++)	{
		if (w[k]>=near_w)	XR_ADD(x[k],y[k],w[k]);
		for (u32 b=1; b<8; b<<=1)	{		// edges that pass behind the camera end at its plane
			const u32	o	= k|b;
			if (o==k || (w[k]>=near_w)==(w[o]>=near_w))	continue;
			const float	t	= (near_w-w[k])/(w[o]-w[k]);
			XR_ADD(x[k]+(x[o]-x[k])*t,y[k]+(y[o]-y[k])*t,near_w);
		}
	}
	#undef XR_ADD
	if (x0>=1.f || x1<=-1.f || y0>=1.f || y1<=-1.f || x0>x1)	return false;
	const float	W = float(RImplementation.Target->get_width()), H = float(RImplementation.Target->get_height());
	R.x1 = iFloor((_max(x0,-1.f)*.5f+.5f)*W)-1;	R.x2 = iCeil((_min(x1,1.f)*.5f+.5f)*W)+1;
	R.y1 = iFloor((.5f-_min(y1,1.f)*.5f)*H)-1;	R.y2 = iCeil((.5f-_max(y0,-1.f)*.5f)*H)+1;
	clamp(R.x1,0,int(W)); clamp(R.x2,0,int(W)); clamp(R.y1,0,int(H)); clamp(R.y2,0,int(H));
	return R.x1<R.x2 && R.y1<R.y2;
}
const Fbox*	xr_lamp_box	= 0;	// r__dsgraph_build.cpp: pieces of the level outside of it get no light from the lamp that is being drawn
static Fbox	xr_lamp_lit;
static const u32	xr_sides[6][4]	= { {0,1,3,2},{4,5,7,6},{0,1,5,4},{2,3,7,6},{0,2,6,4},{1,3,7,5} };
static void	xr_lamp_clip	(const Fvector* C, const CFrustum& F)
{
	for (u32 k=0; k<6; k++)	{
		sPoly		from, to;
		for (u32 i=0; i<4; i++)	from.push_back(C[xr_sides[k][i]]);
		const sPoly*	P	= F.ClipPoly(from,to);
		if (P)		for (u32 i=0; i<P->size(); i++)	xr_lamp_lit.modify((*P)[i]);
	}
}
// The box around all that is in the light's volume and in the camera's: the sides of each, cut off at the other. They do not meet: a box that meets nothing
static bool	xr_lamp_meet	(const Fvector* C, const Fmatrix& light)
{
	xr_lamp_lit.invalidate	();
	xr_lamp_clip			(C,RImplementation.ViewBase);
	Fmatrix			back, M = light;	D3DXMatrixInverse((D3DXMATRIX*)&back,0,(D3DXMATRIX*)&Device.mFullTransform);
	Fvector			eye[8];
	for (u32 k=0; k<8; k++)	{
		Fvector4	h;	const float x = k&1?1.f:-1.f, y = k&2?1.f:-1.f, z = k&4?1.f:0.f;
		h.x = x*back._11+y*back._21+z*back._31+back._41;	h.y = x*back._12+y*back._22+z*back._32+back._42;
		h.z = x*back._13+y*back._23+z*back._33+back._43;	h.w = x*back._14+y*back._24+z*back._34+back._44;
		eye[k].set	(h.x/h.w,h.y/h.w,h.z/h.w);
	}
	CFrustum		F;	F.CreateFromMatrix	(M,FRUSTUM_P_ALL);
	xr_lamp_clip			(eye,F);
	if (xr_lamp_lit.min.x<=xr_lamp_lit.max.x)	xr_lamp_lit.grow(.1f);
	return true;
}
int			xr_lamp_far	= 5;	// "r1_lamp_far": from this many metres on a stalker's beam brightens what the picture has there, the level only; whole at 1.4 times that. 0: never
int			xr_lamp_gain = 100;	// "r1_lamp_gain": how much, in percent of what came closest to the real light in the village at midnight
static D3DVERTEXELEMENT9	xr_patch_decl[]	= {
	{ 0, 0,		D3DDECLTYPE_FLOAT3,		D3DDECLMETHOD_DEFAULT,	D3DDECLUSAGE_POSITION,	0 },
	{ 0, 12,	D3DDECLTYPE_D3DCOLOR,	D3DDECLMETHOD_DEFAULT,	D3DDECLUSAGE_NORMAL,	0 },
	{ 0, 16,	D3DDECLTYPE_D3DCOLOR,	D3DDECLMETHOD_DEFAULT,	D3DDECLUSAGE_TANGENT,	0 },
	{ 0, 20,	D3DDECLTYPE_D3DCOLOR,	D3DDECLMETHOD_DEFAULT,	D3DDECLUSAGE_BINORMAL,	0 },
	{ 0, 24,	D3DDECLTYPE_D3DCOLOR,	D3DDECLMETHOD_DEFAULT,	D3DDECLUSAGE_COLOR,		0 },
	{ 0, 28,	D3DDECLTYPE_SHORT2,		D3DDECLMETHOD_DEFAULT,	D3DDECLUSAGE_TEXCOORD,	0 },
	D3DDECL_END()
};
// Lamps that people carry have a small light to all sides at the same place
bool		CLightR_Manager::is_torch	(light* L)
{
	if (L->xr_torch==1)		return true;
	if (L->range>20.f || int(Device.dwFrame)<L->xr_torch)	return false;
	xr_vector<ISpatial*>	near_by;
	g_SpatialSpace->q_sphere	(near_by,0,STYPE_LIGHTSOURCE,L->position,.1f);
	for (u32 k=0; k<near_by.size(); k++)	{
		light*		O		= (light*)near_by[k]->dcast_Light();
		if (O && O!=L && O->flags.type==IRender_Light::POINT && O->range<=2.f && O->position.distance_to_sqr(L->position)<.01f)	{ L->xr_torch = 1; return true; }
	}
	L->xr_torch				= int(Device.dwFrame)+64;
	return false;
}
const float	patch_move = .4f, patch_turn = deg2rad(10.f);	// how far a lamp may go from where its triangles were looked for
static u32	patch_searched, patch_found, patch_real, patch_drawn;
static u64	patch_ticks;
float		CLightR_Manager::patch::moved	(const light* N) const
{
	if (L!=N || range!=N->range || cone!=N->cone)	return 100.f;
	Fvector			dir		= N->direction;	dir.normalize();
	return			_max(P.distance_to(N->position)/patch_move,acosf(clampr(D.dotproduct(dir),-1.f,1.f))/patch_turn);
}
// On any thread: nothing of the lamp or the device here, only what patch_ask has written down
void		CLightR_Manager::search::work	(void* self)
{
	search&			S		= *(search*)self;
	patch&			W		= S.to;
	W.v.clear_not_free();	W.faces.clear_not_free();	S.corners.clear_not_free();	S.normals.clear_not_free();
	// A wider cone from further back holds every cone the lamp can have until it has moved that much
	const float		half	= _min(W.cone*.5f*1.42f+patch_turn,deg2rad(80.f)), back = patch_move/_sin(half);	// 1.42: the corners of the square picture
	Fmatrix			view,project,all;
	Fvector			from;	from.mad(W.P,W.D,-back);
	view.build_camera_dir	(from,W.D,S.up);
	project.build_projection(2.f*half,1.f,.05f,W.range+back+patch_move);
	all.mul					(project,view);
	CFrustum		F;		F.CreateFromMatrix(all,FRUSTUM_P_ALL);
	CDB::MODEL*		DB		= g_pGameLevel->ObjectSpace.GetStaticModel();
	const CDB::TRI*	T		= DB->get_tris();
	const Fvector*	V		= DB->get_verts();
	S.xrc.frustum_options	(0);
	S.xrc.frustum_query		(DB,F);
	for (CDB::RESULT* p=S.xrc.r_begin(); p!=S.xrc.r_end(); p++)	{
		const CDB::TRI&	t	= T[p->id];
		if (t.suppress_shadows)	continue;
		Fvector			e1,e2,n;
		e1.sub(V[t.verts[0]],V[t.verts[1]]);	e2.sub(V[t.verts[0]],V[t.verts[2]]);	n.crossproduct(e1,e2);
		if (n.square_magnitude()<EPS_S)	continue;
		for (u32 i=0; i<3; i++)	{
			S.corners.push_back	(std::make_pair(t.verts[i],u32(W.v.size())));
			patch_vertex	o;	o.P = V[t.verts[i]];	o.N = o.T = o.B = 0;	o.C = 0xffffffff;	o.u = o.v = 0;
			W.v.push_back		(o);
		}
		S.normals.push_back	(n);
	}
	// Normals as the level has them: smooth over the faces around a vertex, except at edges. With flat ones the ground is lit in bands
	std::sort				(S.corners.begin(),S.corners.end());
	for (u32 k=0, end; k<S.corners.size(); k=end)	{
		for (end=k; end<S.corners.size() && S.corners[end].first==S.corners[k].first; end++);
		for (u32 i=k; i<end; i++)	{
			const Fvector&	own	= S.normals[S.corners[i].second/3];
			const float		size= own.magnitude();
			Fvector			n	= own;
			for (u32 j=k; j<end; j++)	if (i!=j)	{
				const Fvector&	o	= S.normals[S.corners[j].second/3];
				if (own.dotproduct(o)>.6f*size*o.magnitude())	n.add(o);
			}
			n.normalize		();
			W.v[S.corners[i].second].N	= color_rgba(iFloor((n.x*.5f+.5f)*255.f+.5f),iFloor((n.y*.5f+.5f)*255.f+.5f),iFloor((n.z*.5f+.5f)*255.f+.5f),255);
		}
	}
	// Only now, as the normals needed their neighbours: without what the lamp cannot light from anywhere it may be before the next search
	u32				left	= 0;
	for (u32 k=0; k<S.normals.size(); k++)	{
		const patch_vertex*	v	= &W.v[k*3];
		Fvector			n	= S.normals[k];	n.normalize();
		const float		away= v[0].P.distance_to(W.P), slack = patch_move*1.5f;
		if (n.dotproduct(W.P)+slack<n.dotproduct(v[0].P)-.7f*(away+slack))	continue;
		if (_abs(n.dotproduct(W.P)-n.dotproduct(v[0].P))>W.range+slack)		continue;
		bool			out	= false;
		for (int i=0; i<F.p_count && !out; i++)	out = F.planes[i].classify(v[0].P)>0.f && F.planes[i].classify(v[1].P)>0.f && F.planes[i].classify(v[2].P)>0.f;
		if (out)		continue;
		patch_face		f;
		f.n				= n;
		f.d				= n.dotproduct(v[0].P);
		f.c.add(v[0].P,v[1].P).add(v[2].P).div(3.f);
		f.r				= _sqrt(_max(f.c.distance_to_sqr(v[0].P),_max(f.c.distance_to_sqr(v[1].P),f.c.distance_to_sqr(v[2].P))));
		W.faces.push_back	(f);
		for (u32 i=0; i<3; i++)	W.v[left*3+i] = W.v[k*3+i];
		left++;
	}
	W.v.resize				(left*3);
}
void		CLightR_Manager::patch_take	()
{
	// Nobody has begun it after some frames: then here. Without helpers at once
	if (!looking.begun || (!__atomic_load_n(&looking.beside.done,__ATOMIC_ACQUIRE) && xr_beside_given(looking.beside) && Device.dwFrame-looking.frame<8))	return;
	xr_beside_end			(looking.beside);
	looking.begun			= false;
	patch*			W		= 0;
	for (u32 k=0; k<patches.size(); k++)	{
		if (patches[k]->L==looking.to.L)	{ W = patches[k]; break; }
		if (!W && Device.dwTimeGlobal-patches[k]->used>5000)	W = patches[k];		// of a lamp that is gone
	}
	if (!W)					{ W = xr_new<patch>(); patches.push_back(W); }
	W->L = looking.to.L;	W->P = looking.to.P;	W->D = looking.to.D;	W->range = looking.to.range;	W->cone = looking.to.cone;	W->used = Device.dwTimeGlobal;
	W->v.swap				(looking.to.v);
	W->faces.swap			(looking.to.faces);
	patch_searched++;		patch_found	+= W->faces.size();
}
void		CLightR_Manager::patch_ask	(light* L)
{
	patch&			W		= looking.to;
	W.L = L;	W.P = L->position;	W.D = L->direction;	W.D.normalize();	W.range = L->range;	W.cone = L->cone;
	looking.up.set			(0,1,0);	if (_abs(W.D.y)>.99f)	looking.up.set(0,0,1);
	Fvector			right;	right.crossproduct(looking.up,W.D);	right.normalize();	looking.up.crossproduct(W.D,right);	looking.up.normalize();
	looking.begun			= true;
	looking.frame			= Device.dwFrame;
	xr_beside_go			(looking.beside,search::work,&looking);
}
void		CLightR_Manager::level_begin	()
{
	patch_shader.create		("def_shaders\\def_vertex","temp\\temp_purewhite2");
	patch_geom.create		(xr_patch_decl,RCache.Vertex.Buffer(),NULL);
}
void		CLightR_Manager::level_end	()
{
	xr_beside_end			(looking.beside);
	looking.begun			= false;
	for (u32 k=0; k<patches.size(); k++)	xr_delete(patches[k]);
	patches.clear			();
	patch_shader.destroy	();
	patch_geom.destroy		();
}
void		CLightR_Manager::show	(float frames)
{
	xr_beside&		b		= looking.beside;
	Msg	("* [lamps] %.2f patches a frame, %.3f ms; %u searches, %.0f triangles and %.2f ms each, %u on another core, waited %.2f ms in all; %u beams in full for want of a list",
		patch_drawn/frames,float(double(patch_ticks)*1000./double(CPU::qpc_freq)/frames),patch_searched,patch_found/float(_max(patch_searched,1u)),b.us*.001f/_max(b.times,1u),b.helped,b.waited*.001f,patch_real);
	patch_searched = patch_found = patch_real = patch_drawn = 0;	patch_ticks = 0;
	b.times = b.helped = b.us = b.waited = 0;
}
bool		CLightR_Manager::render_patch	(patch* W, light* L, const Fmatrix& real, float scale)
{
	if (!patch_shader)		return false;
	ShaderElement*	E		= patch_shader->E[SE_R1_LSPOT]._get();
	if (!E || E->passes.empty())	return false;
	const u64		t0		= CPU::QPC();
	W->used					= Device.dwTimeGlobal;
	// The light is added as a share of what the picture has: what the lamp gives, over what the night gives
	CEnvDescriptor&	now		= g_pGamePersistent->Environment().CurrentEnv;
	const float		night	= (now.ambient.x+now.ambient.y+now.ambient.z)/3.f+(now.hemi_color.x+now.hemi_color.y+now.hemi_color.z)/6.f;
	RImplementation.r1_dlight_scale	= scale*float(xr_lamp_gain)*.003f/_max(night,.08f);

	const float		_43		= Device.mProject._43;
	Device.mProject._43		-= .002f;			// as shadows: before the level, whose own triangles may differ a little
	RCache.set_xform_world	(Fidentity);
	RCache.set_xform_project(Device.mProject);
	RCache.set_Constants	((R_constant_table*)0);
	RCache.set_Element		(E);
	RCache.set_Geometry		(patch_geom);
	HW.pDevice->SetRenderState	(D3DRS_SRCBLEND,D3DBLEND_DESTCOLOR);
	Fmatrix			M		= real;
	CFrustum		lit;	lit.CreateFromMatrix(M,FRUSTUM_P_ALL);
	const Fvector	cam = Device.vCameraPosition, lamp = L->position;
	const u32		most	= 256;
	u32				at = 0, offset = 0;
	patch_vertex*	to		= 0;
	for (u32 k=0; k<W->faces.size(); k++)	{
		const patch_face&	f	= W->faces[k];
		if (f.n.dotproduct(cam)<=f.d)	continue;
		const float			behind	= f.d-f.n.dotproduct(lamp);
		if (behind>0.f && behind*behind>.49f*_sqr(lamp.distance_to(f.c)+f.r))	continue;		// not 0: its smoothed normals may still face the lamp
		bool				out	= false;
		for (int i=0; i<lit.p_count && !out; i++)	out = lit.planes[i].classify(f.c)>f.r;
		if (out)			continue;
		const patch_vertex*	v	= &W->v[k*3];
		if (!to)			to = (patch_vertex*)RCache.Vertex.Lock(most*3,patch_geom->vb_stride,offset);
		CopyMemory			(to+at*3,v,3*sizeof(patch_vertex));
		if (++at==most)		{ RCache.Vertex.Unlock(at*3,patch_geom->vb_stride); RCache.Render(D3DPT_TRIANGLELIST,offset,at); at = 0; to = 0; }
	}
	if (to)					{ RCache.Vertex.Unlock(at*3,patch_geom->vb_stride); RCache.Render(D3DPT_TRIANGLELIST,offset,at); }
	HW.pDevice->SetRenderState	(D3DRS_SRCBLEND,D3DBLEND_ONE);
	Device.mProject._43		= _43;
	RCache.set_xform_project(Device.mProject);
	RCache.set_Constants	((R_constant_table*)0);
	patch_drawn++;			patch_ticks	+= CPU::QPC()-t0;
	return					true;
}
static void	xr_lamp_show	(const char* kind, light* L, bool seen, const Irect& R, u32 calls, u32 polys)
{
	if (xr_lamp_log<=0)	return;
	xr_lamp_log--;
	Msg	("[lamp] %u %s at %.1f %.1f %.1f, %.1f m away, range %.1f, cone %.0f: %s, %d x %d pixels, %u draws, %u triangles",Device.dwFrame,kind,VPUSH(L->position),
		Device.vCameraPosition.distance_to(L->position),L->range,rad2deg(L->cone),seen?"in the picture":"OUT",seen?R.x2-R.x1:0,seen?R.y2-R.y1:0,RCache.stat.calls-calls,RCache.stat.polys-polys);
}
#endif

void CLightR_Manager::render_point	()
{
#ifdef XR_PORT
	extern int	xr_light_test;
	if (xr_light_test&2)		return;
#endif
	// for each light
	Fvector		lc_COP		= Device.vCameraPosition	;
	float		lc_limit	= ps_r1_dlights_clip		;
	for (xr_vector<light*>::iterator it=selected_point.begin(); it!=selected_point.end(); it++)
	{
		light*	L					= *it;
		VERIFY						(L->spatial.sector && _valid(L->range));

		//		0. Dimm & Clip
		float	lc_dist				= lc_COP.distance_to	(L->spatial.sphere.P) - L->spatial.sphere.R;
		float	lc_scale			= 1 - lc_dist/lc_limit;
		if		(lc_scale<EPS)		continue;
		if		(L->range<0.01f)	continue;
#ifdef XR_PORT
		const float	left			= xr_lamp_left	(L,lc_COP);
		if		(left<=0.f)			continue;
		lc_scale					= _min(lc_scale,1.f)*left;
#endif

		//		1. Calculate light frustum
		Fvector						L_dir,L_up,L_right,L_pos;
		Fmatrix						L_view,L_project,L_combine;
		L_dir.set					(0,-1, 0);				
		L_up.set					(0,	0, 1);				
		L_right.crossproduct		(L_up,L_dir);			L_right.normalize	();
		L_up.crossproduct			(L_dir,L_right);		L_up.normalize		();
		float	_camrange			= 300.f;
		L_pos.set					(L->position);			L_pos.y	+=	_camrange;
		L_view.build_camera_dir		(L_pos,L_dir,L_up);
		L_project.build_projection	(deg2rad(2.f),1.f,_camrange-L->range,_camrange+L->range);
		L_combine.mul				(L_project,L_view);

#ifdef XR_PORT
		Fvector						corner[8];
		for (u32 k=0; k<8; k++)		corner[k].set	(L->position.x+(k&1?L->range:-L->range),L->position.y+(k&2?L->range:-L->range),L->position.z+(k&4?L->range:-L->range));
		Irect						part;
		const bool					seen	= xr_lamp_rect	(corner,part);
		const u32					calls	= RCache.stat.calls, polys = RCache.stat.polys;
#endif

		//		2. Calculate matrix for TC-gen
		float			fTexelOffs			= (.5f / SSM_tex_size);
		float			fRange				= 1.f  / L->range;
		float			fBias				= 0.f;
		Fmatrix			m_TexelAdjust		= 
		{
			0.5f,				0.0f,				0.0f,			0.0f,
			0.0f,				-0.5f,				0.0f,			0.0f,
			0.0f,				0.0f,				fRange,			0.0f,
			0.5f + fTexelOffs,	0.5f + fTexelOffs,	fBias,			1.0f
		};
		Fmatrix		L_texgen;		L_texgen.mul	(m_TexelAdjust,L_combine);

		//		2. Set global light-params to be used by shading
		RImplementation.r1_dlight_light		= L;
		RImplementation.r1_dlight_scale		= clampr(lc_scale,0.f,1.f);
		RImplementation.r1_dlight_tcgen		= L_texgen;

#ifdef XR_PORT
		// The shader's light ends at the sides of a box of the lamp's range (calc_point in common.h). Stalkers' lamps have 1.5 m beside their beam
		const float					half	= L->range*1.02f/(_camrange-L->range);
		if ((xr_lamp_cut&4) && half<tanf(deg2rad(1.f)))	{
			L_project.build_projection	(2.f*atanf(half),1.f,_camrange-L->range,_camrange+L->range);
			L_combine.mul			(L_project,L_view);		// only for what is drawn: the texture's matrix is made
		}
#endif
#ifdef XR_PORT
		const bool					box		= (xr_lamp_cut&8) && xr_lamp_meet(corner,L_combine);
		if (!seen && (xr_lamp_cut&1))	{
			CFrustum				V;					// the hands have a projection of their own
			V.CreateFromMatrix		(L_combine,FRUSTUM_P_ALL);
			if (!V.testSphere_dirty	(Device.vCameraPosition,2.f))	{ xr_lamp_show("omni",L,seen,part,calls,polys); continue; }
		}
#endif
		//		3. Calculate visibility for light + build soring tree
		VERIFY										(L->spatial.sector);
		RImplementation.r_pmask						(true,false);
#ifdef XR_PORT
		xr_lamp_box									= box ? &xr_lamp_lit : 0;
#endif
		RImplementation.r_dsgraph_render_subspace	(
			L->spatial.sector,
			L_combine,
			L_pos,
			TRUE
			);

#ifdef XR_PORT
		xr_lamp_box									= 0;
#endif
		//		4. Analyze if HUD intersects light volume
		BOOL				bHUD	= FALSE;
		CFrustum			F;
		F.CreateFromMatrix	(L_combine,FRUSTUM_P_ALL);
		bHUD				= F.testSphere_dirty	(Device.vCameraPosition,2.f);

		//		5. Dump sorting tree
		RCache.set_Constants((R_constant_table*)0);
		if (bHUD)			g_pGameLevel->pHUD->Render_Last		();	
#ifdef XR_PORT
		const bool			cut		= seen && (xr_lamp_cut&2);
		if (cut)			RCache.set_Scissor	(&part);
#endif
		RImplementation.r_dsgraph_render_graph					(0);
#ifdef XR_PORT
		if (cut)			RCache.set_Scissor	();
#endif
		if (bHUD)			RImplementation.r_dsgraph_render_hud();	
#ifdef XR_PORT
		xr_lamp_show		("omni",L,seen,part,calls,polys);
#endif
	}
	//		??? grass ???
}

void CLightR_Manager::render_spot	()
{
	// for each light
	//	Msg	("l=%d",selected_spot.size());
	Fvector		lc_COP		= Device.vCameraPosition	;
	float		lc_limit	= ps_r1_dlights_clip		;

#ifdef XR_PORT
	patch_take				();
	light*		ask			= 0;			// the lamp that has moved the most since its triangles were looked for
	float		ask_most	= 0.f;
#endif
	for (xr_vector<light*>::iterator it=selected_spot.begin(); it!=selected_spot.end(); it++)
	{
		light*	L					= *it;

		//		0. Dimm & Clip
		float	lc_dist				= lc_COP.distance_to	(L->spatial.sphere.P) - L->spatial.sphere.R;
		float	lc_scale			= 1 - lc_dist/lc_limit;
		if		(lc_scale<EPS)		continue;

		//		1. Calculate light frustum
		Fvector						L_dir,L_up,L_right,L_pos;
		Fmatrix						L_view,L_project,L_combine;
		L_dir.set					(L->direction);			L_dir.normalize		();
		L_up.set					(0,1,0);				if (_abs(L_up.dotproduct(L_dir))>.99f)	L_up.set(0,0,1);
		L_right.crossproduct		(L_up,L_dir);			L_right.normalize	();
		L_up.crossproduct			(L_dir,L_right);		L_up.normalize		();
		L_pos.set					(L->position);
		L_view.build_camera_dir		(L_pos,L_dir,L_up);
		L_project.build_projection	(L->cone,1.f,SSM_near_plane,L->range+EPS_S);
		L_combine.mul				(L_project,L_view);

#ifdef XR_PORT
		Fvector						corner[8];
		for (u32 k=0; k<8; k++)	{
			const float				d		= k&4 ? L->range+EPS_S : SSM_near_plane, r = d*tanf(L->cone*.5f);
			corner[k].mad			(L_pos,L_dir,d);
			corner[k].mad			(L_right,k&1?r:-r);
			corner[k].mad			(L_up,k&2?r:-r);
		}
		Irect						part;
		const bool					seen	= xr_lamp_rect	(corner,part);
		const u32					calls	= RCache.stat.calls, polys = RCache.stat.polys;
#endif

		//		2. Calculate matrix for TC-gen
		float			fTexelOffs			= (.5f / SSM_tex_size);
		float			fRange				= 1.f  / L->range;
		float			fBias				= 0.f;
		Fmatrix			m_TexelAdjust		= 
		{
			0.5f,				0.0f,				0.0f,			0.0f,
			0.0f,				-0.5f,				0.0f,			0.0f,
			0.0f,				0.0f,				fRange,			0.0f,
			0.5f + fTexelOffs,	0.5f + fTexelOffs,	fBias,			1.0f
		};
		Fmatrix		L_texgen;		L_texgen.mul	(m_TexelAdjust,L_combine);

		//		2. Set global light-params to be used by shading
		RImplementation.r1_dlight_light		= L;
		RImplementation.r1_dlight_scale		= clampr(lc_scale,0.f,1.f);
		RImplementation.r1_dlight_tcgen		= L_texgen;

#ifdef XR_PORT
		if (xr_lamps==1 && xr_lamp_far>0)	{
			const float				away	= (lc_COP.distance_to(L->position)/float(xr_lamp_far)-1.f)/.4f;		// 0 to 1: from the real light to the patch
			if (away>0.f && is_torch(L))	{
				patch*				W		= 0;
				for (u32 k=0; k<patches.size() && !W; k++)	if (patches[k]->L==L)	W = patches[k];
				const float			moved	= W ? W->moved(L) : 100.f;
				if (moved>.5f && moved>ask_most)	{ ask = L; ask_most = moved; }
				const float			whole	= RImplementation.r1_dlight_scale;
				bool				done	= !seen;
				if (seen && moved<=1.5f)	{
					RCache.set_Scissor	(&part);
					done			= render_patch	(W,L,L_combine,whole*_min(away,1.f));
					RCache.set_Scissor	();
				}
				if (!done)			{ patch_real++; RImplementation.r1_dlight_scale	= whole; }
				else if (away>=1.f)	{ xr_lamp_show("patch",L,seen,part,calls,polys); continue; }
				else				RImplementation.r1_dlight_scale	= whole*(1.f-away);
			}
		}
		const bool					box		= (xr_lamp_cut&8) && xr_lamp_meet(corner,L_combine);
		if (!seen && (xr_lamp_cut&1))	{
			CFrustum				V;					// the hands have a projection of their own
			V.CreateFromMatrix		(L_combine,FRUSTUM_P_ALL);
			if (!V.testSphere_dirty	(Device.vCameraPosition,2.f))	{ xr_lamp_show("spot",L,seen,part,calls,polys); continue; }
		}
#endif
		//		3. Calculate visibility for light + build soring tree
		VERIFY										(L->spatial.sector);
		// RImplementation.marker					++;
		RImplementation.r_pmask						(true,false);
#ifdef XR_PORT
		xr_lamp_box									= box ? &xr_lamp_lit : 0;
#endif
		RImplementation.r_dsgraph_render_subspace	(
			L->spatial.sector,
			L_combine,
			L_pos,
			TRUE,
			TRUE			// precise portals
			);

#ifdef XR_PORT
		xr_lamp_box									= 0;
#endif
		//		4. Analyze if HUD intersects light volume
		BOOL				bHUD	= FALSE;
		CFrustum			F;
		F.CreateFromMatrix	(L_combine,FRUSTUM_P_ALL);
		bHUD				= F.testSphere_dirty	(Device.vCameraPosition,2.f);
		// if (bHUD)		Msg	("HUD");

		//		4. Dump sorting tree
		//	RCache.set_ClipPlanes					(true,	&L_combine);
		RCache.set_Constants	((R_constant_table*)0);
		if (bHUD)	g_pGameLevel->pHUD->Render_Last		();	
#ifdef XR_PORT
		const bool			cut		= seen && (xr_lamp_cut&2);
		if (cut)			RCache.set_Scissor	(&part);
#endif
		RImplementation.r_dsgraph_render_graph			(0);
#ifdef XR_PORT
		if (cut)			RCache.set_Scissor	();
#endif
		if (bHUD)	RImplementation.r_dsgraph_render_hud();	
#ifdef XR_PORT
		xr_lamp_show		("spot",L,seen,part,calls,polys);
#endif
		//	RCache.set_ClipPlanes					(false,	&L_combine);
	}
#ifdef XR_PORT
	if (ask && !looking.begun)	patch_ask	(ask);
#endif
	//		??? grass ???
}

void CLightR_Manager::render		()
{
#ifdef XR_PORT
	xr_lamp_beams.clear	();
	for (u32 k=0; k<selected_spot.size(); k++)	xr_lamp_beams.push_back(selected_spot[k]->position);
#endif
	if (selected_spot.size())		{ 
		RImplementation.phase		= CRender::PHASE_SPOT;
		render_spot			();	
		selected_spot.clear	();	
	}
	if (selected_point.size())		{ 
		RImplementation.phase		= CRender::PHASE_POINT;
		render_point		();	
		selected_point.clear(); 
	}
}

void CLightR_Manager::add			(light* L)
{
	if (L->range<0.1f)				return;
	if (0==L->spatial.sector)		return;
	if (IRender_Light::POINT==L->flags.type)
	{
		// PPA
		selected_point.push_back	(L);
	} else {
		// spot/flash
		selected_spot.push_back		(L);
	}
	VERIFY							(L->spatial.sector);
}

CLightR_Manager::CLightR_Manager	()
{
}

CLightR_Manager::~CLightR_Manager	()
{
#ifdef XR_PORT
	level_end	();
#endif
}
