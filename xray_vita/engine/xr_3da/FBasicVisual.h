#ifndef FBasicVisualH
#define FBasicVisualH
#pragma once

#include "vis_common.h"

#define VLOAD_NOVERTICES		(1<<0)
#define VLOAD_NOINDICES			(1<<1)
#define VLOAD_FORCESOFTWARE		(1<<2)

// The class itself
class	ENGINE_API				CKinematicsAnimated;
class	ENGINE_API				CKinematics;
class	ENGINE_API				IParticleCustom;

struct	ENGINE_API				IRender_Mesh	
{
	// format
	ref_geom					rm_geom;

	// verts
	IDirect3DVertexBuffer9*		p_rm_Vertices;
	u32							vBase;
	u32							vCount;

	// indices
	IDirect3DIndexBuffer9*		p_rm_Indices;
	u32							iBase;
	u32							iCount;
	u32							dwPrimitives;

	IRender_Mesh				()				{ p_rm_Vertices=0; p_rm_Indices=0;						}
	virtual ~IRender_Mesh		();
private:
	IRender_Mesh				(const IRender_Mesh& other);
	void	operator=			( const IRender_Mesh& other);
};

#ifdef XR_PORT
// xrRender/r__see.cpp: frames in which the piece was in view, was tested, and came into view; what the tests said
// at: number of its test in this frame; where: sum over the matrix it was last seen with; none: tests in a row without a pixel
struct xr_seen { u32 view, tested, since, epoch, where; u8 hidden, partly, back, at, none; };
#endif
// The class itself
class	ENGINE_API				IRender_Visual
{
public:
#ifdef _EDITOR
    ogf_desc					desc		;
#endif
#ifdef DEBUG
	shared_str					dbg_name	;
#endif
public:
	// Common data for rendering
	u32							Type		;				// visual's type
	vis_data					vis			;				// visibility-data
	ref_shader					shader		;				// pipe state, shared
#ifdef XR_PORT
	xr_seen						xr_see;
	u32							xr_surface;					// for texture streaming, 0: none (xrRender/r__stream.cpp)
	u32							xr_buffer, xr_indices;		// parts of the level: which vertex buffer, where the indices are
#endif

	virtual void				Render						(float LOD)		{};		// LOD - Level Of Detail  [0..1], Ignored
	virtual void				Load						(const char* N, IReader *data, u32 dwFlags);
	virtual void				Release						();						// Shared memory release
	virtual void				Copy						(IRender_Visual* from);
	virtual void				Spawn						()				{};
	virtual void				Depart						()				{};

	virtual	CKinematics*		dcast_PKinematics			()				{ return 0;	}
	virtual	CKinematicsAnimated*dcast_PKinematicsAnimated	()				{ return 0;	}
	virtual IParticleCustom*	dcast_ParticleCustom		()				{ return 0;	}

	IRender_Visual				();
	virtual ~IRender_Visual		();
};

#endif // !FBasicVisualH
