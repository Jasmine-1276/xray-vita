#include "stdafx.h"
#ifdef XR_PORT	// the visual two ahead: its type and bounds lie in its first two cache lines
#	define XR_PF_VISUAL(I,E)	if ((E)-(I)>2) { xr_prefetch(*((I)+2)); xr_prefetch((const char*)*((I)+2)+32); }
#else
#	define XR_PF_VISUAL(I,E)
#endif

#include "../FHierrarhyVisual.h"
#include "../SkeletonCustom.h"
#include "../Fmesh.h"
#include "../IRenderable.h"

#include "FLOD.h"
#include "ParticleGroup.h"
#include "FTreeVisual.h"
#include "r__see.h"
#include "r__level.h"
#ifdef XR_PORT
#include "xr_stream.h"
#endif

using	namespace R_dsgraph;

////////////////////////////////////////////////////////////////////////////////////////////////////
// Scene graph actual insertion and sorting ////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////
float		r_ssaDISCARD;
float		r_ssaDONTSORT;
float		r_ssaLOD_A,			r_ssaLOD_B;
float		r_ssaGLOD_start,	r_ssaGLOD_end;
float		r_ssaHZBvsTEX;

ICF	float	CalcSSA				(float& distSQ, Fvector& C, IRender_Visual* V)
{
	float R	= V->vis.sphere.R + 0;
	distSQ	= Device.vCameraPosition.distance_to_sqr(C)+EPS;
	return	R/distSQ;
}
ICF	float	CalcSSA				(float& distSQ, Fvector& C, float R)
{
	distSQ	= Device.vCameraPosition.distance_to_sqr(C)+EPS;
	return	R/distSQ;
}

#ifdef XR_PORT
////////////////////////////////////////////////////////////////////////////////////////////////////
// Small things are left out by their size on the screen, whole groups at once, and the bones of
// distant characters are not calculated each frame. Sizes are diameters in pixels.
float		ps_r__small_static	= 4.f;		// level geometry
float		ps_r__small_moving	= 5.f;		// items, crates, particles
float		ps_r__small_people	= 2.f;		// characters and animals: they matter for the game
int			ps_r__bone_steps	= 1;		// 0: all bones each frame
float		ps_r__bone_pixels	= 64.f;		// "r__bone_pixels": models smaller than this get a new pose each second frame, half as large each third, ..
u64			xr_ticks_static, xr_ticks_objects, xr_ticks_bones;	// "profile", see Stats.cpp
u32			xr_bones_done, xr_bones_kept, xr_small_count;
static float	s_pixels		= 1.f;		// of 1 m at 1 m
static BOOL		s_whole			= FALSE;	// the parts of a model go with the model

void		xr_small_begin		()			// each frame
{
	s_pixels			= .5f*float(Device.dwHeight)/tanf(deg2rad(Device.fFOV)*.5f);
}
float		xr_small_pixels		()			{ return s_pixels; }
ICF	float	xr_size				(const Fvector& P, float R)
{
	return 2.f*R*s_pixels/(Device.vCameraPosition.distance_to(P)+EPS);
}
// All that is inside of this sphere is smaller
ICF	BOOL	xr_small_group		(const vis_data& vis, float limit)
{
	const float	nearest	= Device.vCameraPosition.distance_to(vis.sphere.P)-vis.sphere.R;
	if (nearest<=0 || 2.f*vis.sphere.R*s_pixels>=limit*nearest)	return FALSE;
	xr_small_count++;
	return TRUE;
}
// The same on any thread, without counting
bool		xr_small_seen		(IRender_Visual* V, const Fvector& P, float R)
{
	return xr_size(P,R)<(V->Type==MT_SKELETON_ANIM?ps_r__small_people:ps_r__small_moving);
}
// Will xr_bones() below calculate the bones of this one now, all of them? The models of characters far away take turns
bool		xr_bones_each_frame	(CKinematics* K, const Fmatrix& xform)
{
	Fvector		P;	xform.transform_tiny(P,K->vis.sphere.P);
	if (K->m_lod)	{ float D; if (CalcSSA(D,P,K->vis.sphere.R/2.f)<r_ssaLOD_A)	return false; }
	return		!ps_r__bone_steps || xr_size(P,K->vis.sphere.R)>=ps_r__bone_pixels;
}
BOOL		xr_small_object		(IRender_Visual* V, const Fvector& P, float R)
{
	if (xr_size(P,R)>=(V->Type==MT_SKELETON_ANIM?ps_r__small_people:ps_r__small_moving))	return FALSE;
	xr_small_count++;
	return TRUE;
}
// UCalc_Time is protected
struct xr_bone_time : public CKinematics
{
	static u32	get				(CKinematics* K)	{ return K->*(&xr_bone_time::UCalc_Time); }
};
extern void	xr_bones_drawn		(CKinematics* K);	// SkeletonRigid.cpp
static void	xr_bones			(CKinematics* K, const Fmatrix& xform, BOOL hud)
{
	const u64	began	= CPU::QPC();
	u32			step	= 1;
	K->xr_drawn		= Device.dwFrame;
	if (ps_r__bone_steps && !hud)	{
		Fvector		P;	xform.transform_tiny(P,K->vis.sphere.P);
		const float	s	= xr_size(P,K->vis.sphere.R)*64.f/ps_r__bone_pixels;
		step			= s>=64.f?1:s>=32.f?2:s>=16.f?3:4;
	}
	// Characters take turns. After a quarter of a second it is always done
	if (step>1 && (Device.dwFrame+K->xr_number)%step && Device.dwTimeGlobal<xr_bone_time::get(K)+250)
		xr_bones_kept++;
	else {
		K->CalculateBones(TRUE);
		xr_bones_done++;
		if (step==1 && !hud)	xr_bones_drawn(K);
	}
	xr_ticks_bones		+= CPU::QPC()-began;
}
#endif

