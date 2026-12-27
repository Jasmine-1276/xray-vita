// xrCDB.cpp : Defines the entry point for the DLL application.
//

#include "StdAfx.h"
#pragma hdrstop

#include "xrCDB.h"

using namespace CDB;
using namespace Opcode;

#ifndef XR_PORT
BOOL APIENTRY DllMain( HANDLE hModule, 
					  u32  ul_reason_for_call, 
					  LPVOID lpReserved
					  )
{
    switch (ul_reason_for_call)
	{
	case DLL_PROCESS_ATTACH:
	case DLL_THREAD_ATTACH:
	case DLL_THREAD_DETACH:
	case DLL_PROCESS_DETACH:
		break;
    }
    return TRUE;
}
#endif // XR_PORT

// Model building
MODEL::MODEL	()
#ifdef PROFILE_CRITICAL_SECTIONS
	:cs(MUTEX_PROFILE_ID(MODEL))
#endif // PROFILE_CRITICAL_SECTIONS
{
	tree		= 0;
#ifdef XR_PORT
	nodes		= 0;
	nodes_count	= 0;
	keep_tree	= false;
#endif
	tris		= 0;
	tris_count	= 0;
	verts		= 0;
	verts_count	= 0;
	status		= S_INIT;
}
MODEL::~MODEL()
{
	syncronize	();		// maybe model still in building
	status		= S_INIT;
	xr_delete	(tree);
#ifdef XR_PORT
	xr_free		(nodes);	nodes_count= 0;
#endif
	xr_free		(tris);		tris_count = 0;
	xr_free		(verts);	verts_count= 0;
}

struct	BTHREAD_params
{
	MODEL*				M;
	Fvector*			V;
	int					Vcnt;
	TRI*				T;
	int					Tcnt;
	build_callback*		BC;
	void*				BCP;
};

void	MODEL::build_thread		(void *params)
{
	_initialize_cpu_thread		();
	FPU::m64r					();
	BTHREAD_params	P			= *( (BTHREAD_params*)params );
	P.M->cs.Enter				();
	P.M->build_internal			(P.V,P.Vcnt,P.T,P.Tcnt,P.BC,P.BCP);
	P.M->status					= S_READY;
	P.M->cs.Leave				();
	//Msg						("* xrCDB: cform build completed, memory usage: %d K",P.M->memory()/1024);
}

void	MODEL::build			(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp)
{
	R_ASSERT					(S_INIT == status);
    R_ASSERT					((Vcnt>=4)&&(Tcnt>=2));

	_initialize_cpu_thread		();
#ifdef _EDITOR    
	build_internal				(V,Vcnt,T,Tcnt,bc,bcp);
#else
	if(!strstr(Core.Params, "-mt_cdb"))
	{
		build_internal				(V,Vcnt,T,Tcnt,bc,bcp);
	}else
	{
		BTHREAD_params				P = { this, V, Vcnt, T, Tcnt, bc, bcp };
		thread_spawn				(build_thread,"CDB-construction",0,&P);
		while						(S_INIT	== status)	Sleep	(5);
	}
#endif
}

void	MODEL::build_internal	(Fvector* V, int Vcnt, TRI* T, int Tcnt, build_callback* bc, void* bcp)
{
	// verts
	verts_count	= Vcnt;
	verts		= xr_alloc<Fvector>	(verts_count);
	CopyMemory	(verts,V,verts_count*sizeof(Fvector));
	
	// tris
	tris_count	= Tcnt;
	tris		= xr_alloc<TRI>		(tris_count);
	CopyMemory	(tris,T,tris_count*sizeof(TRI));

	// callback
	if (bc)		bc	(verts,Vcnt,tris,Tcnt,bcp);

	// Release data pointers
	status		= S_BUILD;
	
	// Allocate temporary "OPCODE" tris + convert tris to 'pointer' form
	u32*		temp_tris	= xr_alloc<u32>	(tris_count*3);
	if (0==temp_tris)	{
		xr_free		(verts);
		xr_free		(tris);
		return;
	}
	u32*		temp_ptr	= temp_tris;
	for (int i=0; i<tris_count; i++)
	{
		*temp_ptr++	= tris[i].verts[0];
		*temp_ptr++	= tris[i].verts[1];
		*temp_ptr++	= tris[i].verts[2];
	}
	
	// Build a non quantized no-leaf tree
	OPCODECREATE	OPCC;
	OPCC.NbTris		= tris_count;
	OPCC.NbVerts	= verts_count;
	OPCC.Tris		= (unsigned*)temp_tris;
	OPCC.Verts		= (Point*)verts;
	OPCC.Rules		= SPLIT_COMPLETE | SPLIT_SPLATTERPOINTS | SPLIT_GEOMCENTER;
	OPCC.NoLeaf		= true;
	OPCC.Quantized	= false;
	// if (Memory.debug_mode) OPCC.KeepOriginal = true;

	tree			= xr_new<OPCODE_Model> ();
	if (!tree->Build(OPCC)) {
		xr_free		(verts);
		xr_free		(tris);
		xr_free		(temp_tris);
		return;
	};

	// Free temporary tris
	xr_free			(temp_tris);
#ifdef XR_PORT
	const AABBNoLeafTree*	O	= (const AABBNoLeafTree*)tree->GetTree();
	const AABBNoLeafNode*	N	= O->GetNodes();
	nodes_alloc					(O->GetNbNodes());
	for (u32 i=0; i<nodes_count; i++)
	{
		float					box[6];
		CopyMemory				(box,&N[i].mAABB.mCenter,12);
		CopyMemory				(box+3,&N[i].mAABB.mExtents,12);
		nodes_set				(i,box,N[i].HasLeaf() ? u32(N[i].mData) : u32(N[i].GetPos()-N)*2,N[i].HasLeaf2() ? u32(N[i].mData2) : u32(N[i].GetNeg()-N)*2);
	}
	if (!keep_tree)				xr_delete(tree);
#endif
	return;
}

