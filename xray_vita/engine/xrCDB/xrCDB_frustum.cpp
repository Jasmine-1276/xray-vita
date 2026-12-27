#include "StdAfx.h"
#pragma hdrstop

#include "xrCDB.h"
#include "Frustum.h"

using namespace CDB;
using namespace Opcode;

template <bool bClass3, bool bFirst>
class frustum_collider
{
public:
	COLLIDER*		dest;
	TRI*			tris;
	Fvector*		verts;
	
	const CFrustum*	F;
	
	IC void			_init		(COLLIDER* CL, Fvector* V, TRI* T, const CFrustum* _F)
	{
		dest		= CL;
		tris		= T;
		verts		= V;
		F			= _F;
	}
	IC EFC_Visible	_box		(Fvector& C, Fvector& E, u32& mask)
	{
		Fvector		mM[2];
		mM[0].sub	(C,E);
		mM[1].add	(C,E);
		return F->testAABB		(&mM[0].x,mask);
	}
	void			_prim		(DWORD prim)
	{
		if (bClass3)	{
			sPoly		src,dst;
			src.resize	(3);
			src[0]		= verts[ tris[prim].verts[0] ];
			src[1]		= verts[ tris[prim].verts[1] ];
			src[2]		= verts[ tris[prim].verts[2] ];
			if (F->ClipPoly(src,dst))
			{
				RESULT& R	= dest->r_add();
				R.id		= prim;
				R.verts[0]	= verts[ tris[prim].verts[0] ];
				R.verts[1]	= verts[ tris[prim].verts[1] ];
				R.verts[2]	= verts[ tris[prim].verts[2] ];
				R.dummy		= tris[prim].dummy;
			}
		} else {
			RESULT& R	= dest->r_add();
			R.id		= prim;
			R.verts[0]	= verts[ tris[prim].verts[0] ];
			R.verts[1]	= verts[ tris[prim].verts[1] ];
			R.verts[2]	= verts[ tris[prim].verts[2] ];
			R.dummy		= tris[prim].dummy;
		}
	}
	
#ifdef XR_PORT
	const NODE*		nodes;
	const NODE_SCALE*	scale;

	void			_stab		(const NODE* node, u32 mask)
#else
	void			_stab		(const AABBNoLeafNode* node, u32 mask)
#endif
	{
		// Actual frustum/aabb test
#ifdef XR_PORT
		Fvector		C,E;
		scale->box	(*node,C,E);
		EFC_Visible	result		= _box(C,E,mask);
#else
		EFC_Visible	result		= _box((Fvector&)node->mAABB.mCenter,(Fvector&)node->mAABB.mExtents,mask);
#endif
		if (fcvNone == result)	return;
		
#ifdef XR_PORT
		if (!(node->link[0]&1))	xr_prefetch(nodes+(node->link[0]>>1));
		if (!(node->link[1]&1))	xr_prefetch(nodes+(node->link[1]>>1));
#endif
		// 1st chield
#ifdef XR_PORT
		if (node->link[0]&1)	_prim	(node->link[0]>>1);
		else					_stab	(nodes+(node->link[0]>>1),mask);
#else
		if (node->HasLeaf())	_prim	(node->GetPrimitive());
		else					_stab	(node->GetPos(),mask);
#endif
		
		// Early exit for "only first"
		if (bFirst && dest->r_count())												return;
		
		// 2nd chield
#ifdef XR_PORT
		if (node->link[1]&1)	_prim	(node->link[1]>>1);
		else					_stab	(nodes+(node->link[1]>>1),mask);
#else
		if (node->HasLeaf2())	_prim	(node->GetPrimitive2());
		else					_stab	(node->GetNeg(),mask);
#endif
	}
};

void COLLIDER::frustum_query(const MODEL *m_def, const CFrustum& F)
{
	m_def->syncronize		();

	// Get nodes
#ifdef XR_PORT
	const NODE*	N			= m_def->nodes;
#else
	const AABBNoLeafTree*	T	= (const AABBNoLeafTree*)m_def->tree->GetTree();
	const AABBNoLeafNode*	N	= T->GetNodes();
#endif
	const DWORD				mask= F.getMask();
	r_clear					();
	
	// Binary dispatcher
	if (frustum_mode&OPT_FULL_TEST) 
	{
		if (frustum_mode&OPT_ONLYFIRST)
		{
			frustum_collider<true,true> BC;
			BC._init	(this,m_def->verts,m_def->tris,&F);
			XR_NODES	(BC);
			BC._stab	(N,mask);
		} else {
			frustum_collider<true,false> BC;
			BC._init	(this,m_def->verts,m_def->tris,&F);
			XR_NODES	(BC);
			BC._stab	(N,mask);
		}
	} else {
		if (frustum_mode&OPT_ONLYFIRST)
		{
			frustum_collider<false,true> BC;
			BC._init	(this,m_def->verts,m_def->tris,&F);
			XR_NODES	(BC);
			BC._stab	(N,mask);
		} else {
			frustum_collider<false,false> BC;
			BC._init	(this,m_def->verts,m_def->tris,&F);
			XR_NODES	(BC);
			BC._stab	(N,mask);
		}
	}
}