void R_dsgraph_structure::r_dsgraph_insert_dynamic	(IRender_Visual *pVisual, Fvector& Center)
{
	CRender&	RI			=	RImplementation;

	if (pVisual->vis.marker	==	RI.marker)	return	;
	pVisual->vis.marker		=	RI.marker			;

	if (RI.o.vis_intersect &&	(pVisual->vis.accept_frame!=Device.dwFrame))	return;
	pVisual->vis.accept_frame	=	Device.dwFrame	;

	float distSQ			;
	float SSA				=	CalcSSA		(distSQ,Center,pVisual);
	if (SSA<=r_ssaDISCARD)		return;
#ifdef XR_PORT
	if (!s_whole && !val_bHUD && xr_size(Center,pVisual->vis.sphere.R)<ps_r__small_moving)	{ xr_small_count++; return; }
#endif

	// Distortive geometry should be marked and R2 special-cases it
	// a) Allow to optimize RT order
	// b) Should be rendered to special distort buffer in another pass
	VERIFY						(pVisual->shader._get());
	ShaderElement*		sh_d	= &*pVisual->shader->E[4];
#ifdef XR_PORT
	bool	hidden				= false;
	if (xr_see_things && !RI.val_bHUD && !RI.val_bInvisible)	{
		ShaderElement*	s		= RImplementation.rimp_select_sh_dynamic	(pVisual,distSQ);
		const bool		haze	= RImplementation.o.distortion && sh_d && sh_d->flags.bDistort && pmask[sh_d->flags.iPriority/2];
		if (s && !pmask[s->flags.iPriority/2])	s = 0;
		if (s || haze)	hidden	= xr_see_other(pVisual,s,SSA,Center,RI.val_pTransform,RI.val_pObject,sh_d);
	}
	if (!hidden)
#endif
	if (RImplementation.o.distortion && sh_d && sh_d->flags.bDistort && pmask[sh_d->flags.iPriority/2]) {
		mapSorted_Node* N		= mapDistort.insertInAnyWay	(distSQ);
		N->val.ssa				= SSA;
		N->val.pObject			= RI.val_pObject;
		N->val.pVisual			= pVisual;
		N->val.Matrix			= *RI.val_pTransform;
		N->val.se				= sh_d;		// 4=L_special
	}

	// Select shader
	ShaderElement*	sh		=	RImplementation.rimp_select_sh_dynamic	(pVisual,distSQ);
	if (0==sh)								return;
	if (!pmask[sh->flags.iPriority/2])		return;

#ifdef XR_PORT
	if (!RI.val_bInvisible)	xr_stream_see	(pVisual->xr_surface,RI.val_bHUD?XR_STREAM_HUD:distSQ);
#endif
	// Create common node
	// NOTE: Invisible elements exist only in R1
	_MatrixItem		item	= {SSA,RI.val_pObject,pVisual,*RI.val_pTransform};

	// HUD rendering
	if (RI.val_bHUD)			{
		if (sh->flags.bStrictB2F)	{
			mapSorted_Node* N		= mapSorted.insertInAnyWay	(distSQ);
			N->val.ssa				= SSA;
			N->val.pObject			= RI.val_pObject;
			N->val.pVisual			= pVisual;
			N->val.Matrix			= *RI.val_pTransform;
			N->val.se				= sh;
			return;
		} else {
			mapHUD_Node* N			= mapHUD.insertInAnyWay		(distSQ);
			N->val.ssa				= SSA;
			N->val.pObject			= RI.val_pObject;
			N->val.pVisual			= pVisual;
			N->val.Matrix			= *RI.val_pTransform;
			N->val.se				= sh;
			return;
		}
	}

	// Shadows registering
	RI.L_Shadows->add_element	(item);
	if (RI.val_bInvisible)		return;
#ifdef XR_PORT
	if (hidden)					return;
#endif

	// strict-sorting selection
	if (sh->flags.bStrictB2F)	{
		mapSorted_Node* N		= mapSorted.insertInAnyWay	(distSQ);
		N->val.ssa				= SSA;
		N->val.pObject			= RI.val_pObject;
		N->val.pVisual			= pVisual;
		N->val.Matrix			= *RI.val_pTransform;
		N->val.se				= sh;
		return;
	}


	// the most common node
	SPass&						pass	= *sh->passes.front	();
	mapMatrix_T&				map		= mapMatrix			[sh->flags.iPriority/2];
#ifdef USE_RESOURCE_DEBUGGER
	mapMatrixVS::TNode*			Nvs		= map.insert		(pass.vs);
	mapMatrixPS::TNode*			Nps		= Nvs->val.insert	(pass.ps);
#else
	mapMatrixVS::TNode*			Nvs		= map.insert		(pass.vs->vs);
	mapMatrixPS::TNode*			Nps		= Nvs->val.insert	(pass.ps->ps);
#endif
	mapMatrixCS::TNode*			Ncs		= Nps->val.insert	(pass.constants._get());
	mapMatrixStates::TNode*		Nstate	= Ncs->val.insert	(pass.state->state);
	mapMatrixTextures::TNode*	Ntex	= Nstate->val.insert(pass.T._get());
	mapMatrixItems&				items	= Ntex->val;
	items.push_back						(item);

	// Need to sort for HZB efficient use
	if (SSA>Ntex->val.ssa)		{ Ntex->val.ssa = SSA;
	if (SSA>Nstate->val.ssa)	{ Nstate->val.ssa = SSA;
	if (SSA>Ncs->val.ssa)		{ Ncs->val.ssa = SSA;
	if (SSA>Nps->val.ssa)		{ Nps->val.ssa = SSA;
	if (SSA>Nvs->val.ssa)		{ Nvs->val.ssa = SSA;
	} } } } }

}

