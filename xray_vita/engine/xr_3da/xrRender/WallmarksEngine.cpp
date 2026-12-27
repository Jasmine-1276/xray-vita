// WallmarksEngine.cpp: implementation of the CWallmarksEngine class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "WallmarksEngine.h"

#include "../xr_object.h"
#include "../x_ray.h"
#include "../GameFont.h"
#include "../SkeletonCustom.h"

u32 g_r = 1;

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
namespace WallmarksEngine {
	typedef CWallmarksEngine::mark	mark;
	// The marks of one shader by place. After some minutes of a fight there are thousands, few of them in view, and all that ever
	// happens to the others is that their time runs. A cell that is out of view and has nobody whose time is up is left alone; the
	// steps of time it missed are taken later, one after the other, so that the result is the same to the last bit
	struct cell
	{
		Fvector			lo, hi;			// all of its marks are within
		float			soonest;		// no mark had less time left than this at "since"
		u32				since;			// the frame its marks' times are of
		double			clock;
		u32				key;
		xr_vector<u32>	marks;			// their numbers in static_items
	};
	const u32			steps = 64;		// a cell is looked at at least this often
	float				passed[steps];	// the last steps of time
	u32					now;			// how many there were
	double				time_sum;
	const float			cell_size = 8.f;

	struct wm_slot
	{
		ref_shader		shader;
		CWallmarksEngine::MarkVec	static_items;
		xr_vector< intrusive_ptr<CSkeletonWallmark> > skeleton_items;
		xr_vector<cell>	cells;
		bool			grouped;		// the cells are in use
						wm_slot		(ref_shader sh)	{shader=sh;static_items.reserve(256);skeleton_items.reserve(256);grouped=false;}

		static float	left		(float ttl, u32 since, u32 until)	{ for (; since!=until; since++) ttl -= passed[since%steps]; return ttl; }
		void			settle		(cell& c, u32 until, double when)
		{
			if (c.since==until)	return;
			c.soonest		= flt_max;
			for (u32 k=0; k<c.marks.size(); k++)	{
				mark&	m		= static_items[c.marks[k]];
				m.ttl			= left(m.ttl,c.since,until);
				c.soonest		= _min(c.soonest,m.ttl);
			}
			c.since			= until;
			c.clock			= when;
		}
		static void		include		(cell& c, const mark& m)
		{
			const Fvector&	P	= m.bounds.P;
			const float		R	= m.bounds.R;
			c.lo.set		(_min(c.lo.x,P.x-R),_min(c.lo.y,P.y-R),_min(c.lo.z,P.z-R));
			c.hi.set		(_max(c.hi.x,P.x+R),_max(c.hi.y,P.y+R),_max(c.hi.z,P.z+R));
			c.soonest		= _min(c.soonest,m.ttl);
		}
		void			enter		(u32 number, u32 until, double when)
		{
			mark&			m	= static_items[number];
			const u32		key	= (u32(iFloor(m.bounds.P.x/cell_size))&0x7ff)|((u32(iFloor(m.bounds.P.z/cell_size))&0x7ff)<<11)|(u32(iFloor(m.bounds.P.y/cell_size))<<22);
			u32				at	= u32(-1), k = 0;
			for (; k<cells.size() && !(cells[k].key==key && !cells[k].marks.empty()); k++)
				if (cells[k].marks.empty())	at = k;
			if (k<cells.size())	{ at = k; settle(cells[at],until,when); }
			else	{
				if (at==u32(-1))	{ at = cells.size(); cells.push_back(cell()); }
				cell&		c	= cells[at];
				c.key			= key;
				c.lo.set		(flt_max,flt_max,flt_max);
				c.hi.set		(-flt_max,-flt_max,-flt_max);
				c.soonest		= flt_max;
				c.since			= until;
				c.clock			= when;
			}
			include			(cells[at],m);
			m.cell			= at;
			m.place			= cells[at].marks.size();
			cells[at].marks.push_back(number);
		}
		void			group		(u32 until, double when)
		{
			for (u32 k=0; k<cells.size(); k++)			cells[k].marks.clear_not_free();
			for (u32 i=0; i<static_items.size(); i++)	enter(i,until,when);
			grouped			= true;
		}
		void			ungroup		(u32 until, double when)
		{
			for (u32 k=0; k<cells.size(); k++)			settle(cells[k],until,when);
			grouped			= false;
		}
		// the lowest number of a mark at this place, or how many there are
		u32				similar		(const Fvector& P, float eps) const
		{
			u32				found	= static_items.size();
			for (u32 k=0; k<cells.size(); k++)	{
				const cell&	c		= cells[k];
				if (c.marks.empty() || P.x<c.lo.x-eps || P.y<c.lo.y-eps || P.z<c.lo.z-eps || P.x>c.hi.x+eps || P.y>c.hi.y+eps || P.z>c.hi.z+eps)	continue;
				for (u32 i=0; i<c.marks.size(); i++)
					if (c.marks[i]<found && static_items[c.marks[i]].bounds.P.similar(P,eps))	found = c.marks[i];
			}
			return			found;
		}
		// the last one takes its number
		void			leave		(u32 number)
		{
			mark&			m	= static_items[number];
			cell&			c	= cells[m.cell];
			const u32		moved = c.marks.back();
			c.marks[m.place]	= moved;
			static_items[moved].place = m.place;
			c.marks.pop_back	();
			const u32		last = static_items.size()-1;
			if (last!=number)	{
				m				= static_items[last];
				cells[m.cell].marks[m.place]	= number;
			}
			static_items.pop_back	();
		}
	};
}

