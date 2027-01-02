// CRender.cpp: implementation of the CRender class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "../IGame_Persistent.h"
#include "../Environment.h"
#include "../FBasicVisual.h"
#include "../CustomHUD.h"
#include "../xr_object.h"
#include "../Fmesh.h"
#include "../SkeletonCustom.h"
#include "../xrRender/LightTrack.h"
 
using	namespace		R_dsgraph;

CRender													RImplementation;

//////////////////////////////////////////////////////////////////////////
ShaderElement*			CRender::rimp_select_sh_dynamic	(IRender_Visual	*pVisual, float cdist_sq)
{
	switch (phase)		{
	case PHASE_NORMAL:	return (RImplementation.L_Projector->shadowing()?pVisual->shader->E[SE_R1_NORMAL_HQ]:pVisual->shader->E[SE_R1_NORMAL_LQ])._get();
	case PHASE_POINT:	return pVisual->shader->E[SE_R1_LPOINT]._get();
	case PHASE_SPOT:	return pVisual->shader->E[SE_R1_LSPOT]._get();
	default:			NODEFAULT;
	}
#ifdef DEBUG
	return	0;
#endif
}
//////////////////////////////////////////////////////////////////////////
ShaderElement*			CRender::rimp_select_sh_static	(IRender_Visual	*pVisual, float cdist_sq)
{
	switch (phase)		{
	case PHASE_NORMAL:	return (((_sqrt(cdist_sq) - pVisual->vis.sphere.R)<44)?pVisual->shader->E[SE_R1_NORMAL_HQ]:pVisual->shader->E[SE_R1_NORMAL_LQ])._get();
	case PHASE_POINT:	return pVisual->shader->E[SE_R1_LPOINT]._get();
	case PHASE_SPOT:	return pVisual->shader->E[SE_R1_LSPOT]._get();
	default:			NODEFAULT;
	}
#ifdef DEBUG
	return	0;
#endif
}

//////////////////////////////////////////////////////////////////////////
#ifdef XR_PORT
#include "xr_stream.h"
#endif
void					CRender::create					()
{
	L_DB				= 0;
	L_Shadows			= 0;
	L_Projector			= 0;

	Device.seqFrame.Add	(this,REG_PRIORITY_HIGH+0x12345678);
#ifdef XR_PORT
	{
		string_path			fn;
		FS.update_path		(fn,"$fs_root$","textures.bin");
		LPCSTR const		mb	= getenv("XR_STREAM_MB");
		xr_stream_open		(fn,mb?atoi(mb):16);
	}
#endif

	// c-setup
	::Device.Resources->RegisterConstantSetup("L_dynamic_pos",		&r1_dlight_binder_PR);
	::Device.Resources->RegisterConstantSetup("L_dynamic_color",	&r1_dlight_binder_color);
	::Device.Resources->RegisterConstantSetup("L_dynamic_xform",	&r1_dlight_binder_xform);

	// distortion
	u32		v_dev	= CAP_VERSION(HW.Caps.raster_major, HW.Caps.raster_minor);
	u32		v_need	= CAP_VERSION(1,4);
	if ( v_dev >= v_need )						o.distortion = TRUE;
	else										o.distortion = FALSE;
	if (strstr(Core.Params,"-nodistort"))		o.distortion = FALSE;
	Msg				("* distortion: %s, dev(%d),need(%d)",o.distortion?"used":"unavailable",v_dev,v_need);
	m_skinning					= -1;

	// disasm
	o.disasm					= (strstr(Core.Params,"-disasm"))?		TRUE	:FALSE	;
	o.forceskinw				= (strstr(Core.Params,"-skinw"))?		TRUE	:FALSE	;
	c_ldynamic_props			= "L_dynamic_props";

//---------
	Target						= xr_new<CRenderTarget>		();
//---------
	//
	Models						= xr_new<CModelPool>		();
	L_Dynamic					= xr_new<CLightR_Manager>	();
	PSLibrary.OnCreate			();
//.	HWOCC.occq_create			(occq_size);

	xrRender_apply_tf			();
	::PortalTraverser.initialize();
}

void					CRender::destroy				()
{
#ifdef XR_PORT
	xr_stream_close				();
#endif
	::PortalTraverser.destroy	();
//.	HWOCC.occq_destroy			();
	PSLibrary.OnDestroy			();
	
	xr_delete					(L_Dynamic);
	xr_delete					(Models);
	
	//*** Components
	xr_delete					(Target);
	Device.seqFrame.Remove		(this);

	r_dsgraph_destroy			();
}

void					CRender::reset_begin			()
{
#ifdef XR_PORT
	extern void xr_level_forget	();
	xr_level_forget				();
#endif
	xr_delete					(Target);
//.	HWOCC.occq_destroy			();
}

void					CRender::reset_end				()
{
	xrRender_apply_tf			();
//.	HWOCC.occq_create			(occq_size);
	Target						=	xr_new<CRenderTarget>	();
	if (L_Projector)			L_Projector->invalidate		();
}

void					CRender::OnFrame				()
{
#ifdef XR_PORT
	xr_particles_guard	guard;
#endif
	Models->DeleteQueue	();
#ifdef XR_PORT
	extern void			xr_models_make_room	();	// ModelPool.cpp
	xr_models_make_room	();
#endif
}

// Implementation
IRender_ObjectSpecific*	CRender::ros_create				(IRenderable* parent)					{ return xr_new<CROS_impl>();			}
void					CRender::ros_destroy			(IRender_ObjectSpecific* &p)			{ xr_delete(p);							}
IRender_Visual*			CRender::model_Create			(LPCSTR name, IReader* data)			{ return Models->Create(name,data);		}
IRender_Visual*			CRender::model_CreateChild		(LPCSTR name, IReader* data)			{ return Models->CreateChild(name,data);}
IRender_Visual*			CRender::model_Duplicate		(IRender_Visual* V)						{ return Models->Instance_Duplicate(V);	}
#ifdef XR_PORT
void					CRender::model_Delete			(IRender_Visual* &V, BOOL bDiscard)		{ xr_particles_guard g; Models->Delete(V,bDiscard);	}
#else
void					CRender::model_Delete			(IRender_Visual* &V, BOOL bDiscard)		{ Models->Delete(V,bDiscard);			}
#endif
IRender_DetailModel*	CRender::model_CreateDM			(IReader*F)
{
	CDetail*	D		= xr_new<CDetail> ();
	D->Load				(F);
	return D;
}
void					CRender::model_Delete			(IRender_DetailModel* & F)
{
	if (F)
	{
		CDetail*	D	= (CDetail*)F;
		D->Unload		();
		xr_delete		(D);
		F				= NULL;
	}
}
IRender_Visual*			CRender::model_CreatePE			(LPCSTR name)	
{ 
#ifdef XR_PORT
	xr_particles_guard	g;
#endif
	PS::CPEDef*	SE		= PSLibrary.FindPED	(name);		R_ASSERT3(SE,"Particle effect doesn't exist",name);
	return				Models->CreatePE	(SE);
}