void R_dsgraph_structure::r_dsgraph_insert_static	(IRender_Visual *pVisual)
{
	CRender&	RI				=	RImplementation;

	if (pVisual->vis.marker		==	RI.marker)	return	;
	pVisual->vis.marker			=	RI.marker			;
#ifdef XR_PORT
	extern const Fbox*	xr_lamp_box;	// LightPPA.cpp
	if (xr_lamp_box && !xr_lamp_box->intersect(pVisual->vis.box))	return;
#endif

	if (RI.o.vis_intersect &&	(pVisual->vis.accept_frame!=Device.dwFrame))	return;
	pVisual->vis.accept_frame	=	Device.dwFrame		;

	float distSQ;
	float SSA					=	CalcSSA		(distSQ,pVisual->vis.sphere.P,pVisual);
	if (SSA<=r_ssaDISCARD)		return;
#ifdef XR_PORT
	if (xr_size(pVisual->vis.sphere.P,pVisual->vis.sphere.R)<ps_r__small_static)	{ xr_small_count++; return; }
#endif

	// Distortive geometry should be marked and R2 special-cases it
	// a) Allow to optimize RT order
	// b) Should be rendered to special distort buffer in another pass
	VERIFY						(pVisual->shader._get());
	ShaderElement*		sh_d	= &*pVisual->shader->E[4];
	if (RImplementation.o.distortion && sh_d && sh_d->flags.bDistort && pmask[sh_d->flags.iPriority/2]) {
		mapSorted_Node* N		= mapDistort.insertInAnyWay		(distSQ);
		N->val.ssa				= SSA;
		N->val.pObject			= NULL;
		N->val.pVisual			= pVisual;
		N->val.Matrix			= Fidentity;
		N->val.se				= &*pVisual->shader->E[4];		// 4=L_special
	}

	// Select shader
	ShaderElement*		sh		= RImplementation.rimp_select_sh_static(pVisual,distSQ);
	if (0==sh)								return;
	if (!pmask[sh->flags.iPriority/2])		return;

	// strict-sorting selection
#ifdef XR_PORT
	xr_stream_see				(pVisual->xr_surface,0);
	if (xr_see_on && (sh->flags.bStrictB2F || sh->flags.iPriority/2==1) && xr_see_other(pVisual,sh,SSA,pVisual->vis.sphere.P,0,0))	return;
#endif
	if (sh->flags.bStrictB2F) {
		mapSorted_Node* N			= mapSorted.insertInAnyWay(distSQ);
		N->val.pObject				= NULL;
		N->val.pVisual				= pVisual;
		N->val.Matrix				= Fidentity;
		N->val.se					= sh;
		return;
	}


#ifdef XR_PORT
	xr_level_seen				(pVisual,SSA);
	if (xr_see_on && sh->flags.iPriority/2==0 && xr_see_static(pVisual,sh,SSA))	return;
#endif
	if	(val_feedback && counter_S==val_feedback_breakp)	val_feedback->rfeedback_static(pVisual);

	counter_S					++;
	SPass&						pass	= *sh->passes.front	();
	mapNormal_T&				map		= mapNormal			[sh->flags.iPriority/2];
#ifdef USE_RESOURCE_DEBUGGER
	mapNormalVS::TNode*			Nvs		= map.insert		(pass.vs);
	mapNormalPS::TNode*			Nps		= Nvs->val.insert	(pass.ps);
#else
	mapNormalVS::TNode*			Nvs		= map.insert		(pass.vs->vs);
	mapNormalPS::TNode*			Nps		= Nvs->val.insert	(pass.ps->ps);
#endif
	mapNormalCS::TNode*			Ncs		= Nps->val.insert	(pass.constants._get());
	mapNormalStates::TNode*		Nstate	= Ncs->val.insert	(pass.state->state);
	mapNormalTextures::TNode*	Ntex	= Nstate->val.insert(pass.T._get());
	mapNormalItems&				items	= Ntex->val;
	_NormalItem					item	= {SSA,pVisual};
	items.push_back						(item);

	// Need to sort for HZB efficient use
	if (SSA>Ntex->val.ssa)		{ Ntex->val.ssa = SSA;
	if (SSA>Nstate->val.ssa)	{ Nstate->val.ssa = SSA;
	if (SSA>Ncs->val.ssa)		{ Ncs->val.ssa = SSA;
	if (SSA>Nps->val.ssa)		{ Nps->val.ssa = SSA;
	if (SSA>Nvs->val.ssa)		{ Nvs->val.ssa = SSA;
	} } } } }

}

