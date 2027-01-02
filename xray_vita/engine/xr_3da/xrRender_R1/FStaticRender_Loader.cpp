#include "stdafx.h"
#include "../FBasicVisual.h"
#include "../Fmesh.h"
#include "../xrLevel.h"
#include "../x_ray.h"
#include "../IGame_Persistent.h"
#include "../xrCore/stream_reader.h"

#pragma warning(push)
#pragma warning(disable:4995)
#include <malloc.h>
#pragma warning(pop)


void CRender::level_Load(IReader *fs)
{
	R_ASSERT			(0!=g_pGameLevel);
	R_ASSERT			(!b_loaded);

	// Begin
	pApp->LoadBegin					();
	Device.Resources->DeferredLoad	(TRUE);
	IReader*						chunk;

	// Shaders
	g_pGamePersistent->LoadTitle		("st_loading_shaders");
	{
		chunk = fs->open_chunk		(fsL_SHADERS);
		R_ASSERT2					(chunk,"Level doesn't builded correctly.");
		u32 count = chunk->r_u32	();
		Shaders.resize				(count);
		for(u32 i=0; i<count; i++)	// skip first shader as "reserved" one
		{
			string512				n_sh,n_tlist;
			LPCSTR			n		= LPCSTR(chunk->pointer());
			chunk->skip_stringZ		();
			if (0==n[0])			continue;
			strcpy					(n_sh,n);
			LPSTR			delim	= strchr(n_sh,'/');
			*delim					= 0;
			strcpy					(n_tlist,delim+1);
			Shaders[i]				= Device.Resources->Create(n_sh,n_tlist);
		}
		chunk->close();
	}
#ifdef XR_PORT
	extern void					xr_gl_programs(IDirect3DDevice9* device, void (*progress)(unsigned done, unsigned all));	// d3d9_gl.cpp
	xr_gl_programs				(HW.pDevice,[](unsigned done, unsigned all) { pApp->LoadCount(done,all); });
#endif

	// Components

	L_Shadows					= xr_new<CLightShadows>		();
#ifdef XR_PORT
	L_Dynamic->level_begin		();
#endif
	L_Projector					= xr_new<CLightProjector>	();
	L_DB						= xr_new<CLight_DB>			();
	L_Glows						= xr_new<CGlowManager>		();
	Wallmarks					= xr_new<CWallmarksEngine>	();
	Details						= xr_new<CDetailManager>	();

	rmFar						();
	rmNormal					();

	marker						= 0;

	if	(!g_dedicated_server)	{
		// VB,IB,SWI
		g_pGamePersistent->LoadTitle("st_loading_geometry");
		CStreamReader				*geom = FS.rs_open	("$level$","level.geom");
		LoadBuffers					(geom);
		LoadSWIs					(geom);
		FS.r_close					(geom);

		// Visuals
		g_pGamePersistent->LoadTitle("st_loading_spatial_db");
		chunk						= fs->open_chunk(fsL_VISUALS);
		LoadVisuals					(chunk);
		chunk->close				();

		// Details
		g_pGamePersistent->LoadTitle("st_loading_details");
		Details->Load				();
	}
	
	// Sectors
	g_pGamePersistent->LoadTitle("st_loading_sectors_portals");
	LoadSectors					(fs);

	// HOM
	HOM.Load					();

	// Lights
	//pApp->LoadTitle				("Loading lights...");
	LoadLights					(fs);

	// End
	pApp->LoadEnd				();
	b_loaded					= TRUE	;
}

