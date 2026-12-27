// DetailManager.cpp: implementation of the CDetailManager class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#pragma hdrstop

#include "DetailManager.h"
#include "cl_intersect.h"

#ifdef _EDITOR
#	include "ESceneClassList.h"
#	include "Scene.h"
#	include "SceneObject.h"
#	include "IGame_Persistent.h"
#	include "Environment.h"
#else
#	include "../IGame_Persistent.h"
#	include "../Environment.h"
#endif

const float dbgOffset			= 0.f;
const int	dbgItems			= 128;

//--------------------------------------------------- Decompression
static int magic4x4[4][4] =
{
 	{ 0, 14,  3, 13},
	{11,  5,  8,  6},
	{12,  2, 15,  1},
	{ 7,  9,  4, 10}
};

void bwdithermap	(int levels, int magic[16][16])
{
	/* Get size of each step */
    float N = 255.0f / (levels - 1);

	/*
	* Expand 4x4 dither pattern to 16x16.  4x4 leaves obvious patterning,
	* and doesn't give us full intensity range (only 17 sublevels).
	*
	* magicfact is (N - 1)/16 so that we get numbers in the matrix from 0 to
	* N - 1: mod N gives numbers in 0 to N - 1, don't ever want all
	* pixels incremented to the next level (this is reserved for the
	* pixel value with mod N == 0 at the next level).
	*/

    float	magicfact = (N - 1) / 16;
    for ( int i = 0; i < 4; i++ )
		for ( int j = 0; j < 4; j++ )
			for ( int k = 0; k < 4; k++ )
				for ( int l = 0; l < 4; l++ )
					magic[4*k+i][4*l+j] =
					(int)(0.5 + magic4x4[i][j] * magicfact +
					(magic4x4[k][l] / 16.) * magicfact);
}
//--------------------------------------------------- Decompression

void CDetailManager::SSwingValue::lerp(const SSwingValue& A, const SSwingValue& B, float f)
{
	float fi	= 1.f-f;
	amp1		= fi*A.amp1  + f*B.amp1;
	amp2		= fi*A.amp2  + f*B.amp2;
	rot1		= fi*A.rot1  + f*B.rot1;
	rot2		= fi*A.rot2  + f*B.rot2;
	speed		= fi*A.speed + f*B.speed;
}
//---------------------------------------------------

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

CDetailManager::CDetailManager	()
#ifdef XR_PORT
	: m_beside("grass")
#endif
{
#ifdef XR_PORT
	m_frame_calc	= 0;
	m_frame_rendered= 0;
	m_ready_frame	= 0;
#endif
	dtFS 		= 0;
	dtSlots		= 0;
	soft_Geom	= 0;
	hw_Geom		= 0;
	hw_BatchSize= 0;
	hw_VB		= 0;
	hw_IB		= 0;
}

CDetailManager::~CDetailManager	()
{
#ifdef XR_PORT
	MT_STOP		();
#endif

}
/*
*/
#ifndef _EDITOR

