// LightShadows.cpp: implementation of the CLightShadows class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "LightShadows.h"
#include "../xrRender/LightTrack.h"
#include "../xr_object.h"
#include "../FBasicVisual.h"
#include "../CustomHUD.h"
 
const	float		S_distance		= 48;
const	float		S_distance2		= S_distance*S_distance;
const	float		S_ideal_size	= 4.f;		// ideal size for the object
const	float		S_fade			= 4.5;
const	float		S_fade2			= S_fade*S_fade;

const	float		S_level			= .05f;		// clip by energy level
const	int			S_size			= 85;
const	int			S_rt_size		= 512;
const	int			batch_size		= 256;
const	float		S_tess			= .5f;
const	int 		S_ambient		= 32;
const	int 		S_clip			= 256-8;
const	D3DFORMAT	S_rtf			= D3DFMT_A8R8G8B8;
const	float		S_blur_kernel	= 0.75f;

const	u32			cache_old		= 30*1000;	// 30 secs

#ifdef XR_PORT
#include "../../../platform/include/xr_draw_core.h"
// Shadows do not pop in: a growing share of their pixels is drawn, see D3DRS_DITHERENABLE in d3d9_gl.cpp
const	float		S_near			= .7f;		// of the largest distance: from here on the shadow is whole
const	float		S_appear		= .3f;		// seconds
const	u32			S_away			= 150;		// ms not drawn: it appears anew
const	DWORD		S_dither		= 2;
int					xr_shadow_keep	= 4;		// "r1_shadow_keep": a shadow's picture is used for up to so many frames, by distance; 0: drawn each frame, in full detail
u32					xr_shadow_asked, xr_shadow_drawn, xr_shadow_unseen, xr_shadow_tris;
u64					xr_shadow_helped;		// ticks
int					xr_shadow_late	= 1;	// "r1_shadow_late": the drawing core waits for the ground, not the main thread
int					xr_shadow_share	= 0;	// "r1_shadow_share": the main thread helps to cut the ground if it comes too early
void	xr_shadows_show	(float frames)			// "profile", see Stats.cpp
{
	Msg	("* [shadows] a frame: %.1f shadows, %.1f of their pictures drawn, %.1f out of sight, %.0f triangles to receive them",xr_shadow_asked/frames,xr_shadow_drawn/frames,xr_shadow_unseen/frames,xr_shadow_tris/frames);
	Msg	("* [shadows] the main thread helped to cut the ground for %.2f ms a frame",float(double(xr_shadow_helped)*1000./double(CPU::qpc_freq)/frames));
	xr_shadow_helped	= 0;
	xr_shadow_asked = xr_shadow_drawn = xr_shadow_unseen = xr_shadow_tris = 0;
	if (RImplementation.L_Dynamic)	RImplementation.L_Dynamic->show(frames);
	CLightShadows*	LS	= RImplementation.L_Shadows;
	xr_beside*	all[]	= { RImplementation.Details?&RImplementation.Details->m_beside:0, LS?&LS->grounds[0].beside:0, LS?&LS->grounds[1].beside:0 };
	for (u32 k=0; k<3; k++)	if (all[k])	{
		xr_beside&	b	= *all[k];
		Msg	("* [beside] %s: %.2f ms a frame, %.0f%% of the times on another core, the main thread waited %.2f ms",b.name,b.us/frames*.001f,100.f*b.helped/_max(b.times,1u),b.waited/frames*.001f);
		b.times = b.helped = b.us = b.waited = 0;
	}
}
#endif

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

CLightShadows::CLightShadows()
{
	current	= 0;
	RT		= 0;
#ifdef XR_PORT
	cleared	= 0;
	ground_now	= 0;
	cut_stage	= cut_next = cut_done = 0;
	pictures.resize			((S_rt_size/S_size)*(S_rt_size/S_size));
#endif

	LPCSTR	RTname			= "$user$shadow";
	LPCSTR	RTtemp			= "$user$temp";
	string128 RTname2;		strconcat(sizeof(RTname2),RTname2,RTname,",",RTname);
	string128 RTtemp2;		strconcat(sizeof(RTtemp2),RTtemp2,RTtemp,",",RTtemp);

	// 
	RT.create				(RTname,S_rt_size,S_rt_size,S_rtf);
	RT_temp.create			(RTtemp,S_rt_size,S_rt_size,S_rtf);
	sh_World.create			("effects\\shadow_world",	RTname);
	geom_World.create		(FVF::F_LIT,	RCache.Vertex.Buffer(), NULL);
	sh_BlurTR.create		("blur4",		RTtemp2);
	sh_BlurRT.create		("blur4",		RTname2);
	geom_Blur.create		(FVF::F_TL4uv,	RCache.Vertex.Buffer(), RCache.QuadIB);

	// Debug
	sh_Screen.create		("effects\\screen_set",RTname);
	geom_Screen.create		(FVF::F_TL,		RCache.Vertex.Buffer(), RCache.QuadIB);
}

CLightShadows::~CLightShadows()
{
#ifdef XR_PORT
	settle					();
	if (xr_draw_queued)		xr_draw_drain();
#endif
	// Debug
	sh_Screen.destroy		();
	geom_Screen.destroy		();

	geom_Blur.destroy		();
	geom_World.destroy		();

	sh_BlurRT.destroy		();
	sh_BlurTR.destroy		();
	sh_World.destroy		();
	RT_temp.destroy			();
	RT.destroy				();

	// casters
	for (u32 it=0; it<casters_pool.size(); it++)
		xr_delete(casters_pool[it]);
	casters_pool.clear		();

	// cache
	for (u32 it=0; it<cache.size(); it++)
		xr_free	(cache[it].tris);
	cache.clear				();
}

