#include "StdAfx.h"
#pragma hdrstop
#pragma warning(push)
#pragma warning(disable:4995)
#ifndef XR_PORT
#include <xmmintrin.h>
#endif // XR_PORT
#pragma warning(pop)

#include "xrCDB.h"

using namespace		CDB;
using namespace		Opcode;

// can you say "barebone"?
#ifndef _MM_ALIGN16
#	define _MM_ALIGN16	__declspec(align(16))
#endif // _MM_ALIGN16

struct	_MM_ALIGN16		vec_t	: public Fvector3	{ 
	float		pad; 
};
static vec_t	vec_c	( float _x, float _y, float _z)	{ vec_t v; v.x=_x;v.y=_y;v.z=_z;v.pad=0; return v; }
struct _MM_ALIGN16		aabb_t	{ 
	vec_t		min;
	vec_t		max;
};
struct _MM_ALIGN16		ray_t	{
	vec_t		pos;
	vec_t		inv_dir;
	vec_t		fwd_dir;
};
struct ray_segment_t {
	float		t_near,t_far;
};

#ifdef XR_PORT
// The boxes of two nodes at once against a ray, in the steps the boxes are kept in. A box is taken a little too large (1 mm and what the numbers' last digits
// may do), so none is missed that the plain way finds; what is hit is still decided by the triangles, tested as ever and in the same order.
// "cdb_quick": 1 this way, 0 the plain one, 2 both, compared.
#ifdef __ARM_NEON
#include <arm_neon.h>
#else
#include <emmintrin.h>
#endif
XRCDB_API int	xr_ray_quick	= 1;
XRCDB_API u32	xr_ray_checks[2];		// compared, different
XRCDB_API void	xr_ray_report	()	{ if (xr_ray_checks[0]) Msg("* [ray] %u rays both ways, %u different",xr_ray_checks[0],xr_ray_checks[1]); xr_ray_checks[0] = xr_ray_checks[1] = 0; }
struct xr_slabs
{
#ifdef __ARM_NEON
	typedef float32x4_t	four;
	static ICF four		load	(const float* p)	{ return vld1q_f32(p); }
#else
	typedef __m128		four;
	static ICF four		load	(const float* p)	{ return _mm_loadu_ps(p); }
#endif
	four	step, start, half, more;		// the middle: center*step-start, to each side: extents*half+more. The fourth place holds the length: 0 to range
	ICF void			set		(const CDB::NODE_SCALE& scale, const Fvector& pos, const Fvector& dir, float range)
	{
		float	a[4],b[4],c[4],d[4];
		for (int i=0; i<3; i++)	{
			const float	inv	= _abs(dir[i])>1e-7f ? 1.f/dir[i] : 1e7f;
			a[i]	= scale.center[i]*inv;	b[i] = pos[i]*inv;
			c[i]	= scale.extents[i]*_abs(inv);	d[i] = 1e-3f*_abs(inv);
		}
		a[3] = 0;	c[3] = 0;	d[3] = range*.5f*1.00001f+1e-3f;	b[3] = -d[3];
		step = load(a);	start = load(b);	half = load(c);	more = load(d);
	}
	ICF void			length	(float range)
	{
		const float	h	= range*.5f*1.00001f+1e-3f;
#ifdef __ARM_NEON
		start	= vsetq_lane_f32(-h,start,3);	more = vsetq_lane_f32(h,more,3);
#else
		float	b[4],d[4];	_mm_storeu_ps(b,start);	_mm_storeu_ps(d,more);	b[3] = -h;	d[3] = h;	start = load(b);	more = load(d);
#endif
	}
	// how much of the ray is in each box: below 0 none of it
	ICF void			test	(const CDB::NODE& A, const CDB::NODE& B, s32& inA, s32& inB) const
	{
#ifdef __ARM_NEON
		const int16x8_t	na	= vld1q_s16(A.center), nb = vld1q_s16(B.center);
		const four	ca	= vmlaq_f32(vnegq_f32(start),vcvtq_f32_s32(vmovl_s16(vget_low_s16(na))),step);
		const four	cb	= vmlaq_f32(vnegq_f32(start),vcvtq_f32_s32(vmovl_s16(vget_low_s16(nb))),step);
		const four	ea	= vmlaq_f32(more,vcvtq_f32_u32(vmovl_u16(vreinterpret_u16_s16(vget_low_s16(vextq_s16(na,na,3))))),half);
		const four	eb	= vmlaq_f32(more,vcvtq_f32_u32(vmovl_u16(vreinterpret_u16_s16(vget_low_s16(vextq_s16(nb,nb,3))))),half);
		const four	fa	= vsubq_f32(ca,ea), ta = vaddq_f32(ca,ea), fb = vsubq_f32(cb,eb), tb = vaddq_f32(cb,eb);
		const float32x2_t	from	= vpmax_f32(vpmax_f32(vget_low_f32(fa),vget_high_f32(fa)),vpmax_f32(vget_low_f32(fb),vget_high_f32(fb)));
		const float32x2_t	to		= vpmin_f32(vpmin_f32(vget_low_f32(ta),vget_high_f32(ta)),vpmin_f32(vget_low_f32(tb),vget_high_f32(tb)));
		const u64	both	= vget_lane_u64(vreinterpret_u64_f32(vsub_f32(to,from)),0);
		inA = s32(both);	inB = s32(both>>32);
#else
		inA = one(A);	inB = one(B);
	}
	ICF s32				one		(const CDB::NODE& N) const
	{
		const __m128i	n	= _mm_loadu_si128((const __m128i*)N.center), z = _mm_setzero_si128();
		const four	c	= _mm_sub_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_srai_epi32(_mm_unpacklo_epi16(z,n),16)),step),start);
		const four	e	= _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_srli_si128(n,6),z)),half),more);
		float	f[4],t[4];	_mm_storeu_ps(f,_mm_sub_ps(c,e));	_mm_storeu_ps(t,_mm_add_ps(c,e));
		const float	in	= _min(_min(t[0],t[1]),_min(t[2],t[3]))-_max(_max(f[0],f[1]),_max(f[2],f[3]));
		return	in<0.f?-1:0;