/*
void dump	(CDetailManager::vis_list& lst)
{
	for (int i=0; i<lst.size(); i++)
	{
		Msg("%8x / %8x / %8x",	lst[i]._M_start, lst[i]._M_finish, lst[i]._M_end_of_storage._M_data);
	}
}
*/
#ifdef XR_PORT
#include "../../xrCore/stream_reader.h"
// Numbers values: the same value gets the same number
template <class T>
struct xr_numbers	{
	xr_vector<T>&	values;
	xr_vector<u32>	table;		// 1 + the number, 0: free
	xr_numbers		(xr_vector<T>& v) : values(v), table(1<<12,0)	{}
	static u32	hash		(const T& t)
	{
		u32				h=2166136261u;
		for (u32 i=0; i<sizeof(T)/4; i++)	h=(h^((const u32*)&t)[i])*16777619u, h^=h>>15;
		return h;
	}
	u32&		place		(const T& t)
	{
		u32				i=hash(t)&(table.size()-1);
		while (table[i] && memcmp(&values[table[i]-1],&t,sizeof(T)))	i=(i+1)&(table.size()-1);
		return			table[i];
	}
	u32			number		(const T& t)
	{
		if (values.size()*2>=table.size())	{
			table.assign	(table.size()*4,0);
			for (u32 i=0; i<values.size(); i++)	place(values[i])=i+1;
		}
		u32&			p=place(t);
		if (!p)			values.push_back(t), p=values.size();
		return p-1;
	}
};
bool CDetailManager::xr_load_slots	(LPCSTR file)
{
#ifndef __vita__
	if (getenv("XR_FULL_SLOTS"))	return false;	// for comparisons
#endif
	CStreamReader*		S	= FS.rs_open_window(0,file,256*1024);
	if (!S)				return false;
	BOOL				packed[3]={TRUE,TRUE,TRUE};
	const u32			head=S->find_chunk(0,&packed[0]);
	if (head!=sizeof(dtH) || packed[0])	{ S->close(); return false; }
	S->r				(&dtH,sizeof(dtH));
	R_ASSERT			(dtH.version == DETAIL_VERSION);
	const u32			n=dtH.size_x*dtH.size_z, size=S->find_chunk(2,&packed[2]);
	bool				good=!packed[2] && size==n*sizeof(DetailSlot) && n;
	if (good)	{
		xr_first.resize			(n);
		xr_second.resize		(n);
		xr_density.resize		(n);
		xr_density_high.resize	(n);
		xr_numbers<u32>			seconds		(xr_seconds);
		xr_numbers<XrDensity>	densities	(xr_densities);
		xr_vector<u32>			row(dtH.size_x*4);
		for (u32 z=0, i=0; z<dtH.size_z; z++)	{
			S->r				(&row[0],row.size()*4);
			for (u32 x=0; x<dtH.size_x; x++, i++)	{
				const u32*		s=&row[x*4];
				const XrDensity	d={s[2],s[3]};
				const u32		k=densities.number(d), c=seconds.number(s[1]);
				xr_first[i]		= s[0];
				xr_second[i]	= u16(c);
				xr_density[i]	= u16(k);
				xr_density_high[i]	= u8(k>>16);
			}
		}
		good			= xr_seconds.size()<=0x10000 && xr_densities.size()<=0x1000000;
	}
	const u32			models=good ? S->find_chunk(1,&packed[1]) : 0;
	if (!models || packed[1])	good=false;
	if (good)	{
		xr_vector<u8>	data(models);
		S->r			(&data[0],models);
		IReader			all(&data[0],int(models));
		for (u32 m_id=0; m_id<dtH.object_count; m_id++)	{
			CDetail*	dt	= xr_new<CDetail> ();
			IReader*	M	= all.open_chunk(m_id);
			dt->Load		(M);
			objects.push_back(dt);
			M->close		();
		}
		Msg				("* grass: %d slots in %d KB instead of %d",n,(n*9+xr_seconds.size()*4+xr_densities.size()*8)/1024,n*sizeof(DetailSlot)/1024);
	} else	xr_first.clear();
	S->close			();
#ifndef __vita__
	if (good && getenv("XR_CHECK_SLOTS"))	{		// every slot against the file
		IReader*		F=FS.r_open(file); IReader* s=F->open_chunk(2);
		const u8*		p=(const u8*)s->pointer(); u32 bad=0;
		for (int z=0; z<int(dtH.size_z); z++)	for (int x=0; x<int(dtH.size_x); x++, p+=sizeof(DetailSlot))	{
			const DetailSlot	q=QueryDB(x-dtH.offs_x,z-dtH.offs_z);
			if (memcmp(&q,p,sizeof(q)))	bad++;
		}
		Msg				("* grass check: %d slots differ",bad);
		s->close(); FS.r_close(F);
	}
#endif
	return				good;
}
#endif
void CDetailManager::Load		()
{
	// Open file stream
	if (!FS.exist("$level$","level.details"))
	{
		dtFS	= NULL;
		return;
	}

	string_path			fn;
	FS.update_path		(fn,"$level$","level.details");
#ifdef XR_PORT
	const bool	pieces	= xr_load_slots(fn);
	if (pieces)	dtFS	= xr_new<IReader>(&dtH,int(sizeof(dtH)));	// only says that there is grass
	else	{
#endif
	dtFS				= FS.r_open(fn);

	// Header
	dtFS->r_chunk_safe	(0,&dtH,sizeof(dtH));
	R_ASSERT			(dtH.version == DETAIL_VERSION);
	u32 m_count			= dtH.object_count;

	// Models
	IReader* m_fs		= dtFS->open_chunk(1);
	for (u32 m_id = 0; m_id < m_count; m_id++)
	{
		CDetail*		dt	= xr_new<CDetail> ();
		IReader* S			= m_fs->open_chunk(m_id);
		dt->Load			(S);
		objects.push_back	(dt);
		S->close			();
	}
	m_fs->close		();

	// Get pointer to database (slots)
	IReader* m_slots	= dtFS->open_chunk(2);
	dtSlots				= (DetailSlot*)m_slots->pointer();
	m_slots->close		();
#ifdef XR_PORT
	}
#endif

	// Initialize 'vis' and 'cache'
	for (u32 i=0; i<3; ++i)	m_visibles[i].resize(objects.size());
	cache_Initialize	();

	// Make dither matrix
	bwdithermap		(2,dither);

	// Hardware specific optimizations
	if (UseVS())	hw_Load		();
	else			soft_Load	();

	// swing desc
	// normal
	swing_desc[0].amp1	= pSettings->r_float("details","swing_normal_amp1");
	swing_desc[0].amp2	= pSettings->r_float("details","swing_normal_amp2");
	swing_desc[0].rot1	= pSettings->r_float("details","swing_normal_rot1");
	swing_desc[0].rot2	= pSettings->r_float("details","swing_normal_rot2");
	swing_desc[0].speed	= pSettings->r_float("details","swing_normal_speed");
	// fast
	swing_desc[1].amp1	= pSettings->r_float("details","swing_fast_amp1");
	swing_desc[1].amp2	= pSettings->r_float("details","swing_fast_amp2");
	swing_desc[1].rot1	= pSettings->r_float("details","swing_fast_rot1");
	swing_desc[1].rot2	= pSettings->r_float("details","swing_fast_rot2");
	swing_desc[1].speed	= pSettings->r_float("details","swing_fast_speed");
}
#endif
void CDetailManager::Unload		()
{
#ifdef XR_PORT
	MT_STOP			();
#endif
	if (UseVS())	hw_Unload	();
	else			soft_Unload	();

	for (DetailIt it=objects.begin(); it!=objects.end(); it++){
		(*it)->Unload();
		xr_delete		(*it);
    }
	objects.clear		();
	m_visibles[0].clear	();
	m_visibles[1].clear	();
	m_visibles[2].clear	();
#ifdef XR_PORT
	if (!xr_first.empty())	{
		xr_delete		(dtFS);
		xr_vector<u32>().swap		(xr_first);
		xr_vector<u16>().swap		(xr_second);
		xr_vector<u16>().swap		(xr_density);
		xr_vector<u8>().swap		(xr_density_high);
		xr_vector<u32>().swap		(xr_seconds);
		xr_vector<XrDensity>().swap	(xr_densities);
		return;
	}
#endif
	FS.r_close			(dtFS);
}