void CRender::level_Unload		()
{
	if (0==g_pGameLevel)		return;
	if (!b_loaded)				return;

	u32							I;

#ifdef XR_PORT
	L_Dynamic->level_end		();
#endif
	// HOM
	HOM.Unload					();
#ifdef XR_PORT
	extern void xr_stream_level_end	();
	xr_stream_level_end			();
	extern void xr_level_forget	();				// first: the pieces may still be drawn
	xr_level_forget				();
	extern void xr_see_forget	();
	xr_see_forget				();
#endif

	//*** Details
	Details->Unload				();

	//*** Sectors
	// 1.
	xr_delete					(rmPortals);
	pLastSector					= 0;
	vLastCameraPos.set			(flt_max,flt_max,flt_max);
	uLastLTRACK					= 0;

	// 2.
	for (I=0; I<Sectors.size(); I++)	xr_delete(Sectors[I]);
	Sectors.clear_and_free		();
	// 3.
	for (I=0; I<Portals.size(); I++)	xr_delete(Portals[I]);
	Portals.clear_and_free		();

	//*** Lights
	L_Glows->Unload				();
	L_DB->Unload				();

	//*** Visuals
	for (I=0; I<Visuals.size(); I++)	{
		Visuals[I]->Release();
		xr_delete(Visuals[I]);
	}
	Visuals.clear_and_free		();

	//*** SWI
	for (I=0; I<SWIs.size();I++)xr_free	(SWIs[I].sw);
	SWIs.clear					();

	//*** VB/IB
	for (I=0; I<VB.size(); I++)	_RELEASE(VB[I]);
	for (I=0; I<IB.size(); I++)	_RELEASE(IB[I]);
	DCL.clear_and_free			();
	VB.clear_and_free			();
	IB.clear_and_free			();

	//*** Components
	xr_delete					(Details);
	xr_delete					(Wallmarks);
	xr_delete					(L_Glows);
	xr_delete					(L_DB);
	xr_delete					(L_Projector);
	xr_delete					(L_Shadows);

	//*** Shaders
	Shaders.clear_and_free		();

	//. dbg
#ifdef DEBUG
	// Device.Resources->_DumpMemoryUsage	();
	Device.Resources->DBG_VerifyGeoms	();
	Device.Resources->DBG_VerifyTextures();
#endif
	b_loaded					= FALSE;
}

#ifdef XR_PORT
// The level's vertices have a tangent and a binormal of 4 bytes each. The shaders of this renderer only read the last byte of either,
// a part of the texture coordinates. In memory both bytes share 4: 28 bytes a vertex instead of 32.
// before: position 0, normal 12, tangent 16, binormal 20, the rest 24; after: position 0, normal 12, 2 unused, the two bytes 18 and 19, the rest 20
static bool	vertices_lean		(D3DVERTEXELEMENT9* dcl)
{
	enum { full=32 };
	if (D3DXGetDeclVertexSize(dcl,0)!=full || getenv("XR_FULL_VERTICES"))	return false;
	int							tangent=-1, binormal=-1;
	const int					length = int(D3DXGetDeclLength(dcl));
	for (int i=0; i<length; i++)
	{
		if (dcl[i].Stream)		return false;
		if (dcl[i].Usage==D3DDECLUSAGE_TANGENT  && dcl[i].Offset==16 && dcl[i].Type==D3DDECLTYPE_D3DCOLOR)	tangent	= i;
		else if (dcl[i].Usage==D3DDECLUSAGE_BINORMAL && dcl[i].Offset==20 && dcl[i].Type==D3DDECLTYPE_D3DCOLOR)	binormal= i;
		else if (dcl[i].Offset>=16 && dcl[i].Offset<24)	return false;
	}
	if (tangent<0 || binormal<0)	return false;
	for (int i=0; i<length; i++)	if (dcl[i].Offset>=24)	dcl[i].Offset = WORD(dcl[i].Offset-4);
	dcl[tangent].Offset			= 15;	// its last byte is number 18
	dcl[binormal].Offset		= 16;	// and this one's 19
	return true;
}