////////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////
void CRender::add_leafs_Dynamic	(IRender_Visual *pVisual)
{
	if (0==pVisual)				return;

	// Visual is 100% visible - simply add it
	xr_vector<IRender_Visual*>::iterator I,E;	// it may be useful for 'hierrarhy' visual

	switch (pVisual->Type) {
	case MT_PARTICLE_GROUP:
		{
			// Add all children, doesn't perform any tests
			PS::CParticleGroup* pG	= (PS::CParticleGroup*)pVisual;
			for (PS::CParticleGroup::SItemVecIt i_it=pG->items.begin(); i_it!=pG->items.end(); i_it++)	{
				PS::CParticleGroup::SItem&			I		= *i_it;
				if (I._effect)		add_leafs_Dynamic		(I._effect);
				for (xr_vector<IRender_Visual*>::iterator pit = I._children_related.begin();	pit!=I._children_related.end(); pit++)	add_leafs_Dynamic(*pit);
				for (xr_vector<IRender_Visual*>::iterator pit = I._children_free.begin();		pit!=I._children_free.end();	pit++)	add_leafs_Dynamic(*pit);
			}
		}
		return;
	case MT_HIERRARHY:
		{
			// Add all children, doesn't perform any tests
			FHierrarhyVisual* pV = (FHierrarhyVisual*)pVisual;
			I = pV->children.begin	();
			E = pV->children.end	();
			for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Dynamic	(*I); }
		}
		return;
	case MT_SKELETON_ANIM:
	case MT_SKELETON_RIGID:
		{
			// Add all children, doesn't perform any tests
			CKinematics * pV			= (CKinematics*)pVisual;
			BOOL	_use_lod			= FALSE	;
			if (pV->m_lod)				
			{
				Fvector							Tpos;	float		D;
				val_pTransform->transform_tiny	(Tpos, pV->vis.sphere.P);
				float		ssa		=	CalcSSA	(D,Tpos,pV->vis.sphere.R/2.f);	// assume dynamics never consume full sphere
				if (ssa<r_ssaLOD_A)	_use_lod	= TRUE;
			}
			if (_use_lod)				
			{
				add_leafs_Dynamic			(pV->m_lod)		;
			} else {
#ifdef XR_PORT
				if (!val_bHUD)	{
					Fvector		center;	val_pTransform->transform_tiny	(center,pV->vis.sphere.P);
					if (xr_small_object(pV,center,pV->vis.sphere.R))	break;
				}
				xr_bones					(pV,*val_pTransform,val_bHUD);
#else
				pV->CalculateBones			(TRUE);
#endif
				pV->CalculateWallmarks		();		//. bug?
				I = pV->children.begin		();
				E = pV->children.end		();
#ifdef XR_PORT
				const BOOL	whole			= s_whole;	s_whole = TRUE;
#endif
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Dynamic	(*I); }
#ifdef XR_PORT
				s_whole						= whole;
#endif
			}
		}
		return;
	default:
		{
			// General type of visual
			// Calculate distance to it's center
			Fvector							Tpos;
			val_pTransform->transform_tiny	(Tpos, pVisual->vis.sphere.P);
			r_dsgraph_insert_dynamic		(pVisual,Tpos);
		}
		return;
	}
}