extern ECORE_API float r_ssaDISCARD;

void CDetailManager::UpdateVisibleM()
{
#ifdef XR_PORT
	Fvector		EYE				= m_eye;
#else
	Fvector		EYE				= Device.vCameraPosition;
#endif
	
	CFrustum	View;
#ifdef XR_PORT
	View.CreateFromMatrix		(m_full, FRUSTUM_P_LRTB + FRUSTUM_P_FAR);
#else
	View.CreateFromMatrix		(Device.mFullTransform, FRUSTUM_P_LRTB + FRUSTUM_P_FAR);
#endif

	float fade_limit			= dm_fade;	fade_limit=fade_limit*fade_limit;
	float fade_start			= 1.f;		fade_start=fade_start*fade_start;
	float fade_range			= fade_limit-fade_start;
	float		r_ssaCHEAP		= 16*r_ssaDISCARD;

	// Initialize 'vis' and 'cache'
	// Collect objects for rendering
	Device.Statistic->RenderDUMP_DT_VIS.Begin	();
	for (int _mz=0; _mz<dm_cache1_line; _mz++){
		for (int _mx=0; _mx<dm_cache1_line; _mx++){
			CacheSlot1& MS		= cache_level1[_mz][_mx];
			if (MS.empty)		continue;
			u32 mask			= 0xff;
			u32 res				= View.testSAABB		(MS.vis.sphere.P,MS.vis.sphere.R,MS.vis.box.data(),mask);
			if (fcvNone==res)						 	continue;	// invisible-view frustum
			// test slots
			for (int _i=0; _i<dm_cache1_count*dm_cache1_count; _i++){
				Slot*	PS		= *MS.slots[_i];
				Slot& 	S 		= *PS;

				// if slot empty - continue
				if (S.empty)	continue;

				// if upper test = fcvPartial - test inner slots
				if (fcvPartial==res){
					u32 _mask	= mask;
					u32 _res	= View.testSAABB			(S.vis.sphere.P,S.vis.sphere.R,S.vis.box.data(),_mask);
					if (fcvNone==_res)						continue;	// invisible-view frustum
				}
#ifndef _EDITOR
#ifdef XR_PORT
				if (!RImplementation.HOM.visible(S.vis,m_random))	continue;
#else
				if (!RImplementation.HOM.visible(S.vis))	continue;	// invisible-occlusion
#endif
#endif
				// Add to visibility structures
				if (Device.dwFrame>S.frame){
					// Calc fade factor	(per slot)
					float	dist_sq		= EYE.distance_to_sqr	(S.vis.sphere.P);
					if		(dist_sq>fade_limit)				continue;
					float	alpha		= (dist_sq<fade_start)?0.f:(dist_sq-fade_start)/fade_range;
					float	alpha_i		= 1.f - alpha;
					float	dist_sq_rcp	= 1.f / dist_sq;

#ifdef XR_PORT
					S.frame			= Device.dwFrame+m_random.randI(15,30);
#else
					S.frame			= Device.dwFrame+Random.randI(15,30);
#endif
					for (int sp_id=0; sp_id<dm_obj_in_slot; sp_id++){
						SlotPart&			sp	= S.G		[sp_id];
						if (sp.id==DetailSlot::ID_Empty)	continue;

						sp.r_items[0].clear_not_free();
						sp.r_items[1].clear_not_free();
						sp.r_items[2].clear_not_free();

						float				R		= objects	[sp.id]->bv_sphere.R;
						float				Rq_drcp	= R*R*dist_sq_rcp;	// reordered expression for 'ssa' calc

						SlotItem			**siIT=&(*sp.items.begin()), **siEND=&(*sp.items.end());
						for (; siIT!=siEND; siIT++){
							SlotItem& Item			= *(*siIT);
							float   scale			= Item.scale_calculated	= Item.scale*alpha_i;
							float	ssa				= scale*scale*Rq_drcp;
							if (ssa < r_ssaDISCARD) continue;
							u32		vis_id			= 0;
							if (ssa > r_ssaCHEAP)	vis_id = Item.vis_ID;
							
							sp.r_items[vis_id].push_back	(*siIT);

//2							visible[vis_id][sp.id].push_back(&Item);
						}
					}
				}
				for (int sp_id=0; sp_id<dm_obj_in_slot; sp_id++){
					SlotPart&			sp	= S.G		[sp_id];
					if (sp.id==DetailSlot::ID_Empty)	continue;
					if (!sp.r_items[0].empty()) m_visibles[0][sp.id].push_back(&sp.r_items[0]);
					if (!sp.r_items[1].empty()) m_visibles[1][sp.id].push_back(&sp.r_items[1]);
					if (!sp.r_items[2].empty()) m_visibles[2][sp.id].push_back(&sp.r_items[2]);
				}
			}
		}
	}
	Device.Statistic->RenderDUMP_DT_VIS.End	();
}