static void	vertices_read		(CStreamReader* fs, BYTE* to, u32 count, bool lean, u32 size)
{
	if (!lean)	{ fs->r(to,count*size); return; }
	static BYTE					part[1024*32];
	while (count)
	{
		const u32				n = _min(count,u32(1024));
		fs->r					(part,n*32);
		for (const BYTE* from=part; from!=part+n*32; from+=32, to+=28)
		{
			CopyMemory			(to,from,16);
			to[16] = to[17]		= 0;
			to[18]				= from[19];
			to[19]				= from[23];
			CopyMemory			(to+20,from+24,8);
		}
		count					-= n;
	}
}
#endif

void CRender::LoadBuffers	(CStreamReader *base_fs)
{
	Device.Resources->Evict	();
#ifdef XR_PORT
	extern void	xr_gl_drain	();
	xr_gl_drain				();
#endif
	u32	dwUsage				= D3DUSAGE_WRITEONLY | (HW.Caps.geometry.bSoftware?D3DUSAGE_SOFTWAREPROCESSING:0);

	// Vertex buffers
	if (base_fs->find_chunk(fsL_VB))
	{
		// Use DX9-style declarators
		CStreamReader			*fs	= base_fs->open_chunk(fsL_VB);
		u32 count				= fs->r_u32();
		DCL.resize				(count);
		VB.resize				(count);
#ifdef XR_PORT
		// Parts of the level in one buffer are drawn without setting the vertices again, so all buffers of one format become one, or a few of
		// at most 20 MB. When no pieces of memory are that large (another level was there before), more and smaller ones are made.
		for (u32 most=20u<<20; ; most/=2)
		{
			struct joined		{ xr_vector<D3DVERTEXELEMENT9> format; u32 size, vertices; IDirect3DVertexBuffer9* buffer; };
			xr_vector<joined>	groups;
			xr_vector<u32>		group(count);
			VB_first.resize		(count);
			const int			begin = fs->tell();
			for (u32 i=0; i<count; i++)
			{
				D3DVERTEXELEMENT9	dcl[MAXD3DDECLLENGTH+1];
				fs->r			(dcl,sizeof(dcl));
				const u32		length = D3DXGetDeclLength(dcl)+1, in_file = D3DXGetDeclVertexSize(dcl,0);
				vertices_lean	(dcl);
				const u32		size = D3DXGetDeclVertexSize(dcl,0);
				fs->advance		(int(length*sizeof(D3DVERTEXELEMENT9))-int(sizeof(dcl)));
				const u32		vertices = fs->r_u32();
				fs->advance		(vertices*in_file);
				u32 g=0;
				while (g<groups.size() && (groups[g].format.size()!=length || memcmp(&groups[g].format[0],dcl,length*sizeof(D3DVERTEXELEMENT9)) || (groups[g].vertices+vertices)*size>most))	g++;
				if (g==groups.size())	{
					groups.push_back		(joined());
					groups[g].format.assign	(dcl,dcl+length);
					groups[g].size			= size;
					groups[g].vertices		= 0;
				}
				group[i]		= g;
				VB_first[i]		= groups[g].vertices;
				groups[g].vertices	+= vertices;
			}
			u32					made = 0;
			for (; made<groups.size(); made++)	{
				joined&			J = groups[made];
				Msg				("* [Loading VB] %d verts in one buffer, %d Kb",J.vertices,J.vertices*J.size/1024);
				J.buffer		= 0;
				if (FAILED(HW.pDevice->CreateVertexBuffer(J.vertices*J.size,dwUsage,0,D3DPOOL_MANAGED,&J.buffer,0)))	{ _RELEASE(J.buffer); break; }
			}
			if (made<groups.size())	{
				R_ASSERT2		(most>(2u<<20),"no memory for the level's vertices");
				for (u32 g=0; g<made; g++)	groups[g].buffer->Release();
				xr_gl_drain		();
				fs->seek		(begin);
				continue;
			}
			for (u32 i=0; i<count; i++)	{ VB[i] = groups[group[i]].buffer; VB[i]->AddRef(); }
			for (u32 g=0; g<groups.size(); g++)	groups[g].buffer->Release();
			fs->seek			(begin);
			break;
		}
#endif
		for (u32 i=0; i<count; i++)
		{
			// decl

//			D3DVERTEXELEMENT9	*dcl = (D3DVERTEXELEMENT9*) fs->pointer();
			u32					buffer_size = (MAXD3DDECLLENGTH+1)*sizeof(D3DVERTEXELEMENT9);
			D3DVERTEXELEMENT9	*dcl = (D3DVERTEXELEMENT9*)_alloca(buffer_size);
			fs->r				(dcl,buffer_size);
			fs->advance			(-(int)buffer_size);

			u32 dcl_len			= D3DXGetDeclLength		(dcl)+1;

			DCL[i].resize		(dcl_len);
			fs->r				(DCL[i].begin(),dcl_len*sizeof(D3DVERTEXELEMENT9));
			//.????????? remove T&B from DCL[]

			// count, size
			u32 vCount			= fs->r_u32	();
#ifdef XR_PORT
			const bool lean		= vertices_lean(&DCL[i][0]);
			dcl					= &DCL[i][0];
#endif
			u32 vSize			= D3DXGetDeclVertexSize	(dcl,0);
			Msg	("* [Loading VB] %d verts, %d Kb",vCount,(vCount*vSize)/1024);

#ifdef XR_PORT
			BYTE*	pData		= 0;
			R_CHK				(VB[i]->Lock(VB_first[i]*vSize,vCount*vSize,(void**)&pData,0));
			vertices_read		(fs,pData,vCount,lean,vSize);
			VB[i]->Unlock		();
#else
			// Create and fill
			BYTE*	pData		= 0;
			R_CHK				(HW.pDevice->CreateVertexBuffer(vCount*vSize,dwUsage,0,D3DPOOL_MANAGED,&VB[i],0));
			R_CHK				(VB[i]->Lock(0,0,(void**)&pData,0));
			fs->r				(pData,vCount*vSize);
//			CopyMemory			(pData,fs->pointer(),vCount*vSize);	//.???? copy while skip T&B
			VB[i]->Unlock		();

#endif
//			fs->advance			(vCount*vSize);
		}
		fs->close				();
	} else {
		FATAL					("DX7-style FVFs unsupported");
	}

	// Index buffers
	if (base_fs->find_chunk(fsL_IB))
	{
		CStreamReader			*fs	= base_fs->open_chunk(fsL_IB);
		u32 count				= fs->r_u32();
		IB.resize				(count);
		for (u32 i=0; i<count; i++)
		{
			u32 iCount		= fs->r_u32	();
			Msg("* [Loading IB] %d indices, %d Kb",iCount,(iCount*2)/1024);

			// Create and fill
			BYTE*	pData		= 0;
			R_CHK				(HW.pDevice->CreateIndexBuffer(iCount*2,dwUsage,D3DFMT_INDEX16,D3DPOOL_MANAGED,&IB[i],0));
			R_CHK				(IB[i]->Lock(0,0,(void**)&pData,0));
//			CopyMemory			(pData,fs->pointer(),iCount*2);
			fs->r				(pData,iCount*2);
			IB[i]->Unlock		();

//			fs->advance			(iCount*2);
		}
		fs->close				();
	}
}