void CLightShadows::set_object	(IRenderable* O)
{
	if (0==O)	current		= 0;
	else 
	{
		if (!O->renderable_ShadowGenerate()	|| RImplementation.val_bHUD || ((CROS_impl*)O->renderable_ROS())->shadow_gen_frame==Device.dwFrame)
		{
			current		= 0;
			return;
		}

		Fvector		C;	O->renderable.xform.transform_tiny		(C,O->renderable.visual->vis.sphere.P);
		float		R				= O->renderable.visual->vis.sphere.R;
		float		D				= C.distance_to(Device.vCameraPosition)+R;
					// D=0 -> P=0; 
					// R<S_ideal_size -> P=max, R>S_ideal_size -> P=min
		float		_priority		= (D/S_distance)*(S_ideal_size/(R+EPS));
		if (_priority<1.f)		current	= O;
		else					current = 0;
		
		if (current)
		{
			((CROS_impl*)O->renderable_ROS())->shadow_gen_frame	=	Device.dwFrame;

			// alloc
			caster*	cs		= NULL;
			if (casters_pool.empty())	cs	= xr_new<caster> ();
			else {
				cs	= casters_pool.back	();
				casters_pool.pop_back	();
			}
				
			// 
			casters.push_back	(cs);
			cs->O				= current;
			cs->C				= C;
			cs->D				= D;
#ifdef XR_PORT
			cs->part			= clampr((1.f-_priority)/(1.f-S_near),0.f,1.f);
#endif
			cs->nodes.clear		();
		}
	}
}

void CLightShadows::add_element	(NODE& N)
{
	if (0==current)										return;
	VERIFY2	(casters.back()->nodes.size()<24,"Object exceeds limit of 24 renderable parts/materials");
	if (0==N.pVisual->shader->E[SE_R1_LMODELS]._get())	return;
	casters.back()->nodes.push_back		(N);
}

template <class T>		// light, or how it was
IC float PLC_energy	(Fvector& P, Fvector& N, T* L, float E)
{
	Fvector Ldir;
	if (L->flags.type==IRender_Light::DIRECT)
	{
		// Cos
		Ldir.invert	(L->direction);
		float D		= Ldir.dotproduct( N );
		if( D <=0 )						return 0;
		
		// Trace Light
		float A		= D*E;
		return A;
	} else {
		// Distance
		float sqD	= P.distance_to_sqr(L->position);
		if (sqD > (L->range*L->range))	return 0;
		
		// Dir
		Ldir.sub	(L->position,P);
		Ldir.normalize_safe();
		float D		= Ldir.dotproduct( N );
		if( D <=0 )						return 0;
		
		// Trace Light
		float R		= _sqrt		(sqD);
		float att	= 1-(1/(1+R));
		float A		= D * E * att;
		return A;
	}
}

#ifdef XR_PORT
static Fvector	PLC_eye;		// the camera of the picture whose ground is made: CLightShadows::start
#else
#define PLC_eye	Device.vCameraPosition
#endif
template <class T>
IC int PLC_calc	(Fvector& P, Fvector& N, T* L, float energy, Fvector& O)
{
	float	E		= PLC_energy(P,N,L,energy);
	float	C1		= clampr(PLC_eye.distance_to_sqr(P)/S_distance2,	0.f,1.f);
	float	C2		= clampr(O.distance_to_sqr(P)/S_fade2,							0.f,1.f);
	float	A		= 1.f-1.5f*E*(1.f-C1)*(1.f-C2);
	return			iCeil(255.f*A);
}

#ifdef XR_PORT
#define xr_lit(S)	(&(S).at)
// The square with this caster's picture, else the one that has not been asked for the longest
int		CLightShadows::find_picture	(IRenderable* O, light* L)
{
	int			oldest	= -1;
	for (u32 k=0; k<pictures.size(); k++)	{
		picture&	P	= pictures[k];
		if (P.O==O && P.L==L)	return int(k);
		if (P.wanted==Device.dwFrame)	continue;
		if (oldest<0 || P.wanted<pictures[oldest].wanted)	oldest = int(k);
	}
	if (oldest>=0)	{
		picture&	P	= pictures[oldest];
		P.O				= O;
		P.L				= L;
		P.drawn			= 0;
	}
	return		oldest;
}
#endif

