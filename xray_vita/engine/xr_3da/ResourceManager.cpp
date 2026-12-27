// TextureManager.cpp: implementation of the CResourceManager class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#pragma hdrstop

#pragma warning(disable:4995)
#include <d3dx9.h>
#pragma warning(default:4995)

#include "ResourceManager.h"
#include "tss.h"
#include "blenders/Blender.h"
#include "blenders/Blender_Recorder.h"


void fix_texture_name(LPSTR fn)
{
	LPSTR _ext = strext(fn);
	if(  _ext					&&
	  (0==stricmp(_ext,".tga")	||
		0==stricmp(_ext,".dds")	||
		0==stricmp(_ext,".bmp")	||
		0==stricmp(_ext,".ogm")	) )
		*_ext = 0;
}
//--------------------------------------------------------------------------------------------------------------
template <class T>
BOOL	reclaim		(xr_vector<T*>& vec, const T* ptr)
{
	typename xr_vector<T*>::iterator it	= vec.begin	();
	typename xr_vector<T*>::iterator end	= vec.end	();
	for (; it!=end; it++)
		if (*it == ptr)	{ vec.erase	(it); return TRUE; }
		return FALSE;
}

//--------------------------------------------------------------------------------------------------------------
IBlender* CResourceManager::_GetBlender		(LPCSTR Name)
{
	R_ASSERT(Name && Name[0]);

	LPSTR N = LPSTR(Name);
	map_Blender::iterator I = m_blenders.find	(N);
#ifdef _EDITOR
	if (I==m_blenders.end())	return 0;
#else
	if (I==m_blenders.end())	{ Debug.fatal(DEBUG_INFO,"Shader '%s' not found in library.",Name); return 0; }
#endif
	else					return I->second;
}

IBlender* CResourceManager::_FindBlender		(LPCSTR Name)
{
	if (!(Name && Name[0])) return 0;

	LPSTR N = LPSTR(Name);
	map_Blender::iterator I = m_blenders.find	(N);
	if (I==m_blenders.end())	return 0;
	else						return I->second;
}