#ifdef XR_PORT
#include "xr_stream.h"
void xr_stream_visual (IRender_Visual* V, BOOL of_level);	// r__stream.cpp
#endif
void CRender::LoadVisuals(IReader *fs)
{
	IReader*		chunk	= 0;
	u32				index	= 0;
	IRender_Visual*	V		= 0;
	ogf_header		H;

	while ((chunk=fs->open_chunk(index))!=0)
	{
		chunk->r_chunk_safe			(OGF_HEADER,&H,sizeof(H));
		V = Models->Instance_Create	(H.type);
		V->Load						(0,chunk,0);
		Visuals.push_back			(V);
#ifdef XR_PORT
		xr_stream_visual			(V,TRUE);
#endif

		chunk->close();
		index++;
	}
}

void CRender::LoadLights(IReader *fs)
{
	// lights
	L_DB->Load		(fs);

	// glows
	IReader			*chunk = fs->open_chunk(fsL_GLOWS);
	R_ASSERT		(chunk && "Can't find glows");
	L_Glows->Load	(chunk);
	chunk->close	();
}

struct b_portal
{
	u16				sector_front;
	u16				sector_back;
	svector<Fvector,6>	vertices;
};

void CRender::LoadSectors(IReader* fs)
{
	// allocate memory for portals
	u32 size = fs->find_chunk(fsL_PORTALS); 
	R_ASSERT(0==size%sizeof(b_portal));
	u32 count = size/sizeof(b_portal);
	Portals.resize	(count);
	for (u32 c=0; c<count; c++)
		Portals[c]	= xr_new<CPortal> ();

	// load sectors
	IReader* S = fs->open_chunk(fsL_SECTORS);
	for (u32 i=0; ; i++)
	{
		IReader* P = S->open_chunk(i);
		if (0==P) break;

		CSector* __S		= xr_new<CSector> ();
		__S->load			(*P);
		Sectors.push_back	(__S);

		P->close();
	}
	S->close();

	// load portals
	if (count) 
	{
		u32	i;
		CDB::Collector	CL;
		fs->find_chunk	(fsL_PORTALS);
		for (i=0; i<count; i++)
		{
			b_portal	P;
			fs->r		(&P,sizeof(P));
			CPortal*	__P	= (CPortal*)Portals[i];
			__P->Setup	(P.vertices.begin(),P.vertices.size(),
				(CSector*)getSector(P.sector_front),
				(CSector*)getSector(P.sector_back));
			for (u32 j=2; j<P.vertices.size(); j++)
				CL.add_face_packed_D	( P.vertices[0],P.vertices[j-1],P.vertices[j], u32(i) );
		}
		if (CL.getTS()<2)
		{
			Fvector		v1,v2,v3;
			v1.set		(-20000.f,-20000.f,-20000.f);
			v2.set		(-20001.f,-20001.f,-20001.f);
			v3.set		(-20002.f,-20002.f,-20002.f);
			CL.add_face_packed_D		( v1,v2,v3, 0 );
		}

		// build portal model
		rmPortals = xr_new	<CDB::MODEL> ();
		rmPortals->build	(CL.getV(),int(CL.getVS()),CL.getT(),int(CL.getTS()));
	} else {
		rmPortals = 0;
	}

	// debug
	//	for (int d=0; d<Sectors.size(); d++)
	//		Sectors[d]->DebugDump	();

	pLastSector = 0;
}

void CRender::LoadSWIs(CStreamReader* base_fs)
{
	// allocate memory for portals
	if (base_fs->find_chunk(fsL_SWIS)){
		CStreamReader		*fs = base_fs->open_chunk(fsL_SWIS);
		u32 item_count		= fs->r_u32();	

		xr_vector<FSlideWindowItem>::iterator it	= SWIs.begin();
		xr_vector<FSlideWindowItem>::iterator it_e	= SWIs.end();

		for(;it!=it_e;++it)
			xr_free( (*it).sw );

		SWIs.clear_not_free();

		SWIs.resize			(item_count);
		for (u32 c=0; c<item_count; c++){
			FSlideWindowItem& swi = SWIs[c];
			swi.reserved[0]	= fs->r_u32();	
			swi.reserved[1]	= fs->r_u32();	
			swi.reserved[2]	= fs->r_u32();	
			swi.reserved[3]	= fs->r_u32();	
			swi.count		= fs->r_u32();	
			VERIFY			(NULL==swi.sw);
			swi.sw			= xr_alloc<FSlideWindow> (swi.count);
			fs->r			(swi.sw,sizeof(FSlideWindow)*swi.count);
		}

		fs->close			();
	}
}
