// Texture streaming: what a visual tells about its textures' size on the screen. Read once, when it is loaded (platform/src/xr_stream.cpp).
#include "stdafx.h"
#pragma hdrstop
#include "../FBasicVisual.h"
#include "../Fmesh.h"
#include "xr_stream.h"

// How much of the texture's side lies on a metre: over triangles from all parts of the mesh. 0: unknown
static float	density_of			(IRender_Visual* V, IRender_Mesh* M)
{
	if (!M->p_rm_Vertices || !M->p_rm_Indices || !M->rm_geom || !M->rm_geom->dcl || M->iCount<3)	return 0;
	const bool	tree	= V->Type==MT_TREE_ST || V->Type==MT_TREE_PM;
	const bool	skinned	= V->Type==MT_SKELETON_GEOMDEF_ST || V->Type==MT_SKELETON_GEOMDEF_PM;
	const D3DVERTEXELEMENT9	*P=0, *T=0;
	const xr_vector<D3DVERTEXELEMENT9>&	dcl	= M->rm_geom->dcl->dcl_code;
	for (u32 i=0; i<dcl.size() && dcl[i].Stream!=0xff; i++)	{
		if (dcl[i].UsageIndex)	continue;
		if (dcl[i].Usage==D3DDECLUSAGE_POSITION)	P = &dcl[i];
		if (dcl[i].Usage==D3DDECLUSAGE_TEXCOORD)	T = &dcl[i];
	}
	if (!P || !T)	return 0;
	const float	p_short	= skinned?12.f/32767.f:0.f;
	const float	t_short	= skinned?16.f/32767.f:tree?1.f/2048.f:1.f/1024.f;
	if (P->Type!=D3DDECLTYPE_FLOAT3 && P->Type!=D3DDECLTYPE_FLOAT4 && !(P->Type==D3DDECLTYPE_SHORT4 && p_short))	return 0;
	const bool	t_float	= T->Type>=D3DDECLTYPE_FLOAT2 && T->Type<=D3DDECLTYPE_FLOAT4;
	if (!t_float && T->Type!=D3DDECLTYPE_SHORT2 && T->Type!=D3DDECLTYPE_SHORT4)	return 0;
	const u32	stride	= M->rm_geom->vb_stride, triangles = M->iCount/3, step = _max(triangles/24,u32(1));
	const BYTE*	vertices= M->p_rm_Vertices->data;
	const u16*	indices	= (const u16*)M->p_rm_Indices->data+M->iBase;
	if (!vertices || !M->p_rm_Indices->data || !stride)		return 0;
	float		on_texture = 0, on_surface = 0;
	for (u32 t=0; t<triangles; t+=step)	{
		Fvector		p[3];
		Fvector2	c[3];
		for (int k=0; k<3; k++)	{
			const u32	at	= (M->vBase+indices[t*3+k])*stride;
			if (at+stride>M->p_rm_Vertices->size)	return 0;
			const BYTE*	v	= vertices+at;
			if (P->Type==D3DDECLTYPE_SHORT4)	{ const s16* s = (const s16*)(v+P->Offset); p[k].set(s[0]*p_short,s[1]*p_short,s[2]*p_short); }
			else								p[k].set	(*(const Fvector*)(v+P->Offset));
			if (t_float)	c[k].set	(*(const Fvector2*)(v+T->Offset));
			else			{ const s16* s = (const s16*)(v+T->Offset); c[k].set(s[0]*t_short,s[1]*t_short); }
		}
		Fvector		a,b,n;
		a.sub		(p[1],p[0]);	b.sub(p[2],p[0]);	n.crossproduct(a,b);
		on_surface	+= n.magnitude();
		on_texture	+= _abs((c[1].x-c[0].x)*(c[2].y-c[0].y)-(c[2].x-c[0].x)*(c[1].y-c[0].y));
	}
	return on_surface>1e-8f && on_texture>0 ? _sqrt(on_texture/on_surface) : 0;
}

void	xr_stream_visual	(IRender_Visual* V, BOOL of_level)
{
	V->xr_surface			= 0;
	IRender_Mesh*	M		= dynamic_cast<IRender_Mesh*>(V);
	if (!M || !V->shader)	return;
	int			textures[3];
	float		times[3];
	int			count		= 0;
	for (u32 e=0; e<2; e++)	{					// near and far
		ShaderElement*	E	= V->shader->E[e]._get();
		if (!E)			continue;
		for (u32 p=0; p<E->passes.size(); p++)	{
			STextureList*	L	= E->passes[p]->T._get();
			if (!L)		continue;
			float		detail	= 1;
			for (u32 i=0; i<L->size(); i++)	{
				CTexture*	T	= (*L)[i].second._get();
				if (!T)	continue;
				if (detail==1.f)	detail	= Device.Resources->m_textures_description.xr_detail_times(T->cName);
				const int	n	= xr_stream_number(*T->cName);
				if (n<0 || count==3)	continue;
				const float	x	= 0==strncmp(*T->cName,"detail\\",7)?detail:1.f;
				bool		had	= false;
				for (int k=0; k<count; k++)	if (textures[k]==n)	had = true;
				if (!had)	{ textures[count]=n; times[count++]=x; }
			}
		}
	}
	if (!count)			return;
	float		density		= density_of(V,M);
	if (0==density)		density	= 1.f/_max(1.5f*V->vis.sphere.R,.01f);	// once around it
	V->xr_surface			= xr_stream_surface(of_level?&V->vis.box.min.x:0,V->vis.sphere.R,density,textures,times,count);
}