#endif
	}
};
#endif
ICF u32&	uf			(float &x)	{ return (u32&)x; }
ICF BOOL	isect_fpu	(const Fvector& min, const Fvector& max, const ray_t &ray, Fvector& coord)
{
	Fvector				MaxT;
	MaxT.x=MaxT.y=MaxT.z=-1.0f;
	BOOL Inside			= TRUE;

	// Find candidate planes.
	if(ray.pos[0] < min[0]) {
		coord[0]	= min[0];
		Inside		= FALSE;
		if(uf(ray.inv_dir[0]))	MaxT[0] = (min[0] - ray.pos[0]) * ray.inv_dir[0]; // Calculate T distances to candidate planes
	} else if(ray.pos[0] > max[0]) {
		coord[0]	= max[0];
		Inside		= FALSE;
		if(uf(ray.inv_dir[0]))	MaxT[0] = (max[0] - ray.pos[0]) * ray.inv_dir[0]; // Calculate T distances to candidate planes
	}
	if(ray.pos[1] < min[1]) {
		coord[1]	= min[1];
		Inside		= FALSE;
		if(uf(ray.inv_dir[1]))	MaxT[1] = (min[1] - ray.pos[1]) * ray.inv_dir[1]; // Calculate T distances to candidate planes
	} else if(ray.pos[1] > max[1]) {
		coord[1]	= max[1];
		Inside		= FALSE;
		if(uf(ray.inv_dir[1]))	MaxT[1] = (max[1] - ray.pos[1]) * ray.inv_dir[1]; // Calculate T distances to candidate planes
	}
	if(ray.pos[2] < min[2]) {
		coord[2]	= min[2];
		Inside		= FALSE;
		if(uf(ray.inv_dir[2]))	MaxT[2] = (min[2] - ray.pos[2]) * ray.inv_dir[2]; // Calculate T distances to candidate planes
	} else if(ray.pos[2] > max[2]) {
		coord[2]	= max[2];
		Inside		= FALSE;
		if(uf(ray.inv_dir[2]))	MaxT[2] = (max[2] - ray.pos[2]) * ray.inv_dir[2]; // Calculate T distances to candidate planes
	}

	// Ray ray.pos inside bounding box
	if(Inside)		{
		coord		= ray.pos;
		return		true;
	}

	// Get largest of the maxT's for final choice of intersection
	u32 WhichPlane = 0;
	if	(MaxT[1] > MaxT[0])				WhichPlane = 1;
	if	(MaxT[2] > MaxT[WhichPlane])	WhichPlane = 2;

	// Check final candidate actually inside box (if max < 0)
	if(uf(MaxT[WhichPlane])&0x80000000) return false;

	if  (0==WhichPlane)	{	// 1 & 2
		coord[1] = ray.pos[1] + MaxT[0] * ray.fwd_dir[1];
		if((coord[1] < min[1]) || (coord[1] > max[1]))	return false;
		coord[2] = ray.pos[2] + MaxT[0] * ray.fwd_dir[2];
		if((coord[2] < min[2]) || (coord[2] > max[2]))	return false;
		return true;
	}
	if (1==WhichPlane)	{	// 0 & 2
		coord[0] = ray.pos[0] + MaxT[1] * ray.fwd_dir[0];
		if((coord[0] < min[0]) || (coord[0] > max[0]))	return false;
		coord[2] = ray.pos[2] + MaxT[1] * ray.fwd_dir[2];
		if((coord[2] < min[2]) || (coord[2] > max[2]))	return false;
		return true;
	}
	if (2==WhichPlane)	{	// 0 & 1
		coord[0] = ray.pos[0] + MaxT[2] * ray.fwd_dir[0];
		if((coord[0] < min[0]) || (coord[0] > max[0]))	return false;
		coord[1] = ray.pos[1] + MaxT[2] * ray.fwd_dir[1];
		if((coord[1] < min[1]) || (coord[1] > max[1]))	return false;
		return true;
	}
	return false;
}