#ifdef XR_PORT
void	MODEL::nodes_alloc	(u32 count)
{
	Fbox						B;
	B.invalidate				();
	for (int i=0; i<verts_count; i++)	B.modify(verts[i]);
	for (int k=0; k<3; k++)
	{
		const float	a			= _max(_max(_abs(B.min[k]),_abs(B.max[k])),EPS);
		scale.center[k]			= a/32767.f;
		// half the size of the level, and what rounding the centre can add to it
		scale.extents[k]		= (_max((B.max[k]-B.min[k])*.5f,EPS)+2.f*scale.center[k])/65000.f;
	}
	nodes						= xr_alloc<NODE>	(count);
	nodes_count					= count;
}

void	MODEL::nodes_set	(u32 i, const float* box, u32 link, u32 link2)
{
	NODE&	N					= nodes[i];
	for (int k=0; k<3; k++)
	{
		const float	c			= box[k], e = box[3+k];
		int			qc			= iFloor(c/scale.center[k]+.5f);
		clamp					(qc,-32767,32767);
		N.center[k]				= s16(qc);
		const float	at			= qc*scale.center[k];
		int			qe			= iCeil((_abs(c-at)+e)/scale.extents[k]);
		while (qe<65535 && (at+qe*scale.extents[k]<c+e || at-qe*scale.extents[k]>c-e))	qe++;
		R_ASSERT				(qe<=65535);
		N.extents[k]			= u16(qe);
	}
	N.link[0]					= link;
	N.link[1]					= link2;
}

// Links are (triangle*2+1) or (node*2), in the file as in memory.
void	MODEL::save_tree	(xr_vector<u32>& to)
{
	const AABBNoLeafTree*	T	= (const AABBNoLeafTree*)tree->GetTree();
	const AABBNoLeafNode*	N	= T->GetNodes();
	to.clear					();
	to.reserve					(T->GetNbNodes()*TREE_NODE);
	for (u32 i=0; i<T->GetNbNodes(); i++)
	{
		u32						out[TREE_NODE];
		CopyMemory				(out,&N[i].mAABB.mCenter,12);
		CopyMemory				(out+3,&N[i].mAABB.mExtents,12);
		out[6]					= N[i].HasLeaf()  ? u32(N[i].mData)  : u32(N[i].GetPos()-N)*2;
		out[7]					= N[i].HasLeaf2() ? u32(N[i].mData2) : u32(N[i].GetNeg()-N)*2;
		to.insert				(to.end(),out,out+TREE_NODE);
	}
}

void	MODEL::load			(int Vcnt, int Tcnt, build_callback* bc, void* bcp, read_callback* read, void* geometry, void* nodes)
{
	R_ASSERT					(S_INIT == status);
	R_ASSERT					((Vcnt>=4)&&(Tcnt>=2));
	verts_count					= Vcnt;
	verts						= xr_alloc<Fvector>	(verts_count);
	read						(verts,verts_count*sizeof(Fvector),geometry);
	tris_count					= Tcnt;
	tris						= xr_alloc<TRI>		(tris_count);
	read						(tris,tris_count*sizeof(TRI),geometry);
	if (bc)						bc	(verts,Vcnt,tris,Tcnt,bcp);

	const u32	count			= tris_count-1;
	nodes_alloc					(count);
	u32			part[512*TREE_NODE];
	for (u32 i=0; i<count; )
	{
		const u32	n			= _min(count-i,u32(512));
		read					(part,n*TREE_NODE*4,nodes);
		for (const u32* in=part; in!=part+n*TREE_NODE; in+=TREE_NODE, i++)
		{
			float				box[6];
			CopyMemory			(box,in,24);
			R_ASSERT			((in[6]>>1)<((in[6]&1)?u32(tris_count):count) && (in[7]>>1)<((in[7]&1)?u32(tris_count):count));
			nodes_set			(i,box,in[6],in[7]);
		}
	}
	status						= S_BUILD;		// as build() leaves it
}
#endif // XR_PORT

u32 MODEL::memory	()
{
	if (S_BUILD==status)	{ Msg	("! xrCDB: model still isn't ready"); return 0; }
	u32 V					= verts_count*sizeof(Fvector);
	u32 T					= tris_count *sizeof(TRI);
#ifdef XR_PORT
	return nodes_count*sizeof(NODE)+V+T+sizeof(*this);
#else
	return tree->GetUsedBytes()+V+T+sizeof(*this)+sizeof(*tree);
#endif
}

// This is the constructor of a class that has been exported.
// see xrCDB.h for the class definition
COLLIDER::COLLIDER()
{ 
	ray_mode		= 0;
	box_mode		= 0;
	frustum_mode	= 0;
#ifdef XR_PORT
	ray_solid		= 0;
	ray_end			= 0.f;
#endif
}

COLLIDER::~COLLIDER()
{
	r_free			();
}

RESULT& COLLIDER::r_add	()
{
	rd.push_back		(RESULT());
	return rd.back		();
}

void COLLIDER::r_free	()
{
	rd.clear_and_free	();
}