// #include "xr_effsun.h"

#ifdef XR_PORT
extern ENGINE_API int	xr_light_more;		// xrSheduler.cpp, console g_light_more
extern "C" { extern int xr_fast_check; }
extern u32				xr_marks_asked, xr_marks_wrong;
#endif
const float W_DIST_FADE		= 15.f;
const float	W_DIST_FADE_SQR	= W_DIST_FADE*W_DIST_FADE;
const float I_DIST_FADE_SQR	= 1.f/W_DIST_FADE_SQR;
const int	MAX_TRIS		= 1024;

IC bool operator == (const CWallmarksEngine::wm_slot* slot, const ref_shader& shader){return slot->shader==shader;}
CWallmarksEngine::wm_slot* CWallmarksEngine::FindSlot	(ref_shader shader)
{
	WMSlotVecIt it				= std::find(marks.begin(),marks.end(),shader);
	return						(it!=marks.end())?*it:0;
}
CWallmarksEngine::wm_slot* CWallmarksEngine::AppendSlot	(ref_shader shader)
{
	marks.push_back				(xr_new<wm_slot>(shader));
	return marks.back			();
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

CWallmarksEngine::CWallmarksEngine	()
#ifdef PROFILE_CRITICAL_SECTIONS
	:lock(MUTEX_PROFILE_ID(CWallmarksEngine)), beside("marks")
#else
	:beside("marks")
#endif // PROFILE_CRITICAL_SECTIONS
{
#ifdef XR_PORT
	went					= false;
#endif
	marks.reserve			(256);
	hGeom.create			(FVF::F_LIT, RCache.Vertex.Buffer(), NULL);
}

CWallmarksEngine::~CWallmarksEngine	()
{
	clear			();
	hGeom.destroy	();
}

void CWallmarksEngine::clear()
{
#ifdef XR_PORT
	ahead_end	();
#endif
	{
		for (WMSlotVecIt p_it=marks.begin(); p_it!=marks.end(); p_it++){
			for (MarkVecIt m_it=(*p_it)->static_items.begin(); m_it!=(*p_it)->static_items.end(); m_it++)
				static_wm_destroy	(m_it->W);
			xr_delete		(*p_it);
		}
		marks.clear	();
	}
}

// allocate
CWallmarksEngine::static_wallmark*	CWallmarksEngine::static_wm_allocate		()
{
	// of what RecurseTri left in sml_fans and sml_points
	const u32			head = (sizeof(static_wallmark)+sml_fans.size()+3)&~3u;
	static_wallmark*	W	= (static_wallmark*)xr_malloc(head+sml_points.size()*sizeof(point));
	W->fans				= u16(sml_fans.size());
	W->verts			= 0;
	for (u32 k=0; k<sml_fans.size(); k++)	{ W->fan()[k] = sml_fans[k]; W->verts += u16((sml_fans[k]-2)*3); }
	CopyMemory			(W->points(),&*sml_points.begin(),sml_points.size()*sizeof(point));
	return W;
}
// destroy
void		CWallmarksEngine::static_wm_destroy		(CWallmarksEngine::static_wallmark*	W	)
{
	xr_free				(W);
}
// render
void		CWallmarksEngine::static_wm_render		(CWallmarksEngine::static_wallmark*	W, float ttl, FVF::LIT* &V)
{
	float		a		= 1-(ttl/ps_r__WallmarkTTL);
	int			aC		= iFloor	( a * 255.f);	clamp	(aC,0,255);
	u32			C		= color_rgba(128,128,128,aC);
	const point*	P	= W->points();
	FVF::LIT*	O		= V;
	const u8*	fan		= W->fan();
	for (u32 k=W->fans; k; k--, fan++)	{
		const u32	n	= *fan;
		for (u32 i=2; i<n; i++, O+=3)	{
			O[0].p = P[0].p;	O[0].color = C;	O[0].t = P[0].t;
			O[1].p = P[i-1].p;	O[1].color = C;	O[1].t = P[i-1].t;
			O[2].p = P[i].p;	O[2].color = C;	O[2].t = P[i].t;
		}
		P				+= n;
	}
	V					= O;
}
//--------------------------------------------------------------------------------
void CWallmarksEngine::RecurseTri(u32 t, Fmatrix &mView)
{
	CDB::TRI*	T			= sml_collector.getT()+t;
	if (T->dummy)			return;
	T->dummy				= 0xffffffff;
	
	// Some vars
	u32*		v_ids		= T->verts;
	Fvector*	v_data		= sml_collector.getV();
	sml_poly_src.clear		();
	sml_poly_src.push_back	(v_data[v_ids[0]]);
	sml_poly_src.push_back	(v_data[v_ids[1]]);
	sml_poly_src.push_back	(v_data[v_ids[2]]);
	sml_poly_dest.clear		();
	
	sPoly* P = sml_clipper.ClipPoly	(sml_poly_src, sml_poly_dest);
	
	//. todo
	// uv_gen = mView * []
	// UV = pos*uv_gen

	if (P) {
		// Create vertices; the poly is drawn as a fan
		for (u32 i=0; i<P->size(); i++)
		{
			Fvector			UV;
			mView.transform_tiny(UV, (*P)[i]);
			point			V;
			V.p.set			((*P)[i]);
			V.t.set			((1+UV.x)*.5f,(1-UV.y)*.5f);
			sml_points.push_back	(V);
		}
		sml_fans.push_back	(u8(P->size()));
		
		// recurse
		for (u32 i=0; i<3; i++)
		{
			u32 adj					= sml_adjacency[3*t+i];
			if (0xffffffff==adj)	continue;
			CDB::TRI*	SML			= sml_collector.getT() + adj;
			v_ids					= SML->verts;

			Fvector test_normal;
			test_normal.mknormal	(v_data[v_ids[0]],v_data[v_ids[1]],v_data[v_ids[2]]);
			float cosa				= test_normal.dotproduct(sml_normal);
			if (cosa<0.034899f)		continue;	// cos(88)
			RecurseTri				(adj,mView);
		}
	}
}

void CWallmarksEngine::BuildMatrix	(Fmatrix &mView, float invsz, const Fvector& from)
{
	// build projection
	Fmatrix				mScale;
    Fvector				at,up,right,y;
	at.sub				(from,sml_normal);
	y.set				(0,1,0);
	if (_abs(sml_normal.y)>.99f) y.set(1,0,0);
	right.crossproduct	(y,sml_normal);
	up.crossproduct		(sml_normal,right);
	mView.build_camera	(from,at,up);
	mScale.scale		(invsz,invsz,invsz);
	mView.mulA_43		(mScale);
}

#ifdef XR_PORT
// Bullet marks on the level at most, the most faded one goes first: time runs ten times slower for those in view, so that is mostly one nobody sees.
// 0: as many as there are, as in the original
int			xr_marks_most	= 1000;		// console r__wallmark_max
u32			xr_marks_forgotten;
void CWallmarksEngine::forget_faded	()
{
	using namespace WallmarksEngine;
	u32				all		= 0;
	for (u32 s=0; s<marks.size(); s++)	all += marks[s]->static_items.size();
	if (xr_marks_most<=0)	return;
	for (int most=64; most && all>u32(xr_marks_most); most--, all--)	{		// 64: after the limit was lowered, not all at once
		wm_slot*	from	= 0;
		u32			which	= 0;
		float		least	= flt_max;
		for (u32 s=0; s<marks.size(); s++)	{
			wm_slot&	S	= *marks[s];
			if (!S.grouped)	{
				for (u32 i=0; i<S.static_items.size(); i++)	if (S.static_items[i].ttl<least)	{ least = S.static_items[i].ttl; from = &S; which = i; }
				continue;
			}
			for (u32 k=0; k<S.cells.size(); k++)	{
				const cell&	c	= S.cells[k];
				const float	missed = float(time_sum-c.clock);		// the time its marks have not taken yet
				if (c.marks.empty() || c.soonest-missed>=least)	continue;
				for (u32 i=0; i<c.marks.size(); i++)	{
					const float	ttl = S.static_items[c.marks[i]].ttl-missed;
					if (ttl<least)	{ least = ttl; from = &S; which = c.marks[i]; }
				}
			}
		}
		if (!from)	return;
		static_wm_destroy	(from->static_items[which].W);
		if (from->grouped)	from->leave(which);
		else				{ from->static_items[which] = from->static_items.back(); from->static_items.pop_back(); }
		xr_marks_forgotten++;
	}
}
#endif
void CWallmarksEngine::AddWallmark_internal	(CDB::TRI* pTri, const Fvector* pVerts, const Fvector &contact_point, ref_shader hShader, float sz)
{
	// query for polygons in bounding box
	// calculate adjacency
	{
		Fbox				bb_query;
		Fvector				bbc,bbd;
		bb_query.set		(contact_point,contact_point);
		bb_query.grow		(sz*2.5f);
		bb_query.get_CD		(bbc,bbd);
		xrc.box_options		(CDB::OPT_FULL_TEST);
		xrc.box_query		(g_pGameLevel->ObjectSpace.GetStaticModel(),bbc,bbd);
		u32	triCount		= xrc.r_count	();
		if (0==triCount)	return;
		CDB::TRI* tris		= g_pGameLevel->ObjectSpace.GetStaticTris();
		sml_collector.clear	();
		sml_collector.add_face_packed_D	(pVerts[pTri->verts[0]],pVerts[pTri->verts[1]],pVerts[pTri->verts[2]],0);
		for (u32 t=0; t<triCount; t++)	{
			CDB::TRI*	T	= tris+xrc.r_begin()[t].id;
			if (T==pTri)	continue;
			sml_collector.add_face_packed_D		(pVerts[T->verts[0]],pVerts[T->verts[1]],pVerts[T->verts[2]],0);
		}
		sml_collector.calc_adjacency	(sml_adjacency);
	}

	// calc face normal
	Fvector	N;
	N.mknormal			(pVerts[pTri->verts[0]],pVerts[pTri->verts[1]],pVerts[pTri->verts[2]]);
	sml_normal.set		(N);

	// build 3D ortho-frustum
	Fmatrix				mView,mRot;
	BuildMatrix			(mView,1/sz,contact_point);
	mRot.rotateZ		(::Random.randF(deg2rad(-20.f),deg2rad(20.f)));
	mView.mulA_43		(mRot);
	sml_clipper.CreateFromMatrix	(mView,FRUSTUM_P_LRTB);

	// create wallmark
	sml_points.clear	();
	sml_fans.clear		();
	RecurseTri			(0,mView);

	// calc sphere
	if (sml_fans.empty())	return;
	Fsphere				bounds;
	{
		Fbox bb;	bb.invalidate();

		for (u32 i=0; i<sml_points.size(); i++)	bb.modify	(sml_points[i].p);
		bb.getsphere					(bounds.P,bounds.R);
	}

	if (bounds.R < 1.f)	
	{
		static_wallmark* W		= static_wm_allocate();
		// search if similar wallmark exists
		wm_slot* slot			= FindSlot	(hShader);
		if (slot){
			MarkVecIt it	=	slot->static_items.begin	();
			MarkVecIt end	=	slot->static_items.end	();
#ifdef XR_PORT
			if (slot->grouped && (xr_light_more&1))	{
				const u32	at		= slot->similar(bounds.P,0.02f);
				if (xr_fast_check==1)	{
					MarkVecIt	k	= it;
					while (k!=end && !k->bounds.P.similar(bounds.P,0.02f))	k++;
					xr_marks_asked++;
					if (u32(k-it)!=at)	xr_marks_wrong++;
				}
				it					+= at;
			}
#endif
			for (; it!=end; it++)	{
				if (it->bounds.P.similar(bounds.P,0.02f)){ // replace
					static_wm_destroy	(it->W);
#ifdef XR_PORT
					using namespace WallmarksEngine;
					if (slot->grouped)	slot->settle(slot->cells[it->cell],now,time_sum);
#endif
					it->bounds			=	bounds;
					it->ttl				=	ps_r__WallmarkTTL;
					it->W				=	W;
#ifdef XR_PORT
					if (slot->grouped)	slot->include(slot->cells[it->cell],*it);
#endif
					return;
				}
			}
		} else {
			slot		= AppendSlot(hShader);
		}

		// no similar - register _new_
		mark						m;
		m.bounds					= bounds;
		m.ttl						= ps_r__WallmarkTTL;
		m.W							= W;
		slot->static_items.push_back(m);
#ifdef XR_PORT
		if (slot->grouped)	slot->enter(slot->static_items.size()-1,WallmarksEngine::now,WallmarksEngine::time_sum);
		forget_faded		();
#endif
	}
}

void CWallmarksEngine::AddStaticWallmark	(CDB::TRI* pTri, const Fvector* pVerts, const Fvector &contact_point, ref_shader hShader, float sz)
{
	// optimization cheat: don't allow wallmarks more than 50 m from viewer/actor
	if (contact_point.distance_to_sqr(Device.vCameraPosition) > _sqr(100.f))	return;

	// Physics may add wallmarks in parallel with rendering
	lock.Enter				();
	AddWallmark_internal	(pTri,pVerts,contact_point,hShader,sz);
	lock.Leave				();
}

void CWallmarksEngine::AddSkeletonWallmark	(const Fmatrix* xf, CKinematics* obj, ref_shader& sh, const Fvector& start, const Fvector& dir, float size)
{	
	if( 0==g_r || ::RImplementation.phase != CRender::PHASE_NORMAL)				return;
	// optimization cheat: don't allow wallmarks more than 50 m from viewer/actor
	if (xf->c.distance_to_sqr(Device.vCameraPosition) > _sqr(50.f))				return;

	VERIFY					(obj&&xf&&(size>EPS_L));
	lock.Enter				();
	obj->AddWallmark		(xf,start,dir,sh,size);
	lock.Leave				();
}

void CWallmarksEngine::AddSkeletonWallmark(intrusive_ptr<CSkeletonWallmark> wm)
{
	if(0==g_r || ::RImplementation.phase != CRender::PHASE_NORMAL) return;

	if (!::RImplementation.val_bHUD)
	{
		lock.Enter			();
		// search if similar wallmark exists
		wm_slot* slot		= FindSlot	(wm->Shader());
		if (0==slot) slot	= AppendSlot(wm->Shader());
		// no similar - register _new_
		slot->skeleton_items.push_back(wm);
#ifdef	DEBUG
		wm->used_in_render	= Device.dwFrame;
#endif
		lock.Leave			();
	}
}

extern float r_ssaDISCARD;
ICF void BeginStream(ref_geom hGeom, u32& w_offset, FVF::LIT*& w_verts, FVF::LIT*& w_start)
{
	w_offset				= 0;
	w_verts					= (FVF::LIT*)RCache.Vertex.Lock	(MAX_TRIS*3,hGeom->vb_stride,w_offset);
	w_start					= w_verts;
}

ICF void FlushStream(ref_geom hGeom, ref_shader shader, u32& w_offset, FVF::LIT*& w_verts, FVF::LIT*& w_start, BOOL bSuppressCull)
{
	u32 w_count					= u32(w_verts-w_start);
	RCache.Vertex.Unlock		(w_count,hGeom->vb_stride);
	if (w_count)			
	{
		RCache.set_Shader		(shader);
		RCache.set_Geometry		(hGeom);
		if (bSuppressCull)		RCache.set_CullMode (CULL_NONE);
		RCache.Render			(D3DPT_TRIANGLELIST,w_offset,w_count/3);
		if (bSuppressCull)		RCache.set_CullMode	(CULL_CCW);
		Device.Statistic->RenderDUMP_WMT_Count += w_count/3;
	}
}

#ifdef XR_PORT
extern ENGINE_API bool	xr_profile;
u32						xr_marks_asked, xr_marks_wrong;
static u32				xr_marks_count, xr_marks_seen, xr_marks_draws, xr_marks_frames;
static u64				xr_marks_ticks;
namespace {
using namespace WallmarksEngine;
// Of up to 64 marks one step of time for all that are out of view and stay; "quiet" has all bits set for these, the others are left as
// they were. On the Vita CFrustum::testSphere_dirty for four planes at once, the same sums; signs are looked at, not compared, as the
// compiler takes vcgtq_f32 apart, and what NEON finds waits in memory until all are done
struct quiet_marks
{
	enum { most = 64 };
	const CFrustum&		F;
#ifdef __ARM_NEON
	float32x4_t			x[3], y[3], z[3], d[3];
	int					fours;
	quiet_marks			(const CFrustum& f) : F(f)
	{
		fours			= (F.p_count+3)/4;
		for (int i=0; i<fours; i++)	{
			float		v[4][4];
			for (int k=0; k<4; k++)	{
				const CFrustum::fplane&	p = F.planes[_min(i*4+k,F.p_count-1)];		// the last ones twice
				v[0][k] = p.n.x; v[1][k] = p.n.y; v[2][k] = p.n.z; v[3][k] = p.d;
			}
			x[i] = vld1q_f32(v[0]); y[i] = vld1q_f32(v[1]); z[i] = vld1q_f32(v[2]); d[i] = vld1q_f32(v[3]);
		}
	}
	// what the least time left would be if all were out of view
	float				operator()	(mark* all, const u32* number, u32 count, float step, u32* quiet) const
	{
		const float32x2_t	dt = vdup_n_f32(step), least = vdup_n_f32(EPS);
		float32x2_t		soonest = vdup_n_f32(flt_max);
		for (u32 k=0; k<count; k++)	{
			mark*			m = all+number[k];
			if (k+4<count)	xr_prefetch(all+number[k+4]);
			const float32x4_t	c = vld1q_f32(&m->bounds.P.x);				// P and R
			const float32x4_t	r = vdupq_lane_f32(vget_high_f32(c),1);
			int32x4_t		out = vdupq_n_s32(0);
			for (int i=0; i<fours; i++)	{
				float32x4_t	a = vmulq_lane_f32(x[i],vget_low_f32(c),0);
				a			= vaddq_f32(a,vmulq_lane_f32(y[i],vget_low_f32(c),1));
				a			= vaddq_f32(a,vmulq_lane_f32(z[i],vget_high_f32(c),0));
				a			= vaddq_f32(a,d[i]);
				out			= vorrq_s32(out,vreinterpretq_s32_f32(vsubq_f32(r,a)));	// below zero: behind this plane
			}
			int32x2_t		one = vorr_s32(vget_low_s32(out),vget_high_s32(out));
			one				= vorr_s32(one,vrev64_s32(one));
			const float32x2_t	was = vld1_dup_f32(&m->ttl), then = vsub_f32(was,dt);
			soonest			= vmin_f32(soonest,then);
			one				= vshr_n_s32(vand_s32(one,vreinterpret_s32_f32(vsub_f32(least,then))),31);	// and more than EPS left
			vst1_lane_f32	(&m->ttl,vbsl_f32(vreinterpret_u32_s32(one),then,was),0);
			vst1_lane_s32	((int*)quiet+k,one,0);
		}
		return			vget_lane_f32(soonest,0);
	}
#else
	quiet_marks			(const CFrustum& f) : F(f)	{}
	float				operator()	(mark* all, const u32* number, u32 count, float step, u32* quiet) const
	{
		float			soonest = flt_max;
		for (u32 k=0; k<count; k++)	{
			mark&			m = all[number[k]];
			const float		then = m.ttl-step;
			soonest			= _min(soonest,then);
			quiet[k]		= !const_cast<CFrustum&>(F).testSphere_dirty(m.bounds.P,m.bounds.R) && then>EPS ? u32(-1) : 0;
			if (quiet[k])	m.ttl = then;
		}
		return			soonest;
	}
#endif
	// surely all of its marks are behind one plane; a centimetre more, as these are other sums
	bool				outside		(const cell& c) const
	{
		const Fvector	at = {(c.lo.x+c.hi.x)*.5f,(c.lo.y+c.hi.y)*.5f,(c.lo.z+c.hi.z)*.5f}, half = {(c.hi.x-c.lo.x)*.5f,(c.hi.y-c.lo.y)*.5f,(c.hi.z-c.lo.z)*.5f};
		for (int i=0; i<F.p_count; i++)	{
			const CFrustum::fplane&	p = F.planes[i];
			if (p.n.x*at.x+p.n.y*at.y+p.n.z*at.z+p.d-(_abs(p.n.x)*half.x+_abs(p.n.y)*half.y+_abs(p.n.z)*half.z)>.01f)	return true;
		}
		return			false;
	}
};
u32				xr_cells_seen, xr_cells_count;

// Those of a slot that are to be drawn or to go, the lowest number first; all others have had this step of time
void	marks_to_do	(wm_slot& slot, const quiet_marks& run, float step, xr_vector<u32>& todo)
{
	todo.clear_not_free	();
	u32				quiet[quiet_marks::most];
	for (u32 k=0; k<slot.cells.size(); k++)	{
		cell&		c	= slot.cells[k];
		if (c.marks.empty())	continue;
		xr_cells_count++;
		if (now-c.since<steps && c.soonest-float(time_sum-c.clock)*1.001f>.01f && run.outside(c))	continue;
		xr_cells_seen++;
		slot.settle		(c,now-1,time_sum-step);
		float		soonest = flt_max;
		for (u32 at=0; at<c.marks.size(); at+=quiet_marks::most)	{
			const u32	count = _min(u32(c.marks.size())-at,u32(quiet_marks::most));
			soonest			= _min(soonest,run(&slot.static_items[0],&c.marks[at],count,step,quiet));
			for (u32 i=0; i<count; i++)	if (!quiet[i])	todo.push_back(c.marks[at+i]);
		}
		c.soonest		= soonest;
		c.since			= now;
		c.clock			= time_sum;
	}
	std::sort		(todo.begin(),todo.end());
}

// "lua check 1": the way it was, on a copy. What it draws and what it leaves shall be the same
struct old_way
{
	xr_vector<mark>	all, drawn;
	void			start	(const wm_slot& slot, float step, float clip)
	{
		all				= slot.static_items;
		drawn.clear		();
		for (u32 i=0; i<all.size(); i++)	all[i].ttl = wm_slot::left(all[i].ttl,slot.cells[all[i].cell].since,now-1);
		for (u32 i=0; i<all.size(); )	{
			mark&		m	= all[i];
			if (RImplementation.ViewBase.testSphere_dirty(m.bounds.P,m.bounds.R))	{
				const float	dst = Device.vCameraPosition.distance_to_sqr(m.bounds.P);
				if (m.bounds.R*m.bounds.R/dst>=clip)	drawn.push_back(m);
				m.ttl		-= 0.1f*step;
			} else
				m.ttl		-= step;
			if (m.ttl<=EPS)	{ m = all.back(); all.pop_back(); } else i++;
		}
	}
	bool			same	(const wm_slot& slot, const xr_vector<mark>& seen) const
	{
		if (seen.size()!=drawn.size() || slot.static_items.size()!=all.size())	return false;
		for (u32 i=0; i<seen.size(); i++)	if (seen[i].W!=drawn[i].W || seen[i].ttl!=drawn[i].ttl)	return false;
		for (u32 i=0; i<all.size(); i++)	{
			const mark&	m	= slot.static_items[i];
			const cell&	c	= slot.cells[m.cell];
			if (m.W!=all[i].W || wm_slot::left(m.ttl,c.since,now)!=all[i].ttl || c.marks[m.place]!=i)	return false;
		}
		return			true;
	}
};
}
#endif

#ifdef XR_PORT
int						xr_marks_ahead	= 0;		// console r__marks_ahead
namespace WallmarksEngine {
	// What ahead_work made: the triangles of all shaders one after the other, and how many each shader has
	xr_vector<FVF::LIT>	made;
	struct made_of		{ wm_slot* slot; u32 first, count; };
	xr_vector<made_of>	made_slots;
	u32					made_seen;
	int					made_light;
}
void CWallmarksEngine::ahead_work	()
{
	const bool	light		= !!(made_light&1);
	const quiet_marks	run	(RImplementation.ViewBase);
	const float	ssaCLIP		= r_ssaDISCARD/4;
	const float	step		= Device.fTimeDelta;
	const float	slower		= 0.1f*step;
	static xr_vector<u32>	todo;
	made_slots.clear_not_free	();
	made_seen				= 0;
	u32			used		= 0;
	lock.Enter				();
	passed[now%steps]		= step;
	now++;
	time_sum				+= step;
	for (u32 s=0; s<marks.size(); s++)	{
		wm_slot*	slot	= marks[s];
		xr_marks_count		+= slot->static_items.size();
		if (slot->static_items.empty())	continue;
		if (light!=slot->grouped)	slot->group(now-1,time_sum-step);
		marks_to_do			(*slot,run,step,todo);
		const made_of	begin = {slot,used,0};
		for (u32 k=0; k<todo.size(); )	{
			const u32	size	= slot->static_items.size();
			if (k+4<todo.size() && todo[k+4]<size)	xr_prefetch(&slot->static_items[todo[k+4]]);
			if (k+2<todo.size() && todo[k+2]<size)	{ const char* next = (const char*)slot->static_items[todo[k+2]].W; xr_prefetch(next); xr_prefetch(next+32); xr_prefetch(next+64); }
			if (k+1<todo.size() && todo[k+1]<size)	{ const char* next = (const char*)slot->static_items[todo[k+1]].W; xr_prefetch(next+96); xr_prefetch(next+128); }
			const u32	i		= todo[k];
			mark&		M		= slot->static_items[i];
			if (RImplementation.ViewBase.testSphere_dirty(M.bounds.P,M.bounds.R))	{
				made_seen++;
				const float	dst	= Device.vCameraPosition.distance_to_sqr(M.bounds.P);
				if (M.bounds.R*M.bounds.R/dst>=ssaCLIP)	{
					if (used+M.W->verts>made.size())	made.resize(_max(used+M.W->verts,u32(made.size()+made.size()/2+3*MAX_TRIS)));
					FVF::LIT*	at	= &made[used];
					static_wm_render	(M.W,M.ttl,at);
					used		+= M.W->verts;
				}
				M.ttl	-= slower;
			} else
				M.ttl	-= step;
			if (M.ttl<=EPS)	{
				static_wm_destroy	(M.W);
				const u32	last	= slot->static_items.size()-1;
				slot->leave			(i);
				if (last!=i && todo.back()==last)	todo.pop_back();
				else							k++;
			} else
				k++;
		}
		made_slots.push_back	(begin);
		made_slots.back().count	= used-begin.first;
	}
	lock.Leave				();
}
void CWallmarksEngine::ahead		()
{
	ahead_end				();				// of a picture that was not drawn
	made_light				= xr_light_more;
	if (!xr_marks_ahead || !(made_light&1) || xr_fast_check==1)	return;
	went					= true;
	xr_beside_go			(beside,[](void* me) { ((CWallmarksEngine*)me)->ahead_work(); },this);
}
void CWallmarksEngine::ahead_end	()
{
	if (went)	xr_beside_end	(beside);
	went					= false;
}
#endif
void CWallmarksEngine::Render()
{
#ifdef XR_PORT
	const bool	made_already	= went;
	ahead_end				();
	u32			made_at			= 0;
	const u64	xr_began		= CPU::QPC();
	const bool	light			= !!(xr_light_more&1);
	const quiet_marks	run		(RImplementation.ViewBase);
#endif
//	if (marks.empty())			return;
	// Projection and xform
	float	_43					= Device.mProject._43;
	Device.mProject._43			-= ps_r__WallmarkSHIFT; 
	RCache.set_xform_world		(Fidentity);
	RCache.set_xform_project	(Device.mProject);

	Fmatrix	mSavedView			= Device.mView;
	Fvector	mViewPos			;
			mViewPos.mad		(Device.vCameraPosition, Device.vCameraDirection,ps_r__WallmarkSHIFT_V);
	Device.mView.build_camera_dir	(mViewPos,Device.vCameraDirection,Device.vCameraTop);
	RCache.set_xform_view		(Device.mView);

	Device.Statistic->RenderDUMP_WM.Begin	();
	Device.Statistic->RenderDUMP_WMS_Count	= 0;
	Device.Statistic->RenderDUMP_WMD_Count	= 0;
	Device.Statistic->RenderDUMP_WMT_Count	= 0;

	float	ssaCLIP				= r_ssaDISCARD/4;

	lock.Enter		();			// Physics may add wallmarks in parallel with rendering
#ifdef XR_PORT
	const float	step			= Device.fTimeDelta;
	if (made_already)	{ xr_marks_seen += made_seen; Device.Statistic->RenderDUMP_WMS_Count += made_seen; }
	else	{
	passed[now%steps]			= step;
	now++;
	time_sum						+= step;
	}
#endif

	for (WMSlotVecIt slot_it=marks.begin(); slot_it!=marks.end(); slot_it++){
		u32			w_offset;
		FVF::LIT	*w_verts, *w_start;
		wm_slot* slot			= *slot_it;	
#ifdef XR_PORT
		const made_of*	M_of	= 0;
		if (made_already)	{ if (made_at<made_slots.size() && made_slots[made_at].slot==slot) M_of = &made_slots[made_at++]; if (!(M_of && M_of->count) && slot->skeleton_items.empty()) continue; }
		else	xr_marks_count	+= slot->static_items.size();
		if (!made_already && light && slot->static_items.empty() && slot->skeleton_items.empty())	continue;
#endif
		BeginStream	(hGeom,w_offset,w_verts,w_start);
		// static wallmarks
#ifdef XR_PORT
		const float	slower		= 0.1f*Device.fTimeDelta;	// visible wallmarks fade much slower
		if (made_already)	{
			for (u32 at=0; M_of && at<M_of->count; )	{
				const u32	room	= MAX_TRIS*3-u32(w_verts-w_start), some = _min(room,M_of->count-at);
				CopyMemory			(w_verts,&made[M_of->first+at],some*sizeof(FVF::LIT));
				w_verts				+= some;
				at					+= some;
				if (at<M_of->count)	{
					FlushStream		(hGeom,slot->shader,w_offset,w_verts,w_start,FALSE);
					BeginStream		(hGeom,w_offset,w_verts,w_start);
				}
			}
		} else {
		if (light!=slot->grouped)	{ if (light) slot->group(now-1,time_sum-step); else slot->ungroup(now-1,time_sum-step); }
		if (light)	{
		static xr_vector<u32>	todo;
		static old_way			old;
		static xr_vector<mark>	seen;
		const bool	check		= xr_fast_check==1;
		if (check)	{ old.start(*slot,step,ssaCLIP); seen.clear(); xr_marks_asked += slot->static_items.size(); }
		marks_to_do				(*slot,run,step,todo);
		for (u32 k=0; k<todo.size(); )	{
			// Most of the time went by waiting for memory: the triangles of the next ones are asked for meanwhile
			const u32	size	= slot->static_items.size();
			if (k+4<todo.size() && todo[k+4]<size)	xr_prefetch(&slot->static_items[todo[k+4]]);
			if (k+2<todo.size() && todo[k+2]<size)	{ const char* next = (const char*)slot->static_items[todo[k+2]].W; xr_prefetch(next); xr_prefetch(next+32); xr_prefetch(next+64); }
			if (k+1<todo.size() && todo[k+1]<size)	{ const char* next = (const char*)slot->static_items[todo[k+1]].W; xr_prefetch(next+96); xr_prefetch(next+128); }
			const u32	i		= todo[k];
			mark&		M		= slot->static_items[i];
			if (RImplementation.ViewBase.testSphere_dirty(M.bounds.P,M.bounds.R))	{
				xr_marks_seen++;
				Device.Statistic->RenderDUMP_WMS_Count++;
				float dst	= Device.vCameraPosition.distance_to_sqr(M.bounds.P);
				float ssa	= M.bounds.R * M.bounds.R / dst;
				if (ssa>=ssaCLIP)	{
					u32 w_count		= u32(w_verts-w_start);
					if ((w_count+M.W->verts)>=(MAX_TRIS*3)){
						FlushStream	(hGeom,slot->shader,w_offset,w_verts,w_start,FALSE);
						BeginStream	(hGeom,w_offset,w_verts,w_start);
					}
					static_wm_render	(M.W,M.ttl,w_verts);
					if (check)	seen.push_back(M);
				}
				M.ttl	-= slower;
			} else
				M.ttl	-= step;
			if (M.ttl<=EPS)	{
				static_wm_destroy	(M.W);
				const u32	last	= slot->static_items.size()-1;
				slot->leave			(i);
				// the last one has its number now and is next, if it is not done already
				if (last!=i && todo.back()==last)	todo.pop_back();
				else							k++;
			} else
				k++;
		}
		if (check && !old.same(*slot,seen))	xr_marks_wrong++;
		}
		}
		if (!made_already && !light)
#endif
		for (MarkVecIt w_it=slot->static_items.begin(); w_it!=slot->static_items.end(); ){
			static_wallmark* W	= w_it->W;
#ifdef XR_PORT
			if (slot->static_items.end()-w_it>4)	xr_prefetch(w_it[4].W);
#endif
			if (RImplementation.ViewBase.testSphere_dirty(w_it->bounds.P,w_it->bounds.R)){
				Device.Statistic->RenderDUMP_WMS_Count++;
				float dst	= Device.vCameraPosition.distance_to_sqr(w_it->bounds.P);
				float ssa	= w_it->bounds.R * w_it->bounds.R / dst;
				if (ssa>=ssaCLIP)	{
					u32 w_count		= u32(w_verts-w_start);
					if ((w_count+W->verts)>=(MAX_TRIS*3)){
						FlushStream	(hGeom,slot->shader,w_offset,w_verts,w_start,FALSE);
						BeginStream	(hGeom,w_offset,w_verts,w_start);
					}
					static_wm_render	(W,w_it->ttl,w_verts);
				}
				w_it->ttl	-= 0.1f*Device.fTimeDelta;	// visible wallmarks fade much slower
			} else {
				w_it->ttl	-= Device.fTimeDelta;
			}
			if (w_it->ttl<=EPS){	
				static_wm_destroy	(W);
				*w_it				= slot->static_items.back();
				slot->static_items.pop_back();
			}else{
				w_it++;
			}
		}
		// Flush stream
#ifdef XR_PORT
		xr_marks_draws			+= (w_verts!=w_start)+!slot->skeleton_items.empty();
#endif
		FlushStream				(hGeom,slot->shader,w_offset,w_verts,w_start,FALSE);	//. remove line if !(suppress cull needed)
#ifdef XR_PORT
		if (light && slot->skeleton_items.empty())	continue;
#endif
		BeginStream				(hGeom,w_offset,w_verts,w_start);

		// dynamic wallmarks
		for (xr_vector<intrusive_ptr<CSkeletonWallmark> >::iterator w_it=slot->skeleton_items.begin(); w_it!=slot->skeleton_items.end(); w_it++){
			intrusive_ptr<CSkeletonWallmark> W	= *w_it;
			if (!W){
				continue	;
			}

#ifdef DEBUG
			if(W->used_in_render != Device.dwFrame)			
			{
				Log("W->used_in_render",W->used_in_render);
				Log("Device.dwFrame",Device.dwFrame);
				VERIFY(W->used_in_render == Device.dwFrame);
			}
#endif

			float dst	= Device.vCameraPosition.distance_to_sqr(W->m_Bounds.P);
			float ssa	= W->m_Bounds.R * W->m_Bounds.R / dst;
			if (ssa>=ssaCLIP){
				Device.Statistic->RenderDUMP_WMD_Count++;
				u32 w_count		= u32(w_verts-w_start);
				if ((w_count+W->VCount())>=(MAX_TRIS*3)){
					FlushStream	(hGeom,slot->shader,w_offset,w_verts,w_start,TRUE);
					BeginStream	(hGeom,w_offset,w_verts,w_start);
				}

				FVF::LIT	*w_save = w_verts;
				try {
					W->Parent()->RenderWallmark	(W,w_verts);
				} catch (...)
				{
					Msg		("! Failed to render dynamic wallmark");
					w_verts = w_save;
				}
			}
			#ifdef	DEBUG
			 W->used_in_render	= u32(-1);
			#endif
		}
		slot->skeleton_items.clear();
		// Flush stream
		FlushStream				(hGeom,slot->shader,w_offset,w_verts,w_start,TRUE);
	}

	lock.Leave();				// Physics may add wallmarks in parallel with rendering
#ifdef XR_PORT
	xr_marks_ticks				+= CPU::QPC()-xr_began;
	if (++xr_marks_frames>=150)	{
		if (xr_profile)	Msg("* [time] bullet marks: %u, %u of them in view, %u of %u cells looked at, %u draws, %.2f ms a frame",xr_marks_count/xr_marks_frames,xr_marks_seen/xr_marks_frames,xr_cells_seen/xr_marks_frames,xr_cells_count/xr_marks_frames,xr_marks_draws/xr_marks_frames,1000.f*xr_marks_ticks/float(CPU::qpc_freq)/xr_marks_frames);
		xr_cells_seen = xr_cells_count = 0;
		xr_marks_count = xr_marks_seen = xr_marks_draws = xr_marks_frames = 0;
		xr_marks_ticks			= 0;
	}
#endif

	// Level-wmarks
	RImplementation.r_dsgraph_render_wmarks	();
	Device.Statistic->RenderDUMP_WM.End		();

	// Projection
	Device.mView				= mSavedView;
	Device.mProject._43			= _43;
	RCache.set_xform_view		(Device.mView);
	RCache.set_xform_project	(Device.mProject);
}