#ifndef XR_PORT	// the port has no SSE and always takes the plain C++ path
// turn those verbose intrinsics into something readable.
#define loadps(mem)			_mm_load_ps((const float * const)(mem))
#define storess(ss,mem)		_mm_store_ss((float * const)(mem),(ss))
#define minss				_mm_min_ss
#define maxss				_mm_max_ss
#define minps				_mm_min_ps
#define maxps				_mm_max_ps
#define mulps				_mm_mul_ps
#define subps				_mm_sub_ps
#define rotatelps(ps)		_mm_shuffle_ps((ps),(ps), 0x39)	// a,b,c,d -> b,c,d,a
#define muxhps(low,high)	_mm_movehl_ps((low),(high))		// low{a,b,c,d}|high{e,f,g,h} = {c,d,g,h}


static const float flt_plus_inf = -logf(0);	// let's keep C and C++ compilers happy.
static const float _MM_ALIGN16
	ps_cst_plus_inf	[4]	=	{  flt_plus_inf,  flt_plus_inf,  flt_plus_inf,  flt_plus_inf },
	ps_cst_minus_inf[4]	=	{ -flt_plus_inf, -flt_plus_inf, -flt_plus_inf, -flt_plus_inf };

ICF BOOL isect_sse			(const aabb_t &box, const ray_t &ray, float &dist)	{
	// you may already have those values hanging around somewhere
	const __m128
		plus_inf	= loadps(ps_cst_plus_inf),
		minus_inf	= loadps(ps_cst_minus_inf);

	// use whatever's apropriate to load.
	const __m128
		box_min		= loadps(&box.min),
		box_max		= loadps(&box.max),
		pos			= loadps(&ray.pos),
		inv_dir		= loadps(&ray.inv_dir);

	// use a div if inverted directions aren't available
	const __m128 l1 = mulps(subps(box_min, pos), inv_dir);
	const __m128 l2 = mulps(subps(box_max, pos), inv_dir);

	// the order we use for those min/max is vital to filter out
	// NaNs that happens when an inv_dir is +/- inf and
	// (box_min - pos) is 0. inf * 0 = NaN
	const __m128 filtered_l1a = minps(l1, plus_inf);
	const __m128 filtered_l2a = minps(l2, plus_inf);

	const __m128 filtered_l1b = maxps(l1, minus_inf);
	const __m128 filtered_l2b = maxps(l2, minus_inf);

	// now that we're back on our feet, test those slabs.
	__m128 lmax = maxps(filtered_l1a, filtered_l2a);
	__m128 lmin = minps(filtered_l1b, filtered_l2b);

	// unfold back. try to hide the latency of the shufps & co.
	const __m128 lmax0 = rotatelps(lmax);
	const __m128 lmin0 = rotatelps(lmin);
	lmax = minss(lmax, lmax0);
	lmin = maxss(lmin, lmin0);

	const __m128 lmax1 = muxhps(lmax,lmax);
	const __m128 lmin1 = muxhps(lmin,lmin);
	lmax = minss(lmax, lmax1);
	lmin = maxss(lmin, lmin1);

	const BOOL ret = _mm_comige_ss(lmax, _mm_setzero_ps()) & _mm_comige_ss(lmax,lmin);

	storess		(lmin, &dist);
	//storess	(lmax, &rs.t_far);

	return  ret;
}
#endif // XR_PORT

