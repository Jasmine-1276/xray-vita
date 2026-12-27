// WallmarksEngine.h: interface for the CWallmarksEngine class.
//
//////////////////////////////////////////////////////////////////////
#pragma once
#ifdef XR_PORT
#include "../../../platform/include/xr_pool.h"
#endif

namespace WallmarksEngine {
	struct wm_slot;
}


class CWallmarksEngine
{
public:
	typedef WallmarksEngine::wm_slot	wm_slot;

public:
	struct point			{ Fvector p; Fvector2 t; };
	// The triangles of a mark: fans of so many points each, then the points of all, in one piece of memory
	struct static_wallmark 
	{
		u16					fans, verts;	// verts: when drawn as single triangles
		u8*					fan		()	{ return (u8*)(this+1); }
		point*				points	()	{ return (point*)((u8*)this+((sizeof(*this)+fans+3)&~3u)); }
	};
	// What each frame asks of every mark, side by side in memory; the triangles only of those in view
	struct mark
	{
		Fsphere				bounds;
		float				ttl;			// as of the frame its cell was last looked at (WallmarksEngine.cpp)
		static_wallmark*	W;
		u32					cell, place;	// where its cell has its number
	};
	DEFINE_VECTOR		(mark,MarkVec,MarkVecIt);
	DEFINE_VECTOR		(wm_slot*,WMSlotVec,WMSlotVecIt);
private:
	WMSlotVec			marks;
	ref_geom			hGeom;

	Fvector				sml_normal;
	CFrustum			sml_clipper;
	sPoly				sml_poly_dest;
	sPoly				sml_poly_src;

	xrXRC				xrc;
	CDB::Collector		sml_collector;
	xr_vector<u32>		sml_adjacency;
	xr_vector<point>	sml_points;		// of the mark that is being made
	xr_vector<u8>		sml_fans;

	xrCriticalSection	lock;
private:
	wm_slot*			FindSlot				(ref_shader shader);
	wm_slot*			AppendSlot				(ref_shader shader);
private:
	void				BuildMatrix				(Fmatrix &dest, float invsz, const Fvector& from);
	void				RecurseTri				(u32 T,	Fmatrix &mView);
	void				AddWallmark_internal	(CDB::TRI* pTri, const Fvector* pVerts, const Fvector &contact_point, ref_shader hTexture, float sz);

	static_wallmark*	static_wm_allocate		();
	void				static_wm_render		(static_wallmark*	W, float ttl, FVF::LIT* &V);
	void				static_wm_destroy		(static_wallmark*	W	);
	void				forget_faded			();		// port: no more than r__wallmark_max

	void				skeleton_wm_render		(intrusive_ptr<CSkeletonWallmark>, FVF::LIT* &V);
public:
						CWallmarksEngine		();
						~CWallmarksEngine		();
	// edit wallmarks
	void				AddStaticWallmark		(CDB::TRI* pTri, const Fvector* pVerts, const Fvector &contact_point, ref_shader hTexture, float sz);
	void				AddSkeletonWallmark		(intrusive_ptr<CSkeletonWallmark> wm);
	void				AddSkeletonWallmark		(const Fmatrix* xf, CKinematics* obj, ref_shader& sh, const Fvector& start, const Fvector& dir, float size);

	// render
	void				Render					();
#ifdef XR_PORT
	// The marks on the level are chosen, faded and turned into triangles beside the main thread, which only copies them in Render
	void				ahead					();		// once the view of the frame is known
	void				ahead_end				();
	void				ahead_work				();
	xr_beside			beside;
	bool				went;		// done for this frame
#endif

	void				clear					();
};