IRender_Visual*			CRender::model_CreateParticles	(LPCSTR name)	
{ 
#ifdef XR_PORT
	xr_particles_guard	g;
#endif
	PS::CPEDef*	SE		= PSLibrary.FindPED	(name);
	if (SE) return		Models->CreatePE	(SE);
	else{
		PS::CPGDef*	SG	= PSLibrary.FindPGD	(name);		R_ASSERT3(SG,"Particle effect or group doesn't exist",name);
		return			Models->CreatePG	(SG);
	}
}
void					CRender::models_Prefetch		()					{ Models->Prefetch	();}
void					CRender::models_Clear			(BOOL b_complete)	{ Models->ClearPool	(b_complete);}

ref_shader				CRender::getShader				(int id)			{ VERIFY(id<int(Shaders.size()));	return Shaders[id];	}
IRender_Portal*			CRender::getPortal				(int id)			{ VERIFY(id<int(Portals.size()));	return Portals[id];	}
IRender_Sector*			CRender::getSector				(int id)			{ VERIFY(id<int(Sectors.size()));	return Sectors[id];	}
IRender_Sector*			CRender::getSectorActive		()					{ return pLastSector;									}
IRender_Visual*			CRender::getVisual				(int id)			{ VERIFY(id<int(Visuals.size()));	return Visuals[id];	}
D3DVERTEXELEMENT9*		CRender::getVB_Format			(int id)			{ VERIFY(id<int(DCL.size()));		return DCL[id].begin();	}
IDirect3DVertexBuffer9*	CRender::getVB					(int id)			{ VERIFY(id<int(VB.size()));		return VB[id];		}
IDirect3DIndexBuffer9*	CRender::getIB					(int id)			{ VERIFY(id<int(IB.size()));		return IB[id];		}
IRender_Target*			CRender::getTarget				()					{ return Target;										}
FSlideWindowItem*		CRender::getSWI					(int id)			{ VERIFY(id<int(SWIs.size()));		return &SWIs[id];	}

IRender_Light*			CRender::light_create			()					{ return L_DB->Create();								}

IRender_Glow*			CRender::glow_create			()					{ return xr_new<CGlow>();								}

void					CRender::flush					()					{ r_dsgraph_render_graph	(0);						}

BOOL					CRender::occ_visible			(vis_data& P)		{ return HOM.visible(P);								}
BOOL					CRender::occ_visible			(sPoly& P)			{ return HOM.visible(P);								}
BOOL					CRender::occ_visible			(Fbox& P)			{ return HOM.visible(P);								}
ENGINE_API	extern BOOL g_bRendering;
void					CRender::add_Visual				(IRender_Visual* V )
{
	VERIFY				(g_bRendering);
	add_leafs_Dynamic	(V);									
}
void					CRender::add_Geometry			(IRender_Visual* V ){ add_Static(V,View->getMask());						}
void					CRender::add_StaticWallmark		(ref_shader& S, const Fvector& P, float s, CDB::TRI* T, Fvector* verts)
{
	if (T->suppress_wm)	return;
	VERIFY2							(_valid(P) && _valid(s) && T && verts && (s>EPS_L), "Invalid static wallmark params");
	Wallmarks->AddStaticWallmark	(T,verts,P,&*S,s);
}

void					CRender::clear_static_wallmarks	()
{
	Wallmarks->clear				();
}

void					CRender::add_SkeletonWallmark	(intrusive_ptr<CSkeletonWallmark> wm)
{
	Wallmarks->AddSkeletonWallmark				(wm);
}
void					CRender::add_SkeletonWallmark	(const Fmatrix* xf, CKinematics* obj, ref_shader& sh, const Fvector& start, const Fvector& dir, float size)
{
	Wallmarks->AddSkeletonWallmark				(xf, obj, sh, start, dir, size);
}
void					CRender::add_Occluder			(Fbox2&	bb_screenspace	)
{
	VERIFY					(_valid(bb_screenspace));
	HOM.occlude				(bb_screenspace);
}

#include "../PS_instance.h"
void					CRender::set_Object				(IRenderable*		O )	
{
	VERIFY					(g_bRendering);
	val_pObject				= O;		// NULL is OK, trust me :)
	if (val_pObject)		{
		VERIFY(dynamic_cast<CObject*>(O)||dynamic_cast<CPS_Instance*>(O));
		if (O->renderable.pROS) { VERIFY(dynamic_cast<CROS_impl*>(O->renderable.pROS)); }
	}
	if (PHASE_NORMAL==phase)	{
		if (L_Shadows)
			L_Shadows->set_object	(O);
		
		if (L_Projector)
			L_Projector->set_object	(O);
	} else {
		if (L_Shadows)
			L_Shadows->set_object(0);

		if (L_Projector)
			L_Projector->set_object	(0);
	}
}
#ifdef XR_PORT
// r1_light_log N: the light values of the next N objects drawn go to the log.
// r1_light_test: 1 leaves the sky, sun and ambient light of movable objects out, 2 leaves the lamps out,
// 4 renews the light projector's picture of the floor below them each frame.
int						xr_light_log	= 0;
int						xr_light_test	= 0;
int						xr_light_first	= 1;
#endif
void					CRender::apply_object			(IRenderable*		O )
{
	if (0==O)			return	;
	if (PHASE_NORMAL==phase	&& O->renderable_ROS())		{
		CROS_impl& LT		= *((CROS_impl*)O->renderable.pROS);
		VERIFY(dynamic_cast<CObject*>(O)||dynamic_cast<CPS_Instance*>(O));
		VERIFY(dynamic_cast<CROS_impl*>(O->renderable.pROS));
		float o_hemi		= 0.5f*LT.get_hemi						();
		float o_sun			= 0.5f*LT.get_sun						();
		RCache.set_c		(c_ldynamic_props,o_sun,o_sun,o_sun,o_hemi);
#ifdef XR_PORT
		if (xr_light_test&1)	RCache.set_c	(c_ldynamic_props,0.f,0.f,0.f,0.f);
		if (xr_light_test&8)	RCache.set_c	(c_ldynamic_props,.5f,.5f,.5f,o_hemi);	// as if the sun shone on it
		if (xr_light_log>0)		{
			--xr_light_log;
			CObject*	C		= dynamic_cast<CObject*>(O);
			const CEnvDescriptor& E	= g_pGamePersistent->Environment().CurrentEnv;
			int			open	= 0;
			for (int i=0; i<LT.result_count; i++)	open += LT.result[i]?1:0;
			Msg			("[light] %s: sun %.3f, sky %.3f (%d of %d rays free), lamps %d, %s",C?C->cName().c_str():"?",o_sun,o_hemi,open,LT.result_count,
						(int)LT.lights.size(),LT.lights.empty()?"":"brightest:");
			for (u32 i=0; i<LT.lights.size() && i<3; i++)
				Msg		("[light]   %.3f %.3f %.3f, energy %.3f, range %.2f, away %.2f",LT.lights[i].color.r,LT.lights[i].color.g,LT.lights[i].color.b,
						LT.lights[i].energy,LT.lights[i].source->range,LT.lights[i].source->position.distance_to(O->renderable.xform.c));
			if (0==xr_light_log)	Msg("[light] ambient %.3f %.3f %.3f, sky %.3f %.3f %.3f, sun %.3f %.3f %.3f",E.ambient.x,E.ambient.y,E.ambient.z,
						E.hemi_color.x,E.hemi_color.y,E.hemi_color.z,E.sun_color.x,E.sun_color.y,E.sun_color.z);
		}
#endif
		// shadowing
		if ((LT.shadow_recv_frame==Device.dwFrame) && O->renderable_ShadowReceive())	
			RImplementation.L_Projector->setup	(LT.shadow_recv_slot);
	}
}