template <bool bUseSSE, bool bCull, bool bFirst, bool bNearest>
class _MM_ALIGN16	ray_collider
{
public:
	COLLIDER*		dest;
	TRI*			tris;
	Fvector*		verts;
	
	ray_t			ray;
	float			rRange;
	float			rRange2;

	IC void			_init		(COLLIDER* CL, Fvector* V, TRI* T, const Fvector& C, const Fvector& D, float R)
	{
		dest			= CL;
		tris			= T;
		verts			= V;
		ray.pos.set		(C);
		ray.inv_dir.set	(1.f,1.f,1.f).div(D);
		ray.fwd_dir.set	(D);
		rRange			= R;
		rRange2			= R*R;
		if (!bUseSSE)	{
			// for FPU - zero out inf
			if (_abs(D.x)>flt_eps){}	else ray.inv_dir.x=0;
			if (_abs(D.y)>flt_eps){}	else ray.inv_dir.y=0;
			if (_abs(D.z)>flt_eps){}	else ray.inv_dir.z=0;
		}
	}

	// fpu
	ICF BOOL		_box_fpu	(const Fvector& bCenter, const Fvector& bExtents, Fvector& coord)
	{
		Fbox		BB;
		BB.min.sub	(bCenter,bExtents);
		BB.max.add	(bCenter,bExtents);
        return 		isect_fpu	(BB.min,BB.max,ray,coord);
	}
	// sse
	ICF BOOL		_box_sse	(const Fvector& bCenter, const Fvector& bExtents, float&  dist )
	{
		aabb_t		box;
		box.min.sub (bCenter,bExtents);	box.min.pad = 0;
		box.max.add	(bCenter,bExtents); box.max.pad = 0;
#ifdef XR_PORT
		return		FALSE;	// never called: ray_query() picks bUseSSE=false
#else
        return 		isect_sse	(box,ray,dist);
#endif // XR_PORT
	}
	