void CRender::add_leafs_Static(IRender_Visual *pVisual)
{
#ifdef XR_PORT
	if (xr_small_group(pVisual->vis,ps_r__small_static))	return;
#endif
	if (!HOM.visible(pVisual->vis))		return;

	// Visual is 100% visible - simply add it
	xr_vector<IRender_Visual*>::iterator I,E;	// it may be usefull for 'hierrarhy' visuals

	switch (pVisual->Type) {
	case MT_PARTICLE_GROUP:
		{
			// Add all children, doesn't perform any tests
			PS::CParticleGroup* pG = (PS::CParticleGroup*)pVisual;
			for (PS::CParticleGroup::SItemVecIt i_it=pG->items.begin(); i_it!=pG->items.end(); i_it++){
				PS::CParticleGroup::SItem&			I		= *i_it;
				if (I._effect)		add_leafs_Dynamic		(I._effect);
				for (xr_vector<IRender_Visual*>::iterator pit = I._children_related.begin();	pit!=I._children_related.end(); pit++)	add_leafs_Dynamic(*pit);
				for (xr_vector<IRender_Visual*>::iterator pit = I._children_free.begin();		pit!=I._children_free.end();	pit++)	add_leafs_Dynamic(*pit);
			}
		}
		return;
	case MT_HIERRARHY:
		{
			// Add all children, doesn't perform any tests
			FHierrarhyVisual* pV	= (FHierrarhyVisual*)pVisual;
			I = pV->children.begin	();
			E = pV->children.end	();
			for (; I!=E; I++)		{ XR_PF_VISUAL(I,E); add_leafs_Static (*I); }
		}
		return;
	case MT_SKELETON_ANIM:
	case MT_SKELETON_RIGID:
		{
			// Add all children, doesn't perform any tests
			CKinematics * pV		= (CKinematics*)pVisual;
			pV->CalculateBones		(TRUE);
			I = pV->children.begin	();
			E = pV->children.end	();
			for (; I!=E; I++)		{ XR_PF_VISUAL(I,E); add_leafs_Static	(*I); }
		}
		return;
	case MT_LOD:
		{
			FLOD		* pV	=		(FLOD*) pVisual;
			float		D;
			float		ssa		=		CalcSSA(D,pV->vis.sphere.P,pV);
			ssa					*=		pV->lod_factor;
			if (ssa<r_ssaLOD_A)
			{
				if (ssa<r_ssaDISCARD)	return;
				mapLOD_Node*	N	=	mapLOD.insertInAnyWay(D);
				N->val.ssa			=	ssa;
				N->val.pVisual		=	pVisual;
			}
			if (ssa>r_ssaLOD_B)
			{
				// Add all children, doesn't perform any tests
				I = pV->children.begin	();
				E = pV->children.end	();
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Static (*I); }
			}
		}
		return;
	case MT_TREE_PM:
	case MT_TREE_ST:
		{
			// General type of visual
			r_dsgraph_insert_static		(pVisual);
		}
		return;
	default:
		{
			// General type of visual
			r_dsgraph_insert_static		(pVisual);
		}
		return;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////////////////////////
BOOL CRender::add_Dynamic(IRender_Visual *pVisual, u32 planes)
{
	// Check frustum visibility and calculate distance to visual's center
	Fvector		Tpos;	// transformed position
	EFC_Visible	VIS;

	val_pTransform->transform_tiny	(Tpos, pVisual->vis.sphere.P);
	VIS = View->testSphere			(Tpos, pVisual->vis.sphere.R,planes);
	if (fcvNone==VIS) return FALSE	;

	// If we get here visual is visible or partially visible
	xr_vector<IRender_Visual*>::iterator I,E;	// it may be usefull for 'hierrarhy' visuals

	switch (pVisual->Type) {
	case MT_PARTICLE_GROUP:
		{
			// Add all children, doesn't perform any tests
			PS::CParticleGroup* pG = (PS::CParticleGroup*)pVisual;
			for (PS::CParticleGroup::SItemVecIt i_it=pG->items.begin(); i_it!=pG->items.end(); i_it++)
			{
				PS::CParticleGroup::SItem&			I		= *i_it;
				if (fcvPartial==VIS) 
				{
					if (I._effect)		add_Dynamic				(I._effect,planes);
					for (xr_vector<IRender_Visual*>::iterator pit = I._children_related.begin();	pit!=I._children_related.end(); pit++)	add_Dynamic(*pit,planes);
					for (xr_vector<IRender_Visual*>::iterator pit = I._children_free.begin();		pit!=I._children_free.end();	pit++)	add_Dynamic(*pit,planes);
				} else 
				{
					if (I._effect)		add_leafs_Dynamic		(I._effect);
					for (xr_vector<IRender_Visual*>::iterator pit = I._children_related.begin();	pit!=I._children_related.end(); pit++)	add_leafs_Dynamic(*pit);
					for (xr_vector<IRender_Visual*>::iterator pit = I._children_free.begin();		pit!=I._children_free.end();	pit++)	add_leafs_Dynamic(*pit);
				}
			}
		}
		break;
	case MT_HIERRARHY:
		{
			// Add all children
			FHierrarhyVisual* pV = (FHierrarhyVisual*)pVisual;
			I = pV->children.begin	();
			E = pV->children.end	();
			if (fcvPartial==VIS) 
			{
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_Dynamic			(*I,planes); }
			} else {
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Dynamic	(*I); }
			}
		}
		break;
	case MT_SKELETON_ANIM:
	case MT_SKELETON_RIGID:
		{
			// Add all children, doesn't perform any tests
			CKinematics * pV			= (CKinematics*)pVisual;
			BOOL	_use_lod			= FALSE	;
			if (pV->m_lod)				
			{
				Fvector							Tpos;	float		D;
				val_pTransform->transform_tiny	(Tpos, pV->vis.sphere.P);
				float		ssa		=	CalcSSA	(D,Tpos,pV->vis.sphere.R/2.f);	// assume dynamics never consume full sphere
				if (ssa<r_ssaLOD_A)	_use_lod	= TRUE		;
			}
			if (_use_lod)
			{
				add_leafs_Dynamic			(pV->m_lod)		;
			} else 
			{
#ifdef XR_PORT
				if (!val_bHUD)	{
					Fvector		center;	val_pTransform->transform_tiny	(center,pV->vis.sphere.P);
					if (xr_small_object(pV,center,pV->vis.sphere.R))	break;
				}
				xr_bones					(pV,*val_pTransform,val_bHUD);
#else
				pV->CalculateBones			(TRUE);
#endif
				pV->CalculateWallmarks		();		//. bug?
				I = pV->children.begin		();
				E = pV->children.end		();
#ifdef XR_PORT
				const BOOL	whole			= s_whole;	s_whole = TRUE;
#endif
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Dynamic	(*I); }
#ifdef XR_PORT
				s_whole						= whole;
#endif
			}
			/*
			I = pV->children.begin		();
			E = pV->children.end		();
			if (fcvPartial==VIS) {
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_Dynamic			(*I,planes); }
			} else {
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Dynamic	(*I); }
			}
			*/
		}
		break;
	default:
		{
			// General type of visual
			r_dsgraph_insert_dynamic(pVisual,Tpos);
		}
		break;
	}
	return TRUE;
}