// Misc
float					g_fSCREEN;
static	BOOL			gm_Nearer	= 0;

IC		void			gm_SetNearer		(BOOL bNearer)
{
	if (bNearer	!= gm_Nearer)
	{
		gm_Nearer	= bNearer;
		if (gm_Nearer)	RImplementation.rmNear	();
		else			RImplementation.rmNormal();
	}
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////
CRender::CRender	()
{
}

CRender::~CRender	()
{
}

extern float		r_ssaDISCARD;
extern float		r_ssaDONTSORT;
extern float		r_ssaLOD_A,			r_ssaLOD_B;
extern float		r_ssaGLOD_start,	r_ssaGLOD_end;
extern float		r_ssaHZBvsTEX;

ICF bool			pred_sp_sort		(ISpatial* _1, ISpatial* _2)
{
	float	d1		= _1->spatial.sphere.P.distance_to_sqr(Device.vCameraPosition);
	float	d2		= _2->spatial.sphere.P.distance_to_sqr(Device.vCameraPosition);
	return	d1<d2;
}

#ifdef XR_PORT
extern float		xr_small_pixels		();
extern void			xr_small_begin		();		// r__dsgraph_build.cpp
extern BOOL			xr_small_object		(IRender_Visual* V, const Fvector& P, float R);
extern u64			xr_ticks_static, xr_ticks_objects;
#endif
#ifdef XR_PORT
extern ENGINE_API void	xr_lap	(const char* name);
#define LAP(s)	xr_lap(s)
#else
#define LAP(s)
#endif
#ifdef XR_PORT
#include "../xrRender/r__see.h"
static bool	xr_see_now;			// this picture was collected with it
#endif
#ifdef XR_PORT
void	xr_camera_stands	()	{ RImplementation.HOM.Ahead(); }	// ActorCameras.cpp
#endif
#ifdef XR_PORT
extern void	xr_bones_begin	();		// SkeletonRigid.cpp
extern void	xr_bones_end	();
#endif
#ifdef XR_PORT
// Which of the objects near the view are in it and not hidden: each on its own, so this thread and the helpers share them ("r__find_share").
// What follows for those that are seen stays here, in the same order.
#include "../../../platform/include/xr_pool.h"
#include "../SkeletonCustom.h"
int			xr_find_share	= 0;		// 1 gained nothing on the console: -0.2 +- 0.7 ms a frame (2026-12-23)
extern bool	xr_small_seen		(IRender_Visual* V, const Fvector& P, float R);
extern bool	xr_bones_each_frame	(CKinematics* K, const Fmatrix& xform);
extern void	ENGINE_API	xr_bones_now	(xr_vector<CKinematics*>& all);
struct xr_look_at	{ int frustum; bool hidden; IRenderable* O; };	// frustum -1: not in view
static xr_vector<xr_look_at>	look_list;
static const int	LOOK_PART	= 12;
static CRandom		look_random	[256];		// for when to look again: each part its own
static void			look_part	(void* p, int part)
{
	CRender&		R			= *(CRender*)p;
	for (u32 k=u32(part*LOOK_PART), end=_min(k+LOOK_PART,u32(R.lstRenderables.size())); k<end; k++)	{
		ISpatial*	S			= R.lstRenderables[k];
		xr_look_at&	L			= look_list[k];
		L.frustum = -1; L.hidden = false; L.O = 0;
		CSector*	sector		= (CSector*)S->spatial.sector;
		if (0==sector || PortalTraverser.i_marker!=sector->r_marker)	continue;
		for (u32 v=0; v<sector->r_frustums.size(); v++)
			if (sector->r_frustums[v].testSphere_dirty(S->spatial.sphere.P,S->spatial.sphere.R))	{ L.frustum = int(v); break; }
		if (L.frustum<0 || !(S->spatial.type&STYPE_RENDERABLE))			continue;
		IRenderable* O			= S->dcast_Renderable();
		if (0==O)		continue;				// a glow
		L.O						= O;
		if (xr_small_seen(O->renderable.visual,S->spatial.sphere.P,S->spatial.sphere.R))	{ L.hidden = true; continue; }
		vis_data&	v_orig		= O->renderable.visual->vis;
		vis_data	v_copy		= v_orig;
		v_copy.box.xform		(O->renderable.xform);
		L.hidden				= !R.HOM.visible(v_copy,look_random[part&255]);
		v_orig.accept_frame		= v_copy.accept_frame;
		v_orig.marker			= v_copy.marker;
		v_orig.hom_frame		= v_copy.hom_frame;
		v_orig.hom_tested		= v_copy.hom_tested;
	}
}
// "r__find_quick": some 300 things are near the view, some 20 of them are seen. The old way sorted all of them by distance, each comparison reading two of
// them from memory, and then asked one after the other. Here they are asked first, and only what is seen is sorted, by distances worked out once.
// What is drawn, and in which order, stays the same; "2" checks that with the old way
// 0 until the console has shown that it gains something: on the PC it does not
int			xr_find_quick	= 0;
u64			xr_find_ticks	[2][3];		// "profile", old and new way: asking the tree, sorting and asking all, the rest without the drawing
u32			xr_find_frames	[2];		// "3": the two in turn, to compare the times
u32			xr_find_checks	[2];		// compared, different
extern ENGINE_API bool	xr_profile;
u64			xr_find_part	[5];		// "profile", new way: ticks for sector, view, size, hidden or not; then how many got there
u32			xr_find_got		[5];
u32			xr_find_spared	[2];		// sectors not looked for: too small, out of view
#define XR_PART(k)	if (xr_profile)	{ const u64 t_ = CPU::QPC(); xr_find_part[k] += t_-t0; xr_find_got[k]++; t0 = t_; }
static xr_vector<ISpatial*>	xr_find_hidden;	// "2"
static bool			xr_find_check;			// of this frame, whatever the console does meanwhile
struct xr_near	{ float far_; ISpatial* S; xr_look_at look; };
static bool			near_first	(const xr_near& a, const xr_near& b)	{ return a.far_<b.far_; }
static bool			look_needed	(ISpatial* S)	// does it depend on the sector whether this one is drawn?
{
	// No sector at all: once, in the very first frame, a sector takes itself for seen already and is not in the list. Then all are asked
	if ((S->spatial.type&STYPEFLAG_INVALIDSECTOR) && !PortalTraverser.r_sectors.empty())	{
		// To look for the sector is what costs here. It is not needed if the answer is no in any sector: too small, or outside of every opening
		// through which something is seen. Then it stays unknown, until somebody asks
		if (S->spatial.type&STYPE_RENDERABLE)	{
			IRenderable*	small	= S->dcast_Renderable();
			if (small && xr_small_seen(small->renderable.visual,S->spatial.sphere.P,S->spatial.sphere.R))	{ xr_find_spared[0]++; return false; }
		}
		bool		some		= false;
		for (u32 s=0; s<PortalTraverser.r_sectors.size() && !some; s++)	{
			CSector*	other	= (CSector*)PortalTraverser.r_sectors[s];
			for (u32 v=0; v<other->r_frustums.size() && !some; v++)	some = !!other->r_frustums[v].testSphere_dirty(S->spatial.sphere.P,S->spatial.sphere.R);
		}
		if (!some)			{ xr_find_spared[1]++; return false; }
	}
	return					true;
}
// The sectors of those that moved, shared out: each needs two rays through the level, and that is most of what finding the things costs
struct xr_ask		{ ISpatial* S; Fvector at; IRender_Sector* found; };
static xr_vector<xr_ask>	asks;
int					xr_sector_share	= 1;		// "r__sector_share"
static const int	ASK_PARTS	= 8;
static xrXRC		ask_with	[ASK_PARTS];	// each part keeps its own
static void			ask_part	(void* p, int part)
{
	for (u32 k=u32(part); k<asks.size(); k+=ASK_PARTS)	asks[k].found = ((CRender*)p)->xr_detect_sector(asks[k].at,ask_with[part]);
}
static bool			look_quick	(CRender& R, xr_near& N)	// is it seen? the same questions in the same order as in CRender::Calculate
{
	ISpatial*	S			= N.S;
	xr_look_at&	L			= N.look;
	u64			t0			= xr_profile?CPU::QPC():0;
	if (S->spatial.type&STYPEFLAG_INVALIDSECTOR)	xr_find_got[4]++;
	S->spatial_updatesector	();
	XR_PART		(0);
	CSector*	sector		= (CSector*)S->spatial.sector;
	if (0==sector || PortalTraverser.i_marker!=sector->r_marker)	return false;
	L.frustum = -1; L.hidden = false; L.O = 0;
	for (u32 v=0; v<sector->r_frustums.size(); v++)
		if (sector->r_frustums[v].testSphere_dirty(S->spatial.sphere.P,S->spatial.sphere.R))	{ L.frustum = int(v); break; }
	XR_PART		(1);
	if (L.frustum<0)		return false;
	if (!(S->spatial.type&STYPE_RENDERABLE))	return true;	// a light
	IRenderable* O			= S->dcast_Renderable();
	if (0==O)				return true;		// a glow
	L.O						= O;
	if (xr_small_seen(O->renderable.visual,S->spatial.sphere.P,S->spatial.sphere.R))	{ extern u32 xr_small_count; xr_small_count++; XR_PART(2); return false; }
	XR_PART		(2);
	vis_data&	v_orig		= O->renderable.visual->vis;
	vis_data	v_copy		= v_orig;
	v_copy.box.xform		(O->renderable.xform);
	if (v_copy.hom_frame<=Device.dwFrame)	xr_find_part[4]++;
	const BOOL	seen		= R.HOM.visible(v_copy);
	v_orig.accept_frame		= v_copy.accept_frame;
	v_orig.marker			= v_copy.marker;
	v_orig.hom_frame		= v_copy.hom_frame;
	v_orig.hom_tested		= v_copy.hom_tested;
	XR_PART		(3);
	if (!seen && xr_find_check)	xr_find_hidden.push_back(S);
	return					!!seen;
}
// track: the how manieth nearest of all is asked for its light this time; back comes its place among those that are seen, or none
static u32			look_quick_all	(CRender& R, u32 track)
{
	static xr_vector<xr_near>	seen, near_;
	near_.clear_not_free		();
	asks.clear_not_free			();
	static xr_vector<float>		all;
	const u32		n			= R.lstRenderables.size();
	xr_vector<ISpatial*>	before;
	xr_find_check				= xr_find_quick==2;
	if (xr_find_check)	{ before = R.lstRenderables; std::sort(before.begin(),before.end(),pred_sp_sort); }
	seen.clear_not_free			();
	xr_find_hidden.clear_not_free();
	all.resize					(n);
	for (u32 k=0; k<n; k++)		{
		if (k+3<n)				xr_prefetch(&R.lstRenderables[k+3]->spatial);
		xr_near		N;
		N.S						= R.lstRenderables[k];
		N.far_ = all[k]			= N.S->spatial.sphere.P.distance_to_sqr(Device.vCameraPosition);
		if (!look_needed(N.S))	continue;
		near_.push_back			(N);
		if (N.S->spatial.type&STYPEFLAG_INVALIDSECTOR)	{
			xr_ask	A = {N.S,N.S->spatial_sector_point(),0};
			if (!N.S->spatial_sector_known(A.at))	asks.push_back(A);
		}
	}
	const u64		asking		= CPU::QPC();
	if (xr_sector_share && asks.size()>1)	{
		xr_pool_run				(ask_part,&R,_min(ASK_PARTS,int(asks.size())));
		for (u32 k=0; k<asks.size(); k++)	asks[k].S->spatial_sector_found(asks[k].at,asks[k].found);
	}
	if (xr_profile)	xr_find_part[0] += CPU::QPC()-asking;
	for (u32 k=0; k<near_.size(); k++)	if (look_quick(R,near_[k]))	seen.push_back(near_[k]);
	std::sort					(seen.begin(),seen.end(),near_first);
	float			far_		= -1.f;
	if (track<n)	{ std::nth_element(all.begin(),all.begin()+track,all.end()); far_ = all[track]; }
	u32				place		= 0xffffffff;
	R.lstRenderables.clear_not_free();
	look_list.resize			(seen.size());
	for (u32 k=0; k<seen.size(); k++)	{
		R.lstRenderables.push_back	(seen[k].S);
		look_list[k]			= seen[k].look;
		if (track<n && seen[k].far_==far_ && place==0xffffffff)	place = k;
	}
	if (xr_find_check)	{
		// Each one that was turned down is asked again in the old way, with its sector looked for; and those seen must be in the order of the old list, where
		// only things at the very same distance may change places. (Hidden behind something is not asked again: it is the same call, and it leaves a trace)
		u32			wrong = 0, last = 0;
		for (u32 k=0; k<n; k++)	{
			ISpatial*	S		= before[k];
			bool		found	= false;
			for (u32 i=0; i<seen.size() && !found; i++)	found = seen[i].S==S;
			if (found || std::find(xr_find_hidden.begin(),xr_find_hidden.end(),S)!=xr_find_hidden.end())	continue;
			CSector*	sector	= (S->spatial.type&STYPEFLAG_INVALIDSECTOR)?(CSector*)R.detectSector(S->spatial_sector_point()):0;
			if (0==sector)	sector = (CSector*)S->spatial.sector;
			if (0==sector || PortalTraverser.i_marker!=sector->r_marker)	continue;
			bool		in_view	= false;
			for (u32 v=0; v<sector->r_frustums.size(); v++)	in_view = in_view || sector->r_frustums[v].testSphere_dirty(S->spatial.sphere.P,S->spatial.sphere.R);
			IRenderable*	O	= (S->spatial.type&STYPE_RENDERABLE)?S->dcast_Renderable():0;
			if (in_view && !(O && xr_small_seen(O->renderable.visual,S->spatial.sphere.P,S->spatial.sphere.R)))	{
				wrong++;
			}
		}
		for (u32 i=0; i<seen.size(); i++)	{
			while (last<n && before[last]->spatial.sphere.P.distance_to_sqr(Device.vCameraPosition)<seen[i].far_)	last++;
			if (last==n || before[last]->spatial.sphere.P.distance_to_sqr(Device.vCameraPosition)!=seen[i].far_)	wrong++;
		}
		if (track<n && place!=0xffffffff && seen[place].far_!=before[track]->spatial.sphere.P.distance_to_sqr(Device.vCameraPosition))	wrong++;
		xr_find_checks[0]++;	if (wrong)	{ xr_find_checks[1]++; static int told; if (told++<9) Msg("! find objects: %u near, %u seen, %u wrong",n,u32(seen.size()),wrong); }
	}
	return						place;
}
static void			look_all	(CRender& R)
{
	const u32		n			= R.lstRenderables.size();
	for (u32 k=0; k<n; k++)		R.lstRenderables[k]->spatial_updatesector();		// asks for the sector with a collider all share
	look_list.resize			(n);
	xr_pool_run					(look_part,&R,int((n+LOOK_PART-1)/LOOK_PART));
	static xr_vector<CKinematics*>	bones;
	bones.clear_not_free		();
	for (u32 k=0; k<n; k++)		{
		IRenderable* O			= look_list[k].O;
		if (0==O || look_list[k].hidden || O->renderable.visual->Type!=MT_SKELETON_ANIM)	continue;
		CKinematics* K			= PKinematics(O->renderable.visual);
		if (K && xr_bones_each_frame(K,O->renderable.xform))	bones.push_back(K);
	}
	xr_bones_now				(bones);
}
#endif
void CRender::Calculate				()
{
#ifdef XR_PORT
	if (L_Shadows)	L_Shadows->settle();	// of the last picture: lights change from here on
	xr_bones_begin					();
#endif
	Device.Statistic->RenderCALC.Begin();
	LAP("find: what hides");

	// Transfer to global space to avoid deep pointer access
	IRender_Target* T				=	getTarget	();
	float	fov_factor				=	_sqr		(90.f / Device.fFOV);
	g_fSCREEN						=	float(T->get_width()*T->get_height())*fov_factor*(EPS_S+ps_r__LOD);
	r_ssaDISCARD					=	_sqr(ps_r__ssaDISCARD)		/g_fSCREEN;
	r_ssaDONTSORT					=	_sqr(ps_r__ssaDONTSORT/3)	/g_fSCREEN;
	r_ssaLOD_A						=	_sqr(ps_r1_ssaLOD_A/3)		/g_fSCREEN;
	r_ssaLOD_B						=	_sqr(ps_r1_ssaLOD_B/3)		/g_fSCREEN;
	r_ssaGLOD_start					=	_sqr(ps_r__GLOD_ssa_start/3)/g_fSCREEN;
	r_ssaGLOD_end					=	_sqr(ps_r__GLOD_ssa_end/3)	/g_fSCREEN;
	r_ssaHZBvsTEX					=	_sqr(ps_r__ssaHZBvsTEX/3)	/g_fSCREEN;

#ifdef XR_PORT
	xr_small_begin					();
#endif
	// Frustum & HOM rendering
	ViewBase.CreateFromMatrix		(Device.mFullTransform,FRUSTUM_P_LRTB|FRUSTUM_P_FAR);
	View							= 0;
	HOM.Enable						();
	HOM.Render						(ViewBase);
#ifdef XR_PORT
	if (Wallmarks)	Wallmarks->ahead	();		// bullet marks: beside this thread, until they are drawn
	if (Details)	Details->MT_START	();		// which grass: beside this thread, until it is drawn
#endif
	gm_SetNearer					(FALSE);
	phase							= PHASE_NORMAL;

	LAP("find: sectors, lights");
	// Detect camera-sector
	if (!vLastCameraPos.similar(Device.vCameraPosition,EPS_S)) 
	{
		CSector* pSector		= (CSector*)detectSector(Device.vCameraPosition);
		if (0==pSector) pSector = pLastSector;
		pLastSector				= pSector;
		vLastCameraPos.set		(Device.vCameraPosition);
	}

	// Check if camera is too near to some portal - if so force DualRender
	if (rmPortals) 
	{
		Fvector box_radius;		box_radius.set(EPS_L*2,EPS_L*2,EPS_L*2);
		Sectors_xrc.box_options	(CDB::OPT_FULL_TEST);
		Sectors_xrc.box_query	(rmPortals,Device.vCameraPosition,box_radius);
		for (int K=0; K<Sectors_xrc.r_count(); K++)
		{
			CPortal*	pPortal		= (CPortal*) Portals[rmPortals->get_tris()[Sectors_xrc.r_begin()[K].id].dummy];
			pPortal->bDualRender	= TRUE;
		}
	}
	//
	if (L_DB)
		L_DB->Update();

	// Main process
	marker	++;
	if (pLastSector)
	{
		// Traverse sector/portal structure
		PortalTraverser.traverse	
			(
			pLastSector,
			ViewBase,
			Device.vCameraPosition,
			Device.mFullTransform,
			CPortalTraverser::VQ_HOM + CPortalTraverser::VQ_SSA + CPortalTraverser::VQ_FADE
			);

		// Determine visibility for static geometry hierrarhy
#ifdef XR_PORT
		const u64	static_began	= CPU::QPC();
		LAP("find: level");
		xr_see_collect				();
		const bool	see				= xr_see_on;
#endif
		if  (psDeviceFlags.test(rsDrawStatic))	{
			for (u32 s_it=0; s_it<PortalTraverser.r_sectors.size(); s_it++)
			{
				CSector*	sector		= (CSector*)PortalTraverser.r_sectors[s_it];
				IRender_Visual*	root	= sector->root();
				for (u32 v_it=0; v_it<sector->r_frustums.size(); v_it++)
				{
					set_Frustum			(&(sector->r_frustums[v_it]));
					add_Geometry		(root);
				}
			}
		}

#ifdef XR_PORT
		const u64	objects_began	= CPU::QPC();
		xr_see_on					= false;		// other things use the lists too
		xr_see_now					= see;
		xr_ticks_static				+= objects_began-static_began;
		LAP("find: which objects");
		extern void	xr_particles_settle();	// ParticlesObject.cpp: they were updated beside this thread since the end of CLevel::OnFrame
		xr_particles_settle			();
#endif
		// Traverse object database
		if  (psDeviceFlags.test(rsDrawDynamic))	{
#ifdef XR_PORT
			const u64	query_began				= CPU::QPC();
#endif
			g_SpatialSpace->q_frustum
				(
				lstRenderables,
				ISpatial_DB::O_ORDERED,
				STYPE_RENDERABLE + STYPE_LIGHTSOURCE,
				ViewBase
				);

			// Exact sorting order (front-to-back)
#ifdef XR_PORT
			const bool	quick					= xr_find_quick && (xr_find_quick!=3 || (Device.dwFrame&1)) && !xr_find_share && phase==PHASE_NORMAL;
			extern ENGINE_API int	xr_sector_keep;
			if (xr_find_quick==3)	xr_sector_keep = quick;
			extern int				xr_sector_share;
			const u32	all_near				= lstRenderables.size();
			const u64	sort_began				= CPU::QPC();
			xr_find_frames[quick]++;
			xr_find_ticks[quick][0]				+= sort_began-query_began;
			if (!quick)
#endif
			std::sort							(lstRenderables.begin(),lstRenderables.end(),pred_sp_sort);
#ifdef XR_PORT
			u32			quick_track				= 0xffffffff;
			if (quick)	quick_track				= look_quick_all(*this,all_near?(uLastLTRACK+1)%all_near:0xffffffff);
			xr_find_ticks[quick][1]				+= CPU::QPC()-sort_began;
#endif

			// Determine visibility for dynamic part of scene
			set_Object							(0);
			LAP("find: hands");
			g_pGameLevel->pHUD->Render_First	( );	// R1 shadows
			g_pGameLevel->pHUD->Render_Last		( );	
			u32 uID_LTRACK						= 0xffffffff;
			if (phase==PHASE_NORMAL)			{
				uLastLTRACK	++;
				if (lstRenderables.size())		uID_LTRACK	= uLastLTRACK%lstRenderables.size();
#ifdef XR_PORT
				if (quick)						uID_LTRACK	= quick_track;
#endif

				// update light-vis for current entity / actor
				CObject*	O					= g_pGameLevel->CurrentViewEntity();
				if (O)		{
					CROS_impl*	R					= (CROS_impl*) O->ROS();
					if (R)		R->update			(O);
				}
			}
			LAP("find: objects");
#ifdef XR_PORT
			extern bool	xr_profile;
			extern void	xr_found_object(const char* kind, u64 ticks);	// Stats.cpp
			extern u32	xr_found_count[3];
			if (xr_profile)	xr_found_count[0] += all_near;
			const u64	loop_began		= CPU::QPC();
			u64			in_drawing		= 0;
#endif
#ifdef XR_PORT
			xr_see_things					= xr_see_now && phase==PHASE_NORMAL;
#endif
#ifdef XR_PORT
			const bool	shared				= quick || (xr_find_share && phase==PHASE_NORMAL);
			if (shared && !quick)			look_all	(*this);
#endif
			for (u32 o_it=0; o_it<lstRenderables.size(); o_it++)
			{
#ifdef XR_PORT
				if (shared && (look_list[o_it].frustum<0 || look_list[o_it].hidden))	continue;
#endif
				ISpatial*	spatial		= lstRenderables[o_it];		spatial->spatial_updatesector	();
				CSector*	sector		= (CSector*)spatial->spatial.sector	;
				if	(0==sector)										continue;	// disassociated from S/P structure
				if	(PortalTraverser.i_marker != sector->r_marker)	continue;	// inactive (untouched) sector
#ifdef XR_PORT
				for (u32 v_it=shared?u32(look_list[o_it].frustum):0; v_it<sector->r_frustums.size(); v_it++)
#else
				for (u32 v_it=0; v_it<sector->r_frustums.size(); v_it++)
#endif
				{
					set_Frustum			(&(sector->r_frustums[v_it]));
					if (!View->testSphere_dirty(spatial->spatial.sphere.P,spatial->spatial.sphere.R))	continue;

					if (spatial->spatial.type & STYPE_RENDERABLE)
					{
						// renderable
						IRenderable*	renderable		= spatial->dcast_Renderable	();
						if (0==renderable)	{
							// It may be an glow
							CGlow*		glow				= dynamic_cast<CGlow*>(spatial);
							VERIFY							(glow);
							L_Glows->add					(glow);
						} else {
#ifdef XR_PORT
							if (!shared)	{
							if (xr_small_object(renderable->renderable.visual,spatial->spatial.sphere.P,spatial->spatial.sphere.R))	break;
#endif
							// Occlusion
							vis_data&		v_orig			= renderable->renderable.visual->vis;
							vis_data		v_copy			= v_orig;
							v_copy.box.xform				(renderable->renderable.xform);
							BOOL			bVisible		= HOM.visible(v_copy);
							v_orig.accept_frame				= v_copy.accept_frame;
							v_orig.marker					= v_copy.marker;
							v_orig.hom_frame				= v_copy.hom_frame;
							v_orig.hom_tested				= v_copy.hom_tested;
							if (!bVisible)					break;	// exit loop on frustums
#ifdef XR_PORT
							}
#endif

							// rendering
#ifdef XR_PORT
							// One object a frame has its light measured, in turn. A new one was drawn meanwhile with what the constructor assumes, half of the sky's
							// light and some sun: the pieces of a crate that broke in a dark railway car glowed (2026-12-25). "r1_light_first 0": as before
							extern int		xr_light_first;
							if ((o_it==uID_LTRACK || (xr_light_first && phase==PHASE_NORMAL && renderable->renderable_ROS() && 0==((CROS_impl*)renderable->renderable_ROS())->result_count)) && renderable->renderable_ROS())	{
#else
							if (o_it==uID_LTRACK && renderable->renderable_ROS())	{
#endif
								// track lighting environment
								CROS_impl*		T = (CROS_impl*)renderable->renderable_ROS();
								T->update			(renderable);
							}
							set_Object						(renderable);
#ifdef XR_PORT
							if (xr_profile)	{
								const u64	t	= CPU::QPC();
								renderable->renderable_Render	();
								in_drawing		+= CPU::QPC()-t;
								xr_found_object	(typeid(*renderable).name(),CPU::QPC()-t);
								xr_found_count[1]++;
							} else
#endif
							renderable->renderable_Render	();
							set_Object						(0);	//? is it needed at all
						}
					} else {
						VERIFY								(spatial->spatial.type & STYPE_LIGHTSOURCE);
						// lightsource
						light*			L					= (light*)	spatial->dcast_Light	();
						VERIFY								(L);
						if (L->spatial.sector)				{
							vis_data&		vis		= L->get_homdata	( );
							if	(HOM.visible(vis))	L_DB->add_light		(L);
						}
					}
					break;	// exit loop on frustums
				}
			}
#ifdef XR_PORT
			xr_find_ticks[quick][2]			+= CPU::QPC()-loop_began-in_drawing;
#endif
		}

#ifdef XR_PORT
		xr_see_things				= false;
		xr_bones_end				();
		xr_ticks_objects			+= CPU::QPC()-objects_began;
		LAP("find: shadows, lamp");
#endif
		// Calculate miscelaneous stuff
		L_Shadows->calculate								();
#ifdef XR_PORT
		LAP("find: light on things");
#endif
		L_Projector->calculate								();
#ifdef XR_PORT
		L_Shadows->start									();		// which ground the shadows fall on: beside this thread, until they are drawn
#endif
	}
	else
	{
		set_Object											(0);
		/*
		g_pGameLevel->pHUD->Render_First					();	
		g_pGameLevel->pHUD->Render_Last						();	

		// Calculate miscelaneous stuff
		L_Shadows->calculate								();
		L_Projector->calculate								();
		*/
	}

#ifdef XR_PORT
	xr_stream_frame						(&Device.vCameraPosition.x,xr_small_pixels());
#endif
	// End calc
	Device.Statistic->RenderCALC.End	();
}

void	CRender::rmNear		()
{
	IRender_Target* T	=	getTarget	();
	D3DVIEWPORT9 VP		=	{0,0,T->get_width(),T->get_height(),0,0.02f };
	CHK_DX				(HW.pDevice->SetViewport(&VP));
}
void	CRender::rmFar		()
{
	IRender_Target* T	=	getTarget	();
	D3DVIEWPORT9 VP		=	{0,0,T->get_width(),T->get_height(),0.99999f,1.f };
	CHK_DX				(HW.pDevice->SetViewport(&VP));
}
void	CRender::rmNormal	()
{
	IRender_Target* T	=	getTarget	();
	D3DVIEWPORT9 VP		= {0,0,T->get_width(),T->get_height(),0,1.f };
	CHK_DX				(HW.pDevice->SetViewport(&VP));
}

extern u32 g_r;
#if defined(XR_PORT) && !defined(__vita__)
extern int	xr_pieces_wanted;		// r__pieces.cpp
extern void	xr_pieces_start	();
extern void	xr_pieces_show	();
extern void	xr_pieces_check	();
extern void	xr_pieces_kind	(const char* kind);
#define KIND(s)	xr_pieces_kind(s)
#else
#define KIND(s)
#endif
void	CRender::Render		()
{
	g_r											= 1;
	Device.Statistic->RenderDUMP.Begin();
	// Begin
	LAP("draw: begin");
	Target->Begin								();
#if defined(XR_PORT) && !defined(__vita__)
	const bool	counting						= xr_pieces_wanted>0;
	if (xr_pieces_wanted<0)	{ xr_pieces_check(); xr_pieces_wanted = 0; }
	if (counting)	{ xr_pieces_wanted--; xr_pieces_start(); }
#endif
	KIND("hands");
	LAP("draw: hands");
	o.vis_intersect								= FALSE			;
	phase										= PHASE_NORMAL	;
#ifdef XR_PORT
	if (!xr_see_now)	r_dsgraph_render_hud	();				// hud
#else
	r_dsgraph_render_hud						();				// hud
#endif
	Device.Statistic->RenderDUMP_HUD.Begin		();
	KIND("level");
	LAP("draw: level");
#ifdef XR_PORT
	xr_see_on									= xr_see_now;
	r_dsgraph_render_graph						(0);			// normal level
	if (xr_see_now)	{
		KIND("hands");
		r_dsgraph_render_hud					();				// after the level, so that it hides nothing of it: r__see.cpp
		xr_see_now								= false;
	}
#else
	r_dsgraph_render_graph						(0);			// normal level
#endif
	Device.Statistic->RenderDUMP_HUD.End			();
#ifdef XR_PORT
	LAP("find: grass");
	if (Details && Details->dtFS && psDeviceFlags.is(rsDetails))	Details->MT_SYNC();	// which grass, and its cache
#endif
	LAP("draw: grass");
	if(Details)Details->Render					();				// grass / details
	LAP("draw: flat trees");
	r_dsgraph_render_lods						(true,false);	// lods - FB
	LAP("draw: sky, clouds");

	g_pGamePersistent->Environment().RenderSky	();				// sky / sun
	g_pGamePersistent->Environment().RenderClouds	();				// clouds

	r_pmask										(true,false);	// disable priority "1"
	o.vis_intersect								= TRUE			;
	HOM.Disable									();
	KIND("lamp light");
	LAP("draw: lamps");
	L_Dynamic->render							();				// addititional light sources
	LAP("draw: marks");
	if(Wallmarks){
		g_r										= 0;
		Wallmarks->Render						();				// wallmarks has priority as normal geometry
	}
	HOM.Enable									();
	o.vis_intersect								= FALSE			;
	phase										= PHASE_NORMAL	;
	r_pmask										(true,true);	// enable priority "0" and "1"
	Device.Statistic->TEST2.Begin				();
	LAP("draw: shadows");
	if(L_Shadows)L_Shadows->render				();				// ... and shadows
	LAP("draw: flat trees");
	r_dsgraph_render_lods						(false,true);	// lods - FB
	KIND("level");
	LAP("draw: level, second");
	r_dsgraph_render_graph						(1);			// normal level, secondary priority
	PortalTraverser.fade_render					();				// faded-portals
	KIND("transparent");
	LAP("draw: transparent");
	r_dsgraph_render_sorted						();				// strict-sorted geoms
#ifdef XR_PORT
	xr_see_late									();
#endif
	LAP("draw: glows, flares, rain");
	if(L_Glows)L_Glows->Render					();				// glows
	g_pGamePersistent->Environment().RenderFlares	();				// lens-flares
	g_pGamePersistent->Environment().RenderLast	();				// rain/thunder-bolts

	Device.Statistic->TEST2.End					();
	// Postprocess, if necessary
#if defined(XR_PORT) && !defined(__vita__)
	if (counting)	xr_pieces_show			();
#endif
	LAP("draw: picture effects");
	Target->End									();
	LAP("draw: lamp picture");
	if (L_Projector) L_Projector->finalize		();
	LAP("other things in the render list");

	// HUD
	Device.Statistic->RenderDUMP.End	();
}

void	CRender::ApplyBlur4		(FVF::TL4uv* pv, u32 w, u32 h, float k)
{
	float	_w					= float(w);
	float	_h					= float(h);
	float	kw					= (1.f/_w)*k;
	float	kh					= (1.f/_h)*k;
	Fvector2					p0,p1;
	p0.set						(.5f/_w, .5f/_h);
	p1.set						((_w+.5f)/_w, (_h+.5f)/_h );
	u32		_c					= 0xffffffff;

	// Fill vertex buffer
	pv->p.set(EPS,			float(_h+EPS),	EPS,1.f); pv->color=_c; pv->uv[0].set(p0.x-kw,p1.y-kh);pv->uv[1].set(p0.x+kw,p1.y+kh);pv->uv[2].set(p0.x+kw,p1.y-kh);pv->uv[3].set(p0.x-kw,p1.y+kh);pv++;
	pv->p.set(EPS,			EPS,			EPS,1.f); pv->color=_c; pv->uv[0].set(p0.x-kw,p0.y-kh);pv->uv[1].set(p0.x+kw,p0.y+kh);pv->uv[2].set(p0.x+kw,p0.y-kh);pv->uv[3].set(p0.x-kw,p0.y+kh);pv++;
	pv->p.set(float(_w+EPS),float(_h+EPS),	EPS,1.f); pv->color=_c; pv->uv[0].set(p1.x-kw,p1.y-kh);pv->uv[1].set(p1.x+kw,p1.y+kh);pv->uv[2].set(p1.x+kw,p1.y-kh);pv->uv[3].set(p1.x-kw,p1.y+kh);pv++;
	pv->p.set(float(_w+EPS),EPS,			EPS,1.f); pv->color=_c; pv->uv[0].set(p1.x-kw,p0.y-kh);pv->uv[1].set(p1.x+kw,p0.y+kh);pv->uv[2].set(p1.x+kw,p0.y-kh);pv->uv[3].set(p1.x-kw,p0.y+kh);pv++;
}

#include "../GameFont.h"
void	CRender::Statistics	(CGameFont* _F)
{
	CGameFont&	F	= *_F;
	F.OutNext	(" **** Occ-Q(%03.1f) **** ",100.f*f32(stats.o_culled)/f32(stats.o_queries?stats.o_queries:1));
	F.OutNext	(" total  : %2d",	stats.o_queries	);	stats.o_queries = 0;
	F.OutNext	(" culled : %2d",	stats.o_culled	);	stats.o_culled	= 0;
	F.OutSkip	();
#ifdef DEBUG
	HOM.stats	();
#endif
}

#pragma comment(lib,"d3dx9.lib")
HRESULT	CRender::shader_compile			(
		LPCSTR							name,
		LPCSTR                          pSrcData,
		UINT                            SrcDataLen,
		void*							_pDefines,
		void*							_pInclude,
		LPCSTR                          pFunctionName,
		LPCSTR                          pTarget,
		DWORD                           Flags,
		void*							_ppShader,
		void*							_ppErrorMsgs,
		void*							_ppConstantTable)
{
	D3DXMACRO						defines			[128];
	int								def_it			= 0;
	CONST D3DXMACRO*                pDefines		= (CONST D3DXMACRO*)	_pDefines;
	if (pDefines)	{
		// transfer existing defines
		for (;;def_it++)	{
			if (0==pDefines[def_it].Name)	break;
			defines[def_it]			= pDefines[def_it];
		}
	}
	// options
	if (o.forceskinw)		{
		defines[def_it].Name		=	"SKIN_COLOR";
		defines[def_it].Definition	=	"1";
		def_it						++;
	}
	if (m_skinning<0)		{
		defines[def_it].Name		=	"SKIN_NONE";
		defines[def_it].Definition	=	"1";
		def_it						++;
	}
	if (0==m_skinning)		{
		defines[def_it].Name		=	"SKIN_0";
		defines[def_it].Definition	=	"1";
		def_it						++;
	}
	if (1==m_skinning)		{
		defines[def_it].Name		=	"SKIN_1";
		defines[def_it].Definition	=	"1";
		def_it						++;
	}
	if (2==m_skinning)		{
		defines[def_it].Name		=	"SKIN_2";
		defines[def_it].Definition	=	"1";
		def_it						++;
	}
	// finish
	defines[def_it].Name			=	0;
	defines[def_it].Definition		=	0;
	def_it							++;
	R_ASSERT						(def_it<128);

	LPD3DXINCLUDE                   pInclude		= (LPD3DXINCLUDE)		_pInclude;
	LPD3DXBUFFER*                   ppShader		= (LPD3DXBUFFER*)		_ppShader;
	LPD3DXBUFFER*                   ppErrorMsgs		= (LPD3DXBUFFER*)		_ppErrorMsgs;
	LPD3DXCONSTANTTABLE*            ppConstantTable	= (LPD3DXCONSTANTTABLE*)_ppConstantTable;
#ifdef	D3DXSHADER_USE_LEGACY_D3DX9_31_DLL	//	December 2006 and later
	HRESULT		_result	= D3DXCompileShader(pSrcData,SrcDataLen,defines,pInclude,pFunctionName,pTarget,Flags|D3DXSHADER_USE_LEGACY_D3DX9_31_DLL,ppShader,ppErrorMsgs,ppConstantTable);
#else
	HRESULT		_result	= D3DXCompileShader(pSrcData,SrcDataLen,defines,pInclude,pFunctionName,pTarget,Flags,ppShader,ppErrorMsgs,ppConstantTable);
#endif

	if (SUCCEEDED(_result) && o.disasm)
	{
		ID3DXBuffer*		code	= *((LPD3DXBUFFER*)_ppShader);
		ID3DXBuffer*		disasm	= 0;
		D3DXDisassembleShader		(LPDWORD(code->GetBufferPointer()), FALSE, 0, &disasm );
		string_path			dname;
		strconcat			(sizeof(dname),dname,"disasm\\",name,('v'==pTarget[0])?".vs":".ps" );
		IWriter*			W		= FS.w_open("$logs$",dname);
		W->w				(disasm->GetBufferPointer(),disasm->GetBufferSize());
		FS.w_close			(W);
		_RELEASE			(disasm);
	}
	return		_result;
}