	IC bool			_tri		(u32* p, float& u, float& v, float& range)
	{
		Fvector edge1, edge2, tvec, pvec, qvec;
		float	det,inv_det;
		
		// find vectors for two edges sharing vert0
		Fvector&			p0	= verts[ p[0] ];
		Fvector&			p1	= verts[ p[1] ];
		Fvector&			p2	= verts[ p[2] ];
		edge1.sub			(p1, p0);
		edge2.sub			(p2, p0);
		// begin calculating determinant - also used to calculate U parameter
		// if determinant is near zero, ray lies in plane of triangle
		pvec.crossproduct	(ray.fwd_dir, edge2);
		det = edge1.dotproduct(pvec);
		if (bCull)
		{						
			if (det < EPS)  return false;
			tvec.sub(ray.pos, p0);						// calculate distance from vert0 to ray origin
			u = tvec.dotproduct(pvec);					// calculate U parameter and test bounds
			if (u < 0.f || u > det) return false;
			qvec.crossproduct(tvec, edge1);				// prepare to test V parameter
			v = ray.fwd_dir.dotproduct(qvec);			// calculate V parameter and test bounds
			if (v < 0.f || u + v > det) return false;
			range = edge2.dotproduct(qvec);				// calculate t, scale parameters, ray intersects triangle
			inv_det = 1.0f / det;
			range	*= inv_det;
			u		*= inv_det;
			v		*= inv_det;
		}
		else
		{			
			if (det > -EPS && det < EPS) return false;
			inv_det = 1.0f / det;
			tvec.sub(ray.pos, p0);						// calculate distance from vert0 to ray origin
			u = tvec.dotproduct(pvec)*inv_det;			// calculate U parameter and test bounds
			if (u < 0.0f || u > 1.0f)    return false;
			qvec.crossproduct(tvec, edge1);				// prepare to test V parameter
			v = ray.fwd_dir.dotproduct(qvec)*inv_det;	// calculate V parameter and test bounds
			if (v < 0.0f || u + v > 1.0f) return false;
			range = edge2.dotproduct(qvec)*inv_det;		// calculate t, ray intersects triangle
		}
		return true;
	}
	
	void			_prim		(DWORD prim)
	{
		float	u,v,r;
		if (!_tri(tris[prim].verts, u, v, r))	return;
		if (r<=0 || r>rRange)					return;
		
		if (bNearest)	
		{
			if (dest->r_count())	
			{
				RESULT& R = *dest->r_begin();
				if (r<R.range)	{
					R.id		= prim;
					R.range		= r;
					R.u			= u;
					R.v			= v;
					R.verts	[0]	= verts[tris[prim].verts[0]];
					R.verts	[1]	= verts[tris[prim].verts[1]];
					R.verts	[2]	= verts[tris[prim].verts[2]];
					R.dummy		= tris[prim].dummy;
					rRange		= r;
					rRange2		= r*r;
				}
			} else {
				RESULT& R	= dest->r_add();
				R.id		= prim;
				R.range		= r;
				R.u			= u;
				R.v			= v;
				R.verts	[0]	= verts[tris[prim].verts[0]];
				R.verts	[1]	= verts[tris[prim].verts[1]];
				R.verts	[2]	= verts[tris[prim].verts[2]];
				R.dummy		= tris[prim].dummy;
				rRange		= r;
				rRange2		= r*r;
			}
		} else {
			RESULT& R	= dest->r_add();
			R.id		= prim;
			R.range		= r;
			R.u			= u;
			R.v			= v;
			R.verts	[0]	= verts[tris[prim].verts[0]];
			R.verts	[1]	= verts[tris[prim].verts[1]];
			R.verts	[2]	= verts[tris[prim].verts[2]];
			R.dummy		= tris[prim].dummy;
#ifdef XR_PORT
			if (!bFirst && dest->ray_solid && dest->ray_solid[tris[prim].material])	{ rRange = r; rRange2 = r*r; }
#endif
		}
	}
#ifdef XR_PORT
	const NODE*		nodes;
	const NODE_SCALE*	scale;

