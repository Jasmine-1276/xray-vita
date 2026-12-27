/* Vita port: four and two numbers at a time.
 * On the Vita the instructions are named one by one: with + and * on vector types GCC does not use NEON (it flushes the
 * smallest numbers to zero, so it needs -ffast-math) but takes the vectors apart, which is slower than no vectors at all. */
#ifndef XR_VEC_H
#define XR_VEC_H
#ifdef __ARM_NEON
#include <arm_neon.h>
typedef float32x4_t xr_v4;
typedef float32x2_t xr_v2;
#define xr_load4(p)	vld1q_f32(p)
#define xr_load2(p)	vld1_f32(p)
#define xr_store4(p,v)	vst1q_f32(p,v)
#define xr_store2(p,v)	vst1_f32(p,v)
#define xr_set4(f)	vdupq_n_f32(f)
#define xr_set2(f)	vdup_n_f32(f)
#define xr_mul4(a,b)	vmulq_f32(a,b)
#define xr_mul2(a,b)	vmul_f32(a,b)
#define xr_madd4(s,a,b)	vmlaq_f32(s,a,b)	/* s+a*b */
#define xr_madd2(s,a,b)	vmla_f32(s,a,b)
#define xr_add4(a,b)	vaddq_f32(a,b)
static inline float xr_sum4 (xr_v4 v)	{ float32x2_t d = vadd_f32(vget_low_f32(v),vget_high_f32(v)); return vget_lane_f32(vpadd_f32(d,d),0); }
static inline float xr_sum42 (xr_v4 v, xr_v2 w)	/* all six */
{ float32x2_t d = vadd_f32(vadd_f32(vget_low_f32(v),vget_high_f32(v)),w); return vget_lane_f32(vpadd_f32(d,d),0); }
#else
typedef float xr_v4 __attribute__((vector_size(16)));
typedef float xr_v2 __attribute__((vector_size(8)));
typedef float xr_u4 __attribute__((vector_size(16),aligned(4),may_alias));
typedef float xr_u2 __attribute__((vector_size(8),aligned(4),may_alias));
#define xr_load4(p)	((xr_v4)*(const xr_u4*)(p))
#define xr_load2(p)	((xr_v2)*(const xr_u2*)(p))
#define xr_store4(p,v)	(*(xr_u4*)(p) = (v))
#define xr_store2(p,v)	(*(xr_u2*)(p) = (v))
static inline xr_v4 xr_set4 (float f)	{ xr_v4 v = {f,f,f,f}; return v; }
static inline xr_v2 xr_set2 (float f)	{ xr_v2 v = {f,f}; return v; }
#define xr_mul4(a,b)	((a)*(b))
#define xr_mul2(a,b)	((a)*(b))
#define xr_madd4(s,a,b)	((s)+(a)*(b))
#define xr_madd2(s,a,b)	((s)+(a)*(b))
#define xr_add4(a,b)	((a)+(b))
static inline float xr_sum4 (xr_v4 v)	{ return (v[0]+v[2])+(v[1]+v[3]); }
static inline float xr_sum42 (xr_v4 v, xr_v2 w)	{ return (v[0]+v[2]+w[0])+(v[1]+v[3]+w[1]); }
#endif
#endif