void CDetailManager::Render	()
{
#ifndef _EDITOR
	if (0==dtFS)						return;
	if (!psDeviceFlags.is(rsDetails))	return;
#endif

	// MT
	MT_SYNC					();

	Device.Statistic->RenderDUMP_DT_Render.Begin	();

	float factor			= g_pGamePersistent->Environment().wind_strength_factor;
	swing_current.lerp		(swing_desc[0],swing_desc[1],factor);

	RCache.set_CullMode		(CULL_NONE);
	RCache.set_xform_world	(Fidentity);
	if (UseVS())			hw_Render	();
	else					soft_Render	();
	RCache.set_CullMode		(CULL_CCW);
	Device.Statistic->RenderDUMP_DT_Render.End	();
	m_frame_rendered		= Device.dwFrame;
}

#ifdef XR_PORT
static void		xr_grass		(void* p)	{ ((CDetailManager*)p)->MT_CALC(); }
void			CDetailManager::MT_START	()
{
	MT_STOP						();
	if (0==dtFS || !psDeviceFlags.is(rsDetails))	return;
	m_eye						= Device.vCameraPosition;
	m_full						= Device.mFullTransform;
	xr_beside_go				(m_beside,xr_grass,this);
}
// The shader's values of each tuft are gathered from all over the memory: here rather than while drawing
void			CDetailManager::MakeReady	()
{
	CEnvDescriptor&	desc		= g_pGamePersistent->Environment().CurrentEnv;
	Fvector			c_sun,c_ambient,c_hemi;
	c_sun.set					(desc.sun_color.x,	desc.sun_color.y,	desc.sun_color.z);	c_sun.mul(.5f);
	c_ambient.set				(desc.ambient.x,	desc.ambient.y,		desc.ambient.z);
	c_hemi.set					(desc.hemi_color.x, desc.hemi_color.y,	desc.hemi_color.z);
	u32				all			= 0;
	for (u32 v=0; v<3; v++)
		for (u32 O=0; O<objects.size(); O++)	{
			ready_part&	P		= m_ready_parts[v][O];
			P.at				= all;
			P.count				= 0;
			for (u32 k=0; k<m_visibles[v][O].size(); k++)	P.count += m_visibles[v][O][k]->size();
			all					+= P.count;
		}
	if (m_ready.size()<all*4)	m_ready.resize(all*4+1024);
	for (u32 v=0; v<3; v++)
		for (u32 O=0; O<objects.size(); O++)	{
			Fvector4*	to		= m_ready.empty() ? 0 : &m_ready[0]+m_ready_parts[v][O].at*4;
			xr_vector<SlotItemVec*>&	vis	= m_visibles[v][O];
			for (u32 k=0; k<vis.size(); k++)	{
				SlotItemVec&	items	= *vis[k];
				for (u32 i=0; i<items.size(); i++, to+=4)	{
					if (i+4<items.size())	{ __builtin_prefetch(items[i+4]); __builtin_prefetch((char*)items[i+4]+64); }
					const SlotItem&	I	= *items[i];
					const float		s	= I.scale_calculated;
					const Fmatrix&	M	= I.mRotY;
					to[0].set			(M._11*s,	M._21*s,	M._31*s,	M._41	);
					to[1].set			(M._12*s,	M._22*s,	M._32*s,	M._42	);
					to[2].set			(M._13*s,	M._23*s,	M._33*s,	M._43	);
					Fvector			C;
					C.set				(c_ambient);
					C.mad				(c_hemi,I.c_hemi);
					C.mad				(c_sun,	I.c_sun);
					to[3].set			(C.x,		C.y,		C.z,		1.f		);
				}
			}
		}
	m_ready_frame				= Device.dwFrame;
}
#endif
void __stdcall	CDetailManager::MT_CALC		()
{
#ifndef _EDITOR
	if (0==RImplementation.Details)		return;	// possibly deleted
	if (0==dtFS)						return;
	if (!psDeviceFlags.is(rsDetails))	return;
#endif    

	MT.Enter					();
	if (m_frame_calc!=Device.dwFrame)	
		if ((m_frame_rendered+1)==Device.dwFrame) //already rendered
		{
#ifdef XR_PORT
			Fvector		EYE				= m_eye;
#else
			Fvector		EYE				= Device.vCameraPosition;
#endif
			int s_x	= iFloor			(EYE.x/dm_slot_size+.5f);
			int s_z	= iFloor			(EYE.z/dm_slot_size+.5f);

			Device.Statistic->RenderDUMP_DT_Cache.Begin	();
			cache_Update				(s_x,s_z,EYE,dm_max_decompress);
			Device.Statistic->RenderDUMP_DT_Cache.End	();

			UpdateVisibleM				();
#ifdef XR_PORT
			MakeReady					();
#endif
			m_frame_calc				= Device.dwFrame;
		}
	MT.Leave					        ();
}