	// as _stab below, the boxes tested by xr_slabs: a node comes in when its box is hit
	void			_quick		(const NODE* node, xr_slabs& S)
	{
		for (;;)	{
			const u32	l0	= node->link[0], l1 = node->link[1];
			const NODE*	A	= nodes+(l0>>1);
			const NODE*	B	= nodes+(l1>>1);
			if (!((l0|l1)&1))	{
				s32		inA,inB;
				S.test			(*A,*B,inA,inB);
				if ((inA&inB)<0)	return;
				if (inA<0)			{ node = B; continue; }
				if (inB<0)			{ node = A; continue; }
				if (!(A->link[0]&1))	xr_prefetch(nodes+(A->link[0]>>1));
				if (!(A->link[1]&1))	xr_prefetch(nodes+(A->link[1]>>1));
				if (!bFirst && !bNearest && dest->ray_solid)	{
					const Fvector&	C	= scale->center;
					const float	d	= float(int(A->center[0])-int(B->center[0]))*C.x*ray.fwd_dir.x + float(int(A->center[1])-int(B->center[1]))*C.y*ray.fwd_dir.y
									+ float(int(A->center[2])-int(B->center[2]))*C.z*ray.fwd_dir.z;
					if (d>0.f)		std::swap(A,B);
				}
				const float	before	= rRange;
				_quick			(A,S);
				if (bFirst && dest->r_count())	return;
				if (!bFirst && rRange<before)	{	// nearer now: is the other box still within reach?
					S.length	(rRange);
					S.test		(*B,*B,inA,inB);
					if (inB<0)		return;
				}
				node	= B;
				continue;
			}
			// one of them, or both, is a triangle
			s32			inA = 0, inB = 0;
			if (l0&1)	{
				const float	before	= rRange;
				_prim			(l0>>1);
				if (!bFirst && rRange<before)	S.length(rRange);
			} else {
				S.test			(*A,*A,inA,inB);
				if (inA>=0)		_quick(A,S);
			}
			if (bFirst && dest->r_count())	return;
			if (l1&1)	{
				const float	before	= rRange;
				_prim			(l1>>1);
				if (!bFirst && rRange<before)	S.length(rRange);
				return;
			}
			S.test				(*B,*B,inA,inB);
			if (inB<0)			return;
			node	= B;
		}
	}
	void			_begin		(const NODE* node)
	{
		if (!xr_ray_quick)	{ _stab(node); return; }
		const float	range	= rRange;
		xr_slabs	S;	S.set(*scale,ray.pos,ray.fwd_dir,rRange);
		s32			a,b;
		S.test		(*node,*node,a,b);
		if (a>=0)	_quick(node,S);
		if (xr_ray_quick==2)	{
			const int	count	= dest->r_count();
			xr_vector<RESULT>	quick;	quick.assign(dest->r_begin(),dest->r_begin()+count);
			const float	end		= rRange;
			dest->r_clear	();	rRange = range;	rRange2 = range*range;
			_stab		(node);
			__atomic_add_fetch(&xr_ray_checks[0],1,__ATOMIC_RELAXED);
			if (count!=dest->r_count() || end!=rRange || (count && memcmp(&*quick.begin(),dest->r_begin(),count*sizeof(RESULT))))
				if (__atomic_add_fetch(&xr_ray_checks[1],1,__ATOMIC_RELAXED)<20)
					Msg	("! [ray] differs: %d and %d hits, to %f and %f",count,dest->r_count(),end,rRange);
		}
	}

	void			_stab		(const NODE* node)
#else
	void			_stab		(const AABBNoLeafNode* node)
#endif
	{
		// Actual ray/aabb test
		if (bUseSSE)			{
			// use SSE
			float		d;
#ifndef XR_PORT
			if (!_box_sse((Fvector&)node->mAABB.mCenter,(Fvector&)node->mAABB.mExtents,d))	return;
#endif
			if (d>rRange)																	return;
		} else {
			// use FPU
			Fvector		P;
#ifdef XR_PORT
			Fvector		C,E;
			scale->box	(*node,C,E);
			if (!_box_fpu(C,E,P))															return;
#else
			if (!_box_fpu((Fvector&)node->mAABB.mCenter,(Fvector&)node->mAABB.mExtents,P))	return;
#endif
			if (P.distance_to_sqr(ray.pos)>rRange2)											return;
		}
		
#ifdef XR_PORT
		if (!(node->link[0]&1))	xr_prefetch(nodes+(node->link[0]>>1));
		if (!(node->link[1]&1))	xr_prefetch(nodes+(node->link[1]>>1));
#endif
		// 1st chield
#ifdef XR_PORT
		if (!bFirst && !bNearest && dest->ray_solid && !(node->link[0]&1) && !(node->link[1]&1))	{
			// the nearer one first: a solid triangle in it may spare the other
			const NODE&	A	= nodes[node->link[0]>>1];
			const NODE&	B	= nodes[node->link[1]>>1];
			const Fvector&	S	= scale->center;
			const float	d	= float(int(A.center[0])-int(B.center[0]))*S.x*ray.fwd_dir.x + float(int(A.center[1])-int(B.center[1]))*S.y*ray.fwd_dir.y
							+ float(int(A.center[2])-int(B.center[2]))*S.z*ray.fwd_dir.z;
			_stab		(d<=0.f?&A:&B);
			_stab		(d<=0.f?&B:&A);
			return;
		}
		if (node->link[0]&1)	_prim	(node->link[0]>>1);
		else					_stab	(nodes+(node->link[0]>>1));
#else
		if (node->HasLeaf())	_prim	(node->GetPrimitive());
		else					_stab	(node->GetPos());
#endif
		
		// Early exit for "only first"
		if (bFirst && dest->r_count())														return;
		
		// 2nd chield
#ifdef XR_PORT
		if (node->link[1]&1)	_prim	(node->link[1]>>1);
		else					_stab	(nodes+(node->link[1]>>1));
#else
		if (node->HasLeaf2())	_prim	(node->GetPrimitive2());
		else					_stab	(node->GetNeg());
#endif
	}
};