//
void CLightShadows::calculate	()
{
#ifdef XR_PORT
	settle						();		// of the last picture
#endif
	if (casters.empty())		return;

	BOOL bRTS					= FALSE;
	Device.Statistic->RenderDUMP_Scalc.Begin	();
	HW.pDevice->SetRenderState	(D3DRS_ZENABLE, D3DZB_FALSE);
	
	// iterate on objects
	int	slot_id		= 0;
	int slot_line	= S_rt_size/S_size;
	int slot_max	= slot_line*slot_line;
	const float	eps = 2*EPS_L;
	for (u32 o_it=0; o_it<casters.size(); o_it++)
	{
		caster&	C	= *casters	[o_it];
		if (C.nodes.empty())	continue;
		
		// Select lights and calc importance
		CROS_impl* LT			= (CROS_impl*)C.O->renderable_ROS();
		xr_vector<CROS_impl::Light>& lights = LT->lights;
		
		// iterate on lights
		for (u32 l_it=0; (l_it<lights.size()) && (slot_id<slot_max); l_it++)
		{
			CROS_impl::Light&	L			=	lights[l_it];
			if (L.energy<S_level)			continue;
			
			//Msg	("~ light: %d",l_it);

			// setup rt+state(s) for first use
#ifdef XR_PORT
			if (!bRTS && !xr_shadow_keep)	{
				cleared						= 0;
#else
			if (!bRTS)	{
#endif
				bRTS						= TRUE;
				RCache.set_RT				(RT_temp->pRT);
				RCache.set_ZB				(RImplementation.Target->pTempZB);
				HW.pDevice->Clear			(0,0,D3DCLEAR_TARGET,D3DCOLOR_XRGB(255,255,255),1,0);
			}

			// calculate light center
			Fvector		Lpos	= L.source->position;
			float		Lrange	= L.source->range;
			//Log	("* l-pos:",Lpos);
			//Msg	("* l-range: %f",Lrange);
			if (L.source->flags.type==IRender_Light::DIRECT)
			{
				// Msg		(" -direct- : %f",L.energy);
				Lpos.mul	(L.source->direction,-100);
				Lpos.add	(C.C);
				Lrange		= 120;
			} else {
				VERIFY		(_valid(Lpos));
				VERIFY		(_valid(C.C));
				float		_dist	;
				while		(true)	{
					_dist	=	C.C.distance_to	(Lpos);
					//Msg		("* o-dist: %f",	_dist);
					if (_dist>EPS_L)		break;
					Lpos.y					+=	.01f;	//. hack to avoid light-in-the-center-of-object
				}
				float		_R		=	C.O->renderable.visual->vis.sphere.R+0.1f;
				//Msg	("* o-r: %f",_R);
				if (_dist<_R)		{
					Fvector			Ldir;
					Ldir.sub		(C.C,Lpos);
					Ldir.normalize	();
					Lpos.mad		(Lpos,Ldir,_dist-_R);
					//Msg	("* moving lpos");
				}
			}
			
			// calculate projection-matrix
			Fmatrix		mProject,mProjectR;
			float		p_dist	=	C.C.distance_to(Lpos);
			float		p_R		=	C.O->renderable.visual->vis.sphere.R;
			float		p_hat	=	p_R/p_dist;
			float		p_asp	=	1.f;
			float		p_near	=	p_dist-p_R-eps;									
			float		p_nearR	=	C.C.distance_to(L.source->position) + p_R*0.85f + eps;
						p_nearR =	p_near;
			float		p_far	=	_min(Lrange,_max(p_dist+S_fade,p_dist+p_R));	
			if (p_near<eps)			continue;
			if (p_far<(p_near+eps))	continue;
			if (p_hat>0.9f)			continue;
			if (p_hat<0.01f)		continue;

			//Msg			("* near(%f), near-x(%f)",p_near,p_nearR);
			
			mProject.build_projection_HAT	(p_hat,p_asp,p_near,	p_far);
			mProjectR.build_projection_HAT	(p_hat,p_asp,p_nearR,	p_far);
			RCache.set_xform_project		(mProject);
			
			// calculate view-matrix
			Fmatrix		mView;
			Fvector		v_D,v_N,v_R;
			v_D.sub					(C.C,Lpos);
			v_D.normalize			();
			if(1-_abs(v_D.y)<EPS)	v_N.set(1,0,0);
			else            		v_N.set(0,1,0);
			v_R.crossproduct		(v_N,v_D);
			v_N.crossproduct		(v_D,v_R);
			mView.build_camera		(Lpos,C.C,v_N);
			RCache.set_xform_view	(mView);
			
			// combine and build frustum
			Fmatrix					mCombine,mCombineR;
			mCombine.mul			(mProject,mView);
			mCombineR.mul			(mProjectR,mView);
#ifdef XR_PORT
			xr_shadow_asked++;
			int		square			= slot_id;
			bool	draw			= true;
			if (xr_shadow_keep)		{
				square				= find_picture(C.O,L.source);
				if (square<0)		break;
				picture&	P		= pictures[square];
				const u32	F		= Device.dwFrame;
				Fvector		moved;	moved.sub(C.O->renderable.xform.c,P.Op);
				// Near ones each frame, those 12 m away every fourth; not all in the same frame
				const u32	keep	= u32(clampr(iCeil(C.D/4.f),1,xr_shadow_keep));
				const u32	age		= F-P.drawn;
				if (P.drawn && age<256 && v_D.dotproduct(P.D)>.996f && moved.square_magnitude()<_sqr(.25f))	{
					if (P.seen+1<F && F-P.wanted<=1)	{ draw = false; xr_shadow_unseen++; }	// its light falls on nothing in view
					else			draw	= age>=keep && ((F+square)%keep==0 || age>keep+1);
					if (F-P.wanted>1)	draw = true;
				}
				P.wanted			= F;
				if (draw)			{
					P.drawn			= F;
					P.Op			= C.O->renderable.xform.c;
					P.D				= v_D;
					P.M				= mCombineR;
					if (!bRTS)		{
						bRTS		= TRUE;
						RCache.set_RT	(RT_temp->pRT);
						RCache.set_ZB	(RImplementation.Target->pTempZB);
						if (cleared!=RT_temp->pRT)	{
							cleared	= RT_temp->pRT;
							D3DVIEWPORT9 all = {0,0,S_rt_size,S_rt_size,0,1};
							CHK_DX	(HW.pDevice->SetViewport(&all));
							HW.pDevice->Clear	(0,0,D3DCLEAR_TARGET,D3DCOLOR_XRGB(255,255,255),1,0);
							for (u32 k=0; k<pictures.size(); k++)	if (int(k)!=square)	pictures[k].drawn = 0;
						}
					}
				} else				{
					// The picture of some frames ago moves along with its caster
					Fmatrix	back;	back.translate(-moved.x,-moved.y,-moved.z);
					mCombineR.mul	(P.M,back);
				}
			}
			if (draw)	{
			xr_shadow_drawn++;
#else
			const int	square		= slot_id;
			{
#endif
			// Select slot and set viewport
			int		s_x			=	square%slot_line;
			int		s_y			=	square/slot_line;
			D3DVIEWPORT9 VP		=	{s_x*S_size,s_y*S_size,S_size,S_size,0,1 };
			CHK_DX					(HW.pDevice->SetViewport(&VP));
#ifdef XR_PORT
			if (xr_shadow_keep)		HW.pDevice->Clear	(0,0,D3DCLEAR_TARGET,D3DCOLOR_XRGB(255,255,255),1,0);	// only its square
#endif
			
			// Render object-parts
			for (u32 n_it=0; n_it<C.nodes.size(); n_it++)
			{
				NODE& N					=	C.nodes[n_it];
				IRender_Visual *V		=	N.pVisual;
				RCache.set_Element		(V->shader->E[SE_R1_LMODELS]);
				RCache.set_xform_world	(N.Matrix);
#ifdef XR_PORT
				V->Render				(xr_shadow_keep?0.f:-1.f);	// 85 pixels need no more than the coarsest
#else
				V->Render				(-1.0f);
#endif
			}
			}
			
			// register shadow and increment slot
			shadows.push_back		(shadow());
			shadows.back().O		=	C.O;
			shadows.back().slot		=	square;
			shadows.back().C		=	C.C;
			shadows.back().M		=	mCombineR;
			shadows.back().L		=	L.source;
			shadows.back().E		=	L.energy;
#ifdef XR_PORT
			shadows.back().part		=	_min(C.part,clampr(L.energy/S_level-1.f,0.f,1.f));	// weak lights too
#endif
#ifdef DEBUG
			shadows.back().dbg_HAT	=	p_hat;
#endif
			slot_id	++;
		}
	}

	// clear casters
	for (u32 cs=0; cs<casters.size(); cs++)
		casters_pool.push_back(casters[cs]);
	casters.clear	();
	
	// Blur
	if (bRTS)
	{
		// Fill VB
		u32							Offset;
		FVF::TL4uv* pv				= (FVF::TL4uv*) RCache.Vertex.Lock	(4,geom_Blur.stride(),Offset);
		RImplementation.ApplyBlur4	(pv,S_rt_size,S_rt_size,S_blur_kernel);
		RCache.Vertex.Unlock		(4,geom_Blur.stride());
		
		// Actual rendering (pass0, temp2real)
		RCache.set_RT				(RT->pRT	);
		RCache.set_ZB				(RImplementation.Target->pTempZB	);
		RCache.set_Shader			(sh_BlurTR	);
		RCache.set_Geometry			(geom_Blur	);
		RCache.Render				(D3DPT_TRIANGLELIST,Offset,0,4,0,2);
	}
	
	// Finita la comedia
	HW.pDevice->SetRenderState				(D3DRS_ZENABLE, D3DZB_TRUE);
	Device.Statistic->RenderDUMP_Scalc.End	();
	
	RCache.set_xform_project	(Device.mProject);
	RCache.set_xform_view		(Device.mView);
}

#define CLS(a)	color_rgba	(a,a,a,a)

IC	bool		cache_search(const CLightShadows::cache_item& A, const CLightShadows::cache_item& B)
{
	if (A.O < B.O)	return true;
	if (A.O > B.O)	return false;
	if (A.L < B.L)	return true;
	if (A.L > B.L)	return false;
	return			false;	// eq
}

#ifdef XR_PORT
void CLightShadows::settle	()	{ xr_beside_end(grounds[ground_now].beside); }
void CLightShadows::start	()
{
	settle						();
	ground_now					^= 1;
	ground&		G				= grounds[ground_now];
	if (G.ordered && !xr_draw_passed(G.place))	xr_draw_wait(G.place,2);		// two pictures ago: long drawn
	G.ordered					= false;
	view						= RImplementation.ViewBase;
	now.P = PLC_eye				= Device.vCameraPosition;
	now.time = Device.dwTimeGlobal; now.frame = Device.dwFrame; now.delta = Device.fTimeDelta;
	cut_stage					= 0;
	// Drawing the lamps' light asks the guns for their flashes again, which moves these lights: as they are now is what counts.
	// The drawing core may come to this when the next frame has begun and moves the people too
	for (u32 k=0; k<shadows.size(); k++)	{ shadow& S = shadows[k]; S.at.flags.type = S.L->flags.type; S.at.position = S.L->position; S.at.direction = S.L->direction; S.at.range = S.L->range; S.at.power = S.L->color.intensity(); S.Op = S.O->renderable.xform.c; }
	xr_beside_go				(G.beside,prepare_beside,this);
}
// On the drawing core: the next vertices with or without the pattern
UINT CLightShadows::ground::give	(void* p, const void** vertices)
{
	reader&		R				= *(reader*)p;
	ground&		G				= *R.G;
	xr_beside_meet				(G.beside);
	for (; R.run<G.runs.size(); R.from+=G.runs[R.run].count, R.run++, R.at=0)	{
		const run&	now			= G.runs[R.run];
		if (!now.dither!=!R.dither || R.at>=now.count)	continue;
		const u32	n			= _min(now.count-R.at,u32(batch_size*3));
		*vertices				= &G.ready[R.from+R.at];
		R.at					+= n;
		return					n/3;
	}
	return		0;
}
extern u64	xr_shadow_helped;
void CLightShadows::render	()
{
	ground&		G				= grounds[ground_now];
	const bool	late			= xr_shadow_late && xr_draw_queued && !G.ordered && xr_beside_given(G.beside);
	if (!late)	{
	if (xr_shadow_share && G.beside.begun && __atomic_load_n(&cut_stage,__ATOMIC_ACQUIRE))	{		// a helper is at it
		const u64	began		= CPU::QPC();
		for (unsigned n=0; __atomic_load_n(&cut_stage,__ATOMIC_ACQUIRE)<2; n++)	xr_pool_pause(n);				// it looks up its list, a few microseconds
		cut_some				(cutters[1]);
		xr_shadow_helped		+= CPU::QPC()-began;
	}
	xr_beside_end				(G.beside);
	}
	if (late || G.ready_count)	{
		// Projection and xform
		float _43					=	Device.mProject._43;
		Device.mProject._43			-=	0.002f; 
		RCache.set_xform_world		(Fidentity);
		RCache.set_xform_project	(Device.mProject);
		RCache.set_Shader			(sh_World);
		RCache.set_Geometry			(geom_World);
		if (late)	{
			for (u32 k=0; k<2; k++)	{		// they multiply what is there: the order does not matter
				ground::reader	R	= {&G,k==0,0,0,0};
				G.readers[k]		= R;
				HW.pDevice->SetRenderState	(D3DRS_DITHERENABLE,k==0?S_dither:TRUE);
				RCache.xr_render_late	(D3DPT_TRIANGLELIST,sizeof(FVF::LIT),ground::give,&G.readers[k]);
			}
			G.place					= xr_draw_place();
			G.ordered				= true;
		} else	{
		const FVF::LIT*	from		= &G.ready[0];
		for (u32 k=0; k<G.runs.size(); k++)
			for (u32 left=G.runs[k].count; left; )	{
				const u32	n		= _min(left,u32(batch_size*3));
				u32			Offset;
				CopyMemory			(RCache.Vertex.Lock(n,geom_World->vb_stride,Offset),from,n*sizeof(FVF::LIT));
				RCache.Vertex.Unlock(n,geom_World->vb_stride);
				HW.pDevice->SetRenderState	(D3DRS_DITHERENABLE,G.runs[k].dither?S_dither:TRUE);
				RCache.Render		(D3DPT_TRIANGLELIST,Offset,n/3);
				from				+= n;
				left				-= n;
			}
		}
		HW.pDevice->SetRenderState	(D3DRS_DITHERENABLE,TRUE);
		Device.mProject._43			= _43;
		RCache.set_xform_project	(Device.mProject);
	}
	if (!late)	{ G.ready_count = 0; G.runs.clear_not_free(); }
}
// On any thread, each shadow by one of them
void CLightShadows::cut		(u32 s_it, cutter& with)
{
	work&			W		= works[s_it];
	cache_item*		CI		= W.CI;
	shadow&			S		= shadows[s_it];
	CDB::MODEL*		DB		= g_pGameLevel->ObjectSpace.GetStaticModel();
	CDB::TRI*		TRIS	= DB->get_tris();
	Fvector*		VERTS	= DB->get_verts();
			// Frustum
			CFrustum				F;
			F.CreateFromMatrix		(S.M,FRUSTUM_P_ALL);

			// Query
			xrXRC&					xrc		= with.xrc;
			xrXRC&					xrc_ray	= with.ray;
			xr_vector<tess_tri>&	tess	= with.tess;
			xrc.frustum_options		(0);
			xrc.frustum_query		(DB,F);
			if (0==xrc.r_count())	{ W.none = true; return; }
#ifdef XR_PORT
			// Seen from the light, is the caster behind a wall? Then that wall's faces towards the light must not
			// receive its shadow: it would show the caster through it. Surfaces beyond the caster still do.
			Fvector			Lp		= S.at.position;
			if (S.at.flags.type==IRender_Light::DIRECT)	Lp.mad(S.C,S.at.direction,-100.f);
			Fvector			Ld;		Ld.sub(S.C,Lp);
			const float		Ldist	= Ld.magnitude();
			const bool		hidden	= Ldist>EPS_L && (xrc_ray.ray_options(CDB::OPT_ONLYFIRST), xrc_ray.ray_query(DB,Lp,Ld.div(Ldist),Ldist), xrc_ray.r_count()>0);
#endif

			// Clip polys by frustum
			tess.clear				();
			for (CDB::RESULT* p = xrc.r_begin(); p!=xrc.r_end(); p++)
			{
				VERIFY((p->id>=0)&&(p->id<DB->get_tris_count()));
				// 
				CDB::TRI&	t		= TRIS[p->id];
				if (t.suppress_shadows) continue;
				sPoly		A,B;
				A.push_back			(VERTS[t.verts[0]]);
				A.push_back			(VERTS[t.verts[1]]);
				A.push_back			(VERTS[t.verts[2]]);

				// Calc plane, throw away degenerate tris and invisible to light polygons
				Fplane				P;	float mag = 0;
				Fvector				t1,t2,n;
				t1.sub				(A[0],A[1]);
				t2.sub				(A[0],A[2]);
				n.crossproduct		(t1,t2);
				mag	= n.square_magnitude();
				if (mag<EPS_S)						continue;
				n.mul				(1.f/_sqrt(mag));
				P.build_unit_normal	(A[0],n);
				float	DOT_Fade	= P.classify(S.at.position);
				if (DOT_Fade<0)		continue;
#ifdef XR_PORT
				if (hidden && P.classify(S.C)<-.05f)	continue;	// between the light and the caster
#endif

				// Clip polygon
				sPoly*		clip	= F.ClipPoly	(A,B);
				if (0==clip)		continue;

				// Triangulate poly 
				for (u32 v=2; v<clip->size(); v++)	{
					tess.push_back	(tess_tri());
					tess_tri& T		= tess.back();
					T.v[0]			= (*clip)[0];
					T.v[1]			= (*clip)[v-1];
					T.v[2]			= (*clip)[v];
					T.N				= P.n;
				}
			}

			// Remember params which builded cache item
			CI->O					= S.O;
			CI->Op					= S.Op;
			CI->L					= S.L;
			CI->Lp					= S.at.position;
			CI->tcnt				= tess.size();
			//Msg						("---free--- %x",u32(CI->tris));
			xr_free					(CI->tris);	VERIFY(0==CI->tris);	
			if (tess.size())		{
				CI->tris			= xr_alloc<tess_tri>(CI->tcnt);
				//Msg					("---alloc--- %x",u32(CI->tris));
				CopyMemory		(CI->tris,&*tess.begin(),CI->tcnt * sizeof(tess_tri));
			}
#ifdef XR_PORT
			Fbox					B;	B.invalidate();
			for (u32 k=0; k<tess.size(); k++)	{ B.modify(tess[k].v[0]); B.modify(tess[k].v[1]); B.modify(tess[k].v[2]); }
			if (tess.size())		B.getsphere(CI->S.P,CI->S.R);
#endif
}
void CLightShadows::cut_some	(cutter& with)
{
	for (;;)	{
		const int	i			= __atomic_fetch_add(&cut_next,1,__ATOMIC_RELAXED);
		if (i>=int(cuts.size()))	return;
		cut						(cuts[i],with);
		__atomic_fetch_add		(&cut_done,1,__ATOMIC_RELEASE);
	}
}
// On any thread: no drawing here, and nothing of the device but this frame's camera and time
void CLightShadows::prepare	()
{
	ground&		G				= grounds[ground_now];
	xr_vector<FVF::LIT>&	ready	= G.ready;
	u32&		ready_count		= G.ready_count;
	xr_vector<run>&	runs		= G.runs;
	ready_count					= 0;
	runs.clear_not_free			();
	__atomic_store_n			(&cut_stage,1,__ATOMIC_RELEASE);
	// Room in the cache for all of them first: that moves its entries
	works.clear_not_free		();
	cuts.clear_not_free			();
	for (u32 s_it=0; s_it<shadows.size(); s_it++)	{
		cache_item				what;	what.O = shadows[s_it].O; what.L = shadows[s_it].L;
		xr_vector<cache_item>::iterator	at	= std::lower_bound(cache.begin(),cache.end(),what,cache_search);
		work					W	= {0,0,at==cache.end() || at->O!=what.O || at->L!=what.L,false,false,-1};
		if (W.fresh)			cache.insert(at,what);
		works.push_back			(W);
	}
	for (u32 s_it=0; s_it<shadows.size(); s_it++)	{
		shadow&		S			= shadows[s_it];
		work&		W			= works[s_it];
		cache_item				what;	what.O = S.O; what.L = S.L;
		cache_item*	CI			= &*std::lower_bound(cache.begin(),cache.end(),what,cache_search);
		W.CI					= CI;
		for (u32 k=0; k<s_it; k++)	if (works[k].CI==CI)	{ W.same = int(k); break; }
		// Everything, OK. Check if info is still relevant...
		// lamps of fire sway a little all the time: the ground under each shadow was cut anew every frame (4 ms by a campfire)
		W.valid					= W.same>=0 || (!W.fresh && CI->Op.similar(S.Op) && CI->Lp.similar(S.at.position,.05f));
		if (now.time-CI->time>S_away)				CI->shown = 0.f;
		else										CI->shown = _min(1.f,CI->shown+now.delta/S_appear);
		W.part					= iFloor(255.f*_min(CI->shown,S.part));
		CI->time				= now.time;	// acess time
		if (!W.valid)			cuts.push_back(s_it);
	}
	cut_next = cut_done			= 0;
	__atomic_store_n			(&cut_stage,2,__ATOMIC_RELEASE);
	cut_some					(cutters[0]);
	for (unsigned n=0; __atomic_load_n(&cut_done,__ATOMIC_ACQUIRE)<int(cuts.size()); n++)	xr_pool_pause(n);	// the main thread is at its last one
#else
void CLightShadows::render	()
{
#endif
#ifndef XR_PORT
#define xr_lit(S)	((S).L)
	// Gain access to collision-DB
	CDB::MODEL*		DB		= g_pGameLevel->ObjectSpace.GetStaticModel();
	CDB::TRI*		TRIS	= DB->get_tris();
	Fvector*		VERTS	= DB->get_verts();
#endif

	int			slot_line	= S_rt_size/S_size;
	Fvector	View				= PLC_eye;
	
#ifndef XR_PORT
	// Projection and xform
	float _43					=	Device.mProject._43;
	Device.mProject._43			-=	0.002f; 
	RCache.set_xform_world		(Fidentity);
	RCache.set_xform_project	(Device.mProject);
	
	// Render shadows
	RCache.set_Shader			(sh_World);
	RCache.set_Geometry			(geom_World);
	int batch					= 0;
	u32 Offset					= 0;
	FVF::LIT* pv				= (FVF::LIT*) RCache.Vertex.Lock	(batch_size*3,geom_World->vb_stride,Offset);
#endif
	for (u32 s_it=0; s_it<shadows.size(); s_it++)
	{
#ifndef XR_PORT	// not on another thread
		Device.Statistic->RenderDUMP_Srender.Begin	();
#endif
		shadow&		S			=	shadows[s_it];
#ifdef XR_PORT
		float		Le			=	S.at.power*S.E;
#else
		float		Le			=	S.L->color.intensity()*S.E;
#endif
		int			s_x			=	S.slot%slot_line;
		int			s_y			=	S.slot/slot_line;
		Fvector2	t_scale, t_offset;
		t_scale.set	(float(S_size)/float(S_rt_size),float(S_size)/float(S_rt_size));
		t_scale.mul (.5f);
		t_offset.set(float(s_x)/float(slot_line),float(s_y)/float(slot_line));
		t_offset.x	+= .5f/S_rt_size;
		t_offset.y	+= .5f/S_rt_size;
		
#ifdef XR_PORT
		cache_item*	CI			= works[s_it].CI;
		const int	part		= works[s_it].part;
		if (works[works[s_it].same>=0?works[s_it].same:s_it].none)	continue;
#else
		// Search the cache
		cache_item*						CI		= 0; BOOL	bValid = FALSE;
		cache_item						CI_what; CI_what.O	= S.O; CI_what.L = S.L; CI_what.tris=0;
		xr_vector<cache_item>::iterator	CI_ptr	= std::lower_bound(cache.begin(),cache.end(),CI_what,cache_search);
		if (CI_ptr==cache.end())		
		{	// empty ?
			CI_ptr	= cache.insert		(CI_ptr,CI_what);
			CI		= &*CI_ptr;
			bValid	= FALSE;
		} else {
			if (CI_ptr->O != CI_what.O  || CI_ptr->L != CI_what.L)	
			{	// we found something different
				CI_ptr	= cache.insert		(CI_ptr,CI_what);
				CI		= &*CI_ptr;
				bValid	= FALSE;
			} else {
				// Everything, OK. Check if info is still relevant...
				CI		= &*CI_ptr;
				bValid	= TRUE;
				if (!CI->Op.similar(CI->O->renderable.xform.c))	bValid = FALSE;
#ifdef XR_PORT	// lamps of fire sway a little all the time: the ground under each shadow was cut anew every frame (4 ms by a campfire)
				else if (!CI->Lp.similar(CI->L->position,.05f))	bValid = FALSE;
#else
				else if (!CI->Lp.similar(CI->L->position))		bValid = FALSE;
#endif
			}
		}
#ifdef XR_PORT
		if (Device.dwTimeGlobal-CI->time>S_away)	CI->shown = 0.f;
		else										CI->shown = _min(1.f,CI->shown+Device.fTimeDelta/S_appear);
		const int	part		= iFloor(255.f*_min(CI->shown,S.part));
#endif
		CI->time				= Device.dwTimeGlobal;	// acess time

		if (!bValid)			{
			// Frustum
			CFrustum				F;
			F.CreateFromMatrix		(S.M,FRUSTUM_P_ALL);

			// Query
			xrc.frustum_options		(0);
			xrc.frustum_query		(DB,F);
			if (0==xrc.r_count())	continue;
#ifdef XR_PORT
			// Seen from the light, is the caster behind a wall? Then that wall's faces towards the light must not
			// receive its shadow: it would show the caster through it. Surfaces beyond the caster still do.
			Fvector			Lp		= S.L->position;
			if (S.L->flags.type==IRender_Light::DIRECT)	Lp.mad(S.C,S.L->direction,-100.f);
			Fvector			Ld;		Ld.sub(S.C,Lp);
			const float		Ldist	= Ld.magnitude();
			const bool		hidden	= Ldist>EPS_L && (xrc_ray.ray_options(CDB::OPT_ONLYFIRST), xrc_ray.ray_query(DB,Lp,Ld.div(Ldist),Ldist), xrc_ray.r_count()>0);
#endif

			// Clip polys by frustum
			tess.clear				();
			for (CDB::RESULT* p = xrc.r_begin(); p!=xrc.r_end(); p++)
			{
				VERIFY((p->id>=0)&&(p->id<DB->get_tris_count()));
				// 
				CDB::TRI&	t		= TRIS[p->id];
				if (t.suppress_shadows) continue;
				sPoly		A,B;
				A.push_back			(VERTS[t.verts[0]]);
				A.push_back			(VERTS[t.verts[1]]);
				A.push_back			(VERTS[t.verts[2]]);

				// Calc plane, throw away degenerate tris and invisible to light polygons
				Fplane				P;	float mag = 0;
				Fvector				t1,t2,n;
				t1.sub				(A[0],A[1]);
				t2.sub				(A[0],A[2]);
				n.crossproduct		(t1,t2);
				mag	= n.square_magnitude();
				if (mag<EPS_S)						continue;
				n.mul				(1.f/_sqrt(mag));
				P.build_unit_normal	(A[0],n);
				float	DOT_Fade	= P.classify(S.L->position);
				if (DOT_Fade<0)		continue;
#ifdef XR_PORT
				if (hidden && P.classify(S.C)<-.05f)	continue;	// between the light and the caster
#endif

				// Clip polygon
				sPoly*		clip	= F.ClipPoly	(A,B);
				if (0==clip)		continue;

				// Triangulate poly 
				for (u32 v=2; v<clip->size(); v++)	{
					tess.push_back	(tess_tri());
					tess_tri& T		= tess.back();
					T.v[0]			= (*clip)[0];
					T.v[1]			= (*clip)[v-1];
					T.v[2]			= (*clip)[v];
					T.N				= P.n;
				}
			}

			// Remember params which builded cache item
			CI->O					= S.O;
			CI->Op					= CI->O->renderable.xform.c;
			CI->L					= S.L;
			CI->Lp					= CI->L->position;
			CI->tcnt				= tess.size();
			//Msg						("---free--- %x",u32(CI->tris));
			xr_free					(CI->tris);	VERIFY(0==CI->tris);	
			if (tess.size())		{
				CI->tris			= xr_alloc<tess_tri>(CI->tcnt);
				//Msg					("---alloc--- %x",u32(CI->tris));
				CopyMemory		(CI->tris,&*tess.begin(),CI->tcnt * sizeof(tess_tri));
			}
#ifdef XR_PORT
			Fbox					B;	B.invalidate();
			for (u32 k=0; k<tess.size(); k++)	{ B.modify(tess[k].v[0]); B.modify(tess[k].v[1]); B.modify(tess[k].v[2]); }
			if (tess.size())		B.getsphere(CI->S.P,CI->S.R);
#endif
		}

#endif
#ifdef XR_PORT
		if (0==CI->tcnt || (xr_shadow_keep && !view.testSphere_dirty(CI->S.P,CI->S.R)))	continue;
		if (0==part)			{ pictures[S.slot].seen = now.frame; continue; }
		xr_shadow_tris			+= CI->tcnt;
		if (runs.empty() || runs.back().dither!=(part<255))	{ run R = {0,part<255}; runs.push_back(R); }
		if (ready.size()<ready_count+CI->tcnt*3)	ready.resize(ready_count+CI->tcnt*3+batch_size);
		FVF::LIT*	pv			= &ready[0]+ready_count;
#undef	CLS
#define	CLS(a)	color_rgba	(a,a,a,part)
#endif

		// Fill VB
		for (u32 tid=0; tid<CI->tcnt; tid++)	{
			tess_tri&	TT		= CI->tris[tid];
			Fvector* 	v		= TT.v;
			Fvector		T;
			Fplane		ttp;	ttp.build_unit_normal(v[0],TT.N);

			if (ttp.classify(View)<0)						continue;
			int	c0		= PLC_calc(v[0],TT.N,xr_lit(S),Le,S.C);
			int	c1		= PLC_calc(v[1],TT.N,xr_lit(S),Le,S.C);
			int	c2		= PLC_calc(v[2],TT.N,xr_lit(S),Le,S.C);
			if (c0>S_clip && c1>S_clip && c2>S_clip)		continue;	
#ifdef XR_PORT
			pictures[S.slot].seen	= now.frame;
#endif
			clamp		(c0,S_ambient,255);
			clamp		(c1,S_ambient,255);
			clamp		(c2,S_ambient,255);

			S.M.transform(T,v[0]); pv->set(v[0],CLS(c0),(T.x+1)*t_scale.x+t_offset.x,(1-T.y)*t_scale.y+t_offset.y); pv++;
			S.M.transform(T,v[1]); pv->set(v[1],CLS(c1),(T.x+1)*t_scale.x+t_offset.x,(1-T.y)*t_scale.y+t_offset.y); pv++;
			S.M.transform(T,v[2]); pv->set(v[2],CLS(c2),(T.x+1)*t_scale.x+t_offset.x,(1-T.y)*t_scale.y+t_offset.y); pv++;

#ifdef XR_PORT
			ready_count				+= 3;
			runs.back().count		+= 3;
#else
			batch++;
			if (batch==batch_size)	{
				// Flush
				RCache.Vertex.Unlock	(batch*3,geom_World->vb_stride);
				RCache.Render			(D3DPT_TRIANGLELIST,Offset,batch);

				pv						= (FVF::LIT*) RCache.Vertex.Lock(batch_size*3,geom_World->vb_stride,Offset);
				batch					= 0;
			}
#endif
		}
#ifndef XR_PORT
		Device.Statistic->RenderDUMP_Srender.End	();
#endif
	}

#ifndef XR_PORT
	// Flush if nessesary
	RCache.Vertex.Unlock	(batch*3,geom_World->vb_stride);
	if (batch)				{
		RCache.Render			(D3DPT_TRIANGLELIST,Offset,batch);
	}
#endif
	
	// Clear all shadows and free old entries in the cache
	shadows.clear				();
	for (int cit=0; cit<int(cache.size()); cit++)	{
		cache_item&		ci		= cache[cit];
#ifdef XR_PORT
		u32				time	= now.time - ci.time;
#else
		u32				time	= Device.dwTimeGlobal - ci.time;
#endif
		if				(time > cache_old)	{
			//Msg			("---free--- %x",u32(ci.tris));
			xr_free		(ci.tris);	VERIFY(0==ci.tris);
			cache.erase (cache.begin()+cit);
			cit			--;
		}
	}

#ifndef XR_PORT
	// Projection
	Device.mProject._43			= _43;
	RCache.set_xform_project	(Device.mProject);
#endif
}