void CRender::add_Static(IRender_Visual *pVisual, u32 planes)
{
	// Check frustum visibility and calculate distance to visual's center
	EFC_Visible	VIS;
	vis_data&	vis			= pVisual->vis;
	VIS = View->testSAABB	(vis.sphere.P,vis.sphere.R,vis.box.data(),planes);
	if (fcvNone==VIS)		return;
#ifdef XR_PORT
	if (xr_small_group(vis,ps_r__small_static))	return;
#endif
	if (!HOM.visible(vis))	return;

	// If we get here visual is visible or partially visible
	xr_vector<IRender_Visual*>::iterator I,E;	// it may be usefull for 'hierrarhy' visuals

	switch (pVisual->Type) {
	case MT_PARTICLE_GROUP:
		{
			// Add all children, doesn't perform any tests
			PS::CParticleGroup* pG = (PS::CParticleGroup*)pVisual;
			for (PS::CParticleGroup::SItemVecIt i_it=pG->items.begin(); i_it!=pG->items.end(); i_it++){
				PS::CParticleGroup::SItem&			I		= *i_it;
				if (fcvPartial==VIS) {
					if (I._effect)		add_Dynamic				(I._effect,planes);
					for (xr_vector<IRender_Visual*>::iterator pit = I._children_related.begin();	pit!=I._children_related.end(); pit++)	add_Dynamic(*pit,planes);
					for (xr_vector<IRender_Visual*>::iterator pit = I._children_free.begin();		pit!=I._children_free.end();	pit++)	add_Dynamic(*pit,planes);
				} else {
					if (I._effect)		add_leafs_Dynamic		(I._effect);
					for (xr_vector<IRender_Visual*>::iterator pit = I._children_related.begin();	pit!=I._children_related.end(); pit++)	add_leafs_Dynamic(*pit);
					for (xr_vector<IRender_Visual*>::iterator pit = I._children_free.begin();		pit!=I._children_free.end();	pit++)	add_leafs_Dynamic(*pit);
				}
			}
		}
		break;
	case MT_HIERRARHY:
		{
			// Add all children
			FHierrarhyVisual* pV = (FHierrarhyVisual*)pVisual;
			I = pV->children.begin	();
			E = pV->children.end		();
			if (fcvPartial==VIS) {
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_Static			(*I,planes); }
			} else {
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Static	(*I); }
			}
		}
		break;
	case MT_SKELETON_ANIM:
	case MT_SKELETON_RIGID:
		{
			// Add all children, doesn't perform any tests
			CKinematics * pV		= (CKinematics*)pVisual;
			pV->CalculateBones		(TRUE);
			I = pV->children.begin	();
			E = pV->children.end	();
			if (fcvPartial==VIS) {
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_Static			(*I,planes); }
			} else {
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Static	(*I); }
			}
		}
		break;
	case MT_LOD:
		{
			FLOD		* pV	= (FLOD*) pVisual;
			float		D;
			float		ssa		= CalcSSA	(D,pV->vis.sphere.P,pV);
			ssa					*= pV->lod_factor;
			if (ssa<r_ssaLOD_A)	
			{
				if (ssa<r_ssaDISCARD)	return;
				mapLOD_Node*	N		= mapLOD.insertInAnyWay(D);
				N->val.ssa				= ssa;
				N->val.pVisual			= pVisual;
			}
			if (ssa>r_ssaLOD_B)
			{
				// Add all children, perform tests
				I = pV->children.begin	();
				E = pV->children.end	();
				for (; I!=E; I++)	{ XR_PF_VISUAL(I,E); add_leafs_Static	(*I); }
			}
		}
		break;
	case MT_TREE_ST:
	case MT_TREE_PM:
		{
			// General type of visual
			r_dsgraph_insert_static		(pVisual);
		}
		return;
	default:
		{
			// General type of visual
			r_dsgraph_insert_static		(pVisual);
		}
		break;
	}
}