void	CResourceManager::ED_UpdateBlender	(LPCSTR Name, IBlender* data)
{
	LPSTR N = LPSTR(Name);
	map_Blender::iterator I = m_blenders.find	(N);
	if (I!=m_blenders.end())	{
		R_ASSERT	(data->getDescription().CLS == I->second->getDescription().CLS);
		xr_delete	(I->second);
		I->second	= data;
	} else {
		m_blenders.insert	(mk_pair(xr_strdup(Name),data));
	}
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////
void	CResourceManager::_ParseList(sh_list& dest, LPCSTR names)
{
	if (0==names) 		names 	= "$null";

	ZeroMemory			(&dest, sizeof(dest));
	char*	P			= (char*) names;
	svector<char,128>	N;

	while (*P)
	{
		if (*P == ',') {
			// flush
			N.push_back	(0);
			strlwr		(N.begin());

			fix_texture_name( N.begin() );
//. andy			if (strext(N.begin())) *strext(N.begin())=0;
			dest.push_back(N.begin());
			N.clear		();
		} else {
			N.push_back	(*P);
		}
		P++;
	}
	if (N.size())
	{
		// flush
		N.push_back	(0);
		strlwr		(N.begin());

		fix_texture_name( N.begin() );
//. andy		if (strext(N.begin())) *strext(N.begin())=0;
		dest.push_back(N.begin());
	}
}

ShaderElement* CResourceManager::_CreateElement			(ShaderElement& S)
{
	if (S.passes.empty())		return	0;

	// Search equal in shaders array
	for (u32 it=0; it<v_elements.size(); it++)
		if (S.equal(*(v_elements[it])))	return v_elements[it];

	// Create _new_ entry
	ShaderElement*	N		=	xr_new<ShaderElement>(S);
	N->dwFlags				|=	xr_resource_flagged::RF_REGISTERED;
	v_elements.push_back	(N);
	return N;
}

void CResourceManager::_DeleteElement(const ShaderElement* S)
{
	if (0==(S->dwFlags&xr_resource_flagged::RF_REGISTERED))	return;
	if (reclaim(v_elements,S))						return;
	Msg	("! ERROR: Failed to find compiled 'shader-element'");
}

Shader*	CResourceManager::_cpp_Create	(IBlender* B, LPCSTR s_shader, LPCSTR s_textures, LPCSTR s_constants, LPCSTR s_matrices)
{
	CBlender_Compile	C;
	Shader				S;

	//.
	// if (strstr(s_shader,"transparent"))	__asm int 3;

	// Access to template
	C.BT				= B;
	C.bEditor			= FALSE;
	C.bDetail			= FALSE;
#ifdef _EDITOR
	if (!C.BT)			{ ELog.Msg(mtError,"Can't find shader '%s'",s_shader); return 0; }
	C.bEditor			= TRUE;
#endif

	// Parse names
	_ParseList			(C.L_textures,	s_textures	);
	_ParseList			(C.L_constants,	s_constants	);
	_ParseList			(C.L_matrices,	s_matrices	);

	// Compile element	(LOD0 - HQ)
	{
		C.iElement			= 0;
		C.bDetail			= m_textures_description.GetDetailTexture(C.L_textures[0],C.detail_texture,C.detail_scaler);
//.		C.bDetail			= _GetDetailTexture(*C.L_textures[0],C.detail_texture,C.detail_scaler);
		ShaderElement		E;
		C._cpp_Compile		(&E);
		S.E[0]				= _CreateElement	(E);
	}

	// Compile element	(LOD1)
	{
		C.iElement			= 1;
//.		C.bDetail			= _GetDetailTexture(*C.L_textures[0],C.detail_texture,C.detail_scaler);
		C.bDetail			= m_textures_description.GetDetailTexture(C.L_textures[0],C.detail_texture,C.detail_scaler);
		ShaderElement		E;
		C._cpp_Compile		(&E);
		S.E[1]				= _CreateElement	(E);
	}

	// Compile element
	{
		C.iElement			= 2;
		C.bDetail			= FALSE;
		ShaderElement		E;
		C._cpp_Compile		(&E);
		S.E[2]				= _CreateElement	(E);
	}

	// Compile element
	{
		C.iElement			= 3;
		C.bDetail			= FALSE;
		ShaderElement		E;
		C._cpp_Compile		(&E);
		S.E[3]				= _CreateElement	(E);
	}

	// Compile element
	{
		C.iElement			= 4;
		C.bDetail			= TRUE;	//.$$$ HACK :)
		ShaderElement		E;
		C._cpp_Compile		(&E);
		S.E[4]				= _CreateElement	(E);
	}

	// Compile element
	{
		C.iElement			= 5;
		C.bDetail			= FALSE;
		ShaderElement		E;
		C._cpp_Compile		(&E);
		S.E[5]				= _CreateElement	(E);
	}

	// Search equal in shaders array
	for (u32 it=0; it<v_shaders.size(); it++)
		if (S.equal(v_shaders[it]))	return v_shaders[it];

	// Create _new_ entry
	Shader*		N			=	xr_new<Shader>(S);
	N->dwFlags				|=	xr_resource_flagged::RF_REGISTERED;
	v_shaders.push_back		(N);
	return N;
}

Shader*	CResourceManager::_cpp_Create	(LPCSTR s_shader, LPCSTR s_textures, LPCSTR s_constants, LPCSTR s_matrices)
{
#ifndef DEDICATED_SERVER
	return	_cpp_Create(_GetBlender(s_shader?s_shader:"null"),s_shader,s_textures,s_constants,s_matrices);
#else
	return NULL;
#endif
}

Shader*		CResourceManager::Create	(IBlender*	B,		LPCSTR s_shader,	LPCSTR s_textures,	LPCSTR s_constants, LPCSTR s_matrices)
{
#ifndef DEDICATED_SERVER
	return	_cpp_Create	(B,s_shader,s_textures,s_constants,s_matrices);
#else
	return NULL;
#endif
}

#ifdef XR_PORT
// The interface asks for the same few shaders again and again: a marker on the map, so every hit on the player, for five. Each was compiled in six kinds, compared
// with all that exist, and thrown away for the one that is there. As long as that one is there, it is given at once. Name|textures -> shader; Delete takes it out.
// "ui_shader_again 0": the old way, 2: both, and counts what differs.
static int			xr_ui_shaders = 1;
ENGINE_API int*		xr_ui_shaders_at()	{ return &xr_ui_shaders; }
static xr_map<xr_string,Shader*>	ui_shaders;
static Shader**		ui_shader		(LPCSTR s_shader, LPCSTR s_textures, LPCSTR s_constants, LPCSTR s_matrices)
{
	if (!xr_ui_shaders || !s_shader || !s_textures || s_constants || s_matrices || strncmp(s_shader,"hud\\",4))	return 0;
	return				&ui_shaders[xr_string(s_shader)+"|"+s_textures];
}
#endif
Shader*		CResourceManager::Create	(LPCSTR s_shader,	LPCSTR s_textures,	LPCSTR s_constants,	LPCSTR s_matrices)
{
#ifndef DEDICATED_SERVER
#ifdef XR_PORT
	if (Shader** kept = ui_shader(s_shader,s_textures,s_constants,s_matrices))	{
		if (*kept && xr_ui_shaders!=2)	return *kept;
		Shader*		had	= *kept;
		Shader*		S	= _lua_HasShader(s_shader)?_lua_Create(s_shader,s_textures):_cpp_Create(s_shader,s_textures,s_constants,s_matrices);
		if (had && had!=S)	Msg("! [ui shaders] %s %s: another one than before",s_shader,s_textures);
		ui_shaders[xr_string(s_shader)+"|"+s_textures]	= S;	// anew: creating may have deleted
		return			S;
	}
#endif
	#ifndef _EDITOR
		if	(_lua_HasShader(s_shader))		return	_lua_Create	(s_shader,s_textures);
		else								
	#endif
		return	_cpp_Create	(s_shader,s_textures,s_constants,s_matrices);
#else
	return NULL;
#endif
}

void CResourceManager::Delete(const Shader* S)
{
	if (0==(S->dwFlags&xr_resource_flagged::RF_REGISTERED))	return;
#ifdef XR_PORT
	for (xr_map<xr_string,Shader*>::iterator I=ui_shaders.begin(); I!=ui_shaders.end(); )
		if (I->second==S)	ui_shaders.erase(I++);	else	++I;
#endif
	if (reclaim(v_shaders,S))						return;
	Msg	("! ERROR: Failed to find complete shader");
}

#ifdef XR_PORT
// The PDA's maps of all levels, 16 MB, of which the game shows one. The others are loaded when the PDA first draws them (CTexture::apply_load)
// and freed when it closes.
bool	xr_map_picture						(LPCSTR name)
{
	return (0==strncmp(name,"map",3) && (name[3]=='\\' || name[3]=='/')) || strstr(name,"ui_global_map");
}
// "r_pin_ui": the pictures of buttons, wheels and all of the PDA's maps are loaded before the first level's geometry, so into video memory, and stay
// there over all levels. About 18 MB: app/game_main.cpp turns it on in GameOS, which has that much more. If memory gets short all the same, the maps go as without it
ENGINE_API int	xr_pin_ui						= 0;
unsigned	xr_gl_room						();				// d3d9_gl.cpp: bytes free
void		xr_gl_main_only					(bool on);		// d3d9_gl.cpp: video memory is for the level's textures
static bool	xr_pinned						(LPCSTR name)	{ return xr_pin_ui && (0==strncmp(name,"ui\\ui_vita_",11) || xr_map_picture(name)); }
void	CResourceManager::xr_pin			()
{
	static xr_vector<ref_texture>&	kept	= *xr_new<xr_vector<ref_texture> >();	// never freed: at the program's end the renderer goes first
#ifndef __vita__
	if (getenv("XR_PIN"))	xr_pin_ui = 1;		// tests
#endif
	if (!xr_pin_ui || !kept.empty() || !pGameIni)	return;
	CTimer			T;		T.Start();
	xr_vector<shared_str>	names;
	string_path		f;
	static const LPCSTR	own[]	= {"ui\\ui_vita_buttons","ui\\ui_vita_wheel","ui\\ui_vita_items"};
	for (int i=0; i<3; i++)	names.push_back(own[i]);
	if (pGameIni->line_exist("global_map","texture"))	names.push_back(pGameIni->r_string("global_map","texture"));
	if (pGameIni->section_exist("level_maps_single"))
	{
		CInifile::Sect&	S		= pGameIni->r_section("level_maps_single");
		for (CInifile::SectCIt I=S.Data.begin(); I!=S.Data.end(); ++I)
		{
			string256	name;	strcpy_s(name,*I->first);	strlwr(name);		// "L01_Escape", whose section is in small letters
			if (pGameIni->section_exist(name) && pGameIni->line_exist(name,"texture"))	names.push_back(pGameIni->r_string(name,"texture"));
		}
	}
	const unsigned	before	= xr_gl_room();
	u32				bytes	= 0;
	xr_gl_main_only	(true);
	for (u32 i=0; i<names.size(); i++)
	{
		if (!FS.exist(f,"$game_textures$",*names[i],".dds"))	{ Msg("! [pin] no such picture: %s",*names[i]); continue; }
		ref_texture	R;		R.create(*names[i]);
		if (!R->flags.bLoaded)	R->Load();
		bytes				+= R->flags.MemoryUsage;
		if (strstr(Core.Params,"-tester"))	Msg("*   %s, %u KB",*names[i],R->flags.MemoryUsage>>10);
		kept.push_back		(R);
	}
	xr_gl_main_only	(false);
	Msg			("* [pin] %u pictures of buttons and the PDA's maps stay in memory: %.1f MB, %u KB taken, %.0f ms",u32(kept.size()),float(bytes)/1048576.f,(before-xr_gl_room())>>10,T.GetElapsed_sec()*1000.f);
}
// Before another level: pictures of the interface and the like are all over the memory, and the new level's geometry needs large pieces.
// What is still needed loads again behind it, in DeferredUpload, or when the loading screen draws it.
void	CResourceManager::xr_unload_files	()
{
	for (map_TextureIt t=m_textures.begin(); t!=m_textures.end(); t++)
		if (t->second->flags.bLoaded && !t->second->flags.bUser && t->first[0]!='$' && !xr_pinned(t->first))	t->second->Unload();
}
void	CResourceManager::xr_free_maps		(LPCSTR keep)
{
	if (xr_pin_ui && xr_gl_room()>(16u<<20))	return;
	for (map_TextureIt t=m_textures.begin(); t!=m_textures.end(); t++)
		if (t->second->flags.bLoaded && xr_map_picture(t->first) && stricmp(t->first,keep))	t->second->Unload();
}
void	xr_free_maps						(LPCSTR keep)	{ Device.Resources->xr_free_maps(keep); }
#endif
void	CResourceManager::DeferredUpload	()
{
	if (!Device.b_is_Ready)				return;
	for (map_TextureIt t=m_textures.begin(); t!=m_textures.end(); t++)
	{
#ifdef XR_PORT
		if (xr_map_picture(t->first))	continue;
#endif
		t->second->Load();
	}
#ifdef XR_PORT
	extern void		xr_gl_loaded();	// d3d9_gl.cpp
	xr_gl_loaded	();
#endif
}
/*
void	CResourceManager::DeferredUnload	()
{
	if (!Device.b_is_Ready)				return;
	for (map_TextureIt t=m_textures.begin(); t!=m_textures.end(); t++)
		t->second->Unload();
}
*/
#ifdef _EDITOR
void	CResourceManager::ED_UpdateTextures(AStringVec* names)
{
	// 1. Unload
	if (names){
		for (u32 nid=0; nid<names->size(); nid++)
		{
			map_TextureIt I = m_textures.find	((*names)[nid].c_str());
			if (I!=m_textures.end())	I->second->Unload();
		}
	}else{
		for (map_TextureIt t=m_textures.begin(); t!=m_textures.end(); t++)
			t->second->Unload();
	}

	// 2. Load
	// DeferredUpload	();
}
#endif

void	CResourceManager::_GetMemoryUsage(u32& m_base, u32& c_base, u32& m_lmaps, u32& c_lmaps)
{
	m_base=c_base=m_lmaps=c_lmaps=0;

	map_Texture::iterator I = m_textures.begin	();
	map_Texture::iterator E = m_textures.end	();
	for (; I!=E; I++)
	{
		u32 m = I->second->flags.MemoryUsage;
		if (strstr(I->first,"lmap"))
		{
			c_lmaps	++;
			m_lmaps	+= m;
		} else {
			c_base	++;
			m_base	+= m;
		}
	}
}
void	CResourceManager::_DumpMemoryUsage		()
{
	xr_multimap<u32,std::pair<u32,shared_str> >		mtex	;

	// sort
	{
		map_Texture::iterator I = m_textures.begin	();
		map_Texture::iterator E = m_textures.end	();
		for (; I!=E; I++)
		{
			u32			m = I->second->flags.MemoryUsage;
			shared_str	n = I->second->cName;
			mtex.insert (mk_pair(m,mk_pair(I->second->dwReference,n) ));
		}
	}

	// dump
	{
		xr_multimap<u32,std::pair<u32,shared_str> >::iterator I = mtex.begin	();
		xr_multimap<u32,std::pair<u32,shared_str> >::iterator E = mtex.end		();
		for (; I!=E; I++)
			Msg			("* %4.1f : [%4d] %s",float(I->first)/1024.f, I->second.first, I->second.second.c_str());
	}
}

#if defined(XR_PORT) && !defined(__vita__)
extern void	xr_gl_pass(IDirect3DVertexShader9* vs, IDirect3DPixelShader9* ps, const IDirect3DStateBlock9* state, const char* about);	// d3d9_gl.cpp
void	CResourceManager::xr_dump_passes()
{
	for (u32 i=0; i<v_shaders.size(); i++)
		for (u32 e=0; e<6; e++)	{
			ShaderElement*	E	= v_shaders[i]->E[e]._get();
			if (!E)			continue;
			for (u32 p=0; p<E->passes.size(); p++)	{
				SPass*		P	= E->passes[p]._get();
				const char*	T	= P->T._get() && !P->T->empty() && P->T->front().second._get() ? P->T->front().second->cName.c_str() : "";
				string512	about;
				sprintf_s	(about,"kind %d, pass %d, %s, %s, %s",e,p,P->vs._get()?P->vs->cName.c_str():"",P->ps._get()?P->ps->cName.c_str():"",T);
				xr_gl_pass	(P->vs._get()?P->vs->vs:0,P->ps._get()?P->ps->ps:0,P->state->state,about);
			}
		}
}
#endif

void	CResourceManager::Evict()
{
	CHK_DX	(HW.pDevice->EvictManagedResources());
}
/*
BOOL	CResourceManager::_GetDetailTexture(LPCSTR Name,LPCSTR& T, R_constant_setup* &CS)
{
	LPSTR N = LPSTR(Name);
	map_TD::iterator I = m_td.find	(N);
	if (I!=m_td.end())
	{
		T	= I->second.T;
		CS	= I->second.cs;
		return TRUE;
	} else {
		return FALSE;
	}
}*/