void	COLLIDER::ray_query	(const MODEL *m_def, const Fvector& r_start,  const Fvector& r_dir, float r_range)
{
	m_def->syncronize		();

	// Get nodes
#ifdef XR_PORT
	const NODE*	N			= m_def->nodes;
#else
	const AABBNoLeafTree* T = (const AABBNoLeafTree*)m_def->tree->GetTree();
	const AABBNoLeafNode* N = T->GetNodes();
#endif
	r_clear					();
	
	#ifndef XR_PORT
	if (CPU::ID.feature&_CPU_FEATURE_SSE)	{
		// SSE
		// Binary dispatcher
		if (ray_mode&OPT_CULL)		{
			if (ray_mode&OPT_ONLYFIRST)		{
				if (ray_mode&OPT_ONLYNEAREST)		{
					ray_collider<true,true,true,true>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._stab(N);
				} else {
					ray_collider<true,true,true,false>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._stab(N);
				}
			} else {
				if (ray_mode&OPT_ONLYNEAREST)		{
					ray_collider<true,true,false,true>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._stab(N);
				} else {
					ray_collider<true,true,false,false>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._stab(N);
				}
			}
		} else {
			if (ray_mode&OPT_ONLYFIRST)		{
				if (ray_mode&OPT_ONLYNEAREST)		{
					ray_collider<true,false,true,true>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._stab(N);
				} else {
					ray_collider<true,false,true,false>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._stab(N);
				}
			} else {
				if (ray_mode&OPT_ONLYNEAREST)		{
					ray_collider<true,false,false,true>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._stab(N);
				} else {
					ray_collider<true,false,false,false>	RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._stab(N);
				}
			}
		}
	} else
#endif // XR_PORT
	{
		// FPU
		// Binary dispatcher
		if (ray_mode&OPT_CULL)		{
			if (ray_mode&OPT_ONLYFIRST)		{
				if (ray_mode&OPT_ONLYNEAREST)		{
					ray_collider<false,true,true,true>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._begin(N);
				} else {
					ray_collider<false,true,true,false>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._begin(N);
				}
			} else {
				if (ray_mode&OPT_ONLYNEAREST)		{
					ray_collider<false,true,false,true>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._begin(N);
				} else {
					ray_collider<false,true,false,false>	RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._begin(N);
#ifdef XR_PORT
					ray_end	= RC.rRange;
#endif
				}
			}
		} else {
			if (ray_mode&OPT_ONLYFIRST)		{
				if (ray_mode&OPT_ONLYNEAREST)		{
					ray_collider<false,false,true,true>		RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._begin(N);
				} else {
					ray_collider<false,false,true,false>	RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._begin(N);
				}
			} else {
				if (ray_mode&OPT_ONLYNEAREST)		{
					ray_collider<false,false,false,true>	RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._begin(N);
				} else {
					ray_collider<false,false,false,false>	RC;
					RC._init(this,m_def->verts,m_def->tris,r_start,r_dir,r_range);
					XR_NODES(RC);
					RC._begin(N);
				}
			}
		}
	}
}

