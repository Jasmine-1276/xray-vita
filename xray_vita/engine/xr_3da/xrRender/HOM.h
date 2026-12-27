// HOM.h: interface for the CHOM class.
//
//////////////////////////////////////////////////////////////////////
#pragma once

#include "../IGame_Persistent.h"
#ifdef XR_PORT
#include "../../../platform/include/xr_pool.h"
#endif

class occTri;

class CHOM  
#ifdef DEBUG
	: public pureRender
#endif
{
private:
	xrXRC					xrc;
	CDB::MODEL*				m_pModel;
	occTri*					m_pTris;
	BOOL					bEnabled;
	Fmatrix					m_xform;
	Fmatrix					m_xform_01;
#ifdef DEBUG
	u32						tris_in_frame_visible	;
	u32						tris_in_frame			;
#endif

	xrCriticalSection		MT;
	volatile u32			MT_frame_rendered;

#ifdef XR_PORT
	// Done ahead, beside the updates, as soon as the player's camera stands (ActorCameras.cpp). Counts only if the picture then has that very camera.
	xr_beside				ahead;
	Fmatrix					ahead_full;
	Fvector					ahead_camera;
	u32						ahead_frame;
	CRandom					ahead_random;
	static void				AheadJob	(void* hom);
	bool					AheadTake	();
	void					Render_DB	(CFrustum&	base, Fmatrix& full, const Fvector& COP, CRandom& random);
#else
	void					Render_DB	(CFrustum&	base);
#endif
public:
	void					Load		();
	void					Unload		();
	void					Render		(CFrustum&	base);
#ifdef XR_PORT
	void					Ahead		();
#endif
	void					Render_ZB	();
//	void					Debug		();

	void					occlude		(Fbox2&		space) { }
	void					Disable		();
	void					Enable		();

	void	__stdcall		MT_RENDER	();
	ICF	void				MT_SYNC		()			{ 
#ifdef XR_PORT
		if (MT_frame_rendered==Device.dwFrame)	return;	// each test asks: no lock for it, the grass is tested on another thread
#endif
		if (g_pGamePersistent->m_pMainMenu && g_pGamePersistent->m_pMainMenu->IsActive())
			return;

		MT_RENDER			(); 
	}

	BOOL					visible		(vis_data&	vis);
#ifdef XR_PORT
	BOOL					visible		(vis_data&	vis, CRandom& random);	// for another thread than the main one
#endif
	BOOL					visible		(Fbox3&		B);
	BOOL					visible		(sPoly&		P);
	BOOL					visible		(Fbox2&		B, float depth);	// viewport-space (0..1)

	CHOM	();
	~CHOM	();

#ifdef DEBUG
	virtual void			OnRender	();
			void			stats		();
#endif
};
