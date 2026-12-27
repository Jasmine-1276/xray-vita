#ifndef _LOCAL_RAND
#define _LOCAL_RAND

/*
u32 dwRandSeed;
IC u32 dwfRandom(u32 dwRange)
{
	u32 dwResult;
	__asm {
		mov     eax,dwRange						_eax		= dwRange
		imul    edx,dwRandSeed,08088405H		
		inc     edx								
		mov     dwRandSeed,edx					dwRandSeed	= (dwRandSeed * 08088405H)+1
		mul     edx								return		(u64(dwRange) * u64(dwRandSeed)) >> 32
		mov     dwResult,edx					
	}
	return(dwResult);
}
*/

class CRandom
{
private:
	volatile	s32		holdrand;
public:
	CRandom()			: holdrand(1)				{};
	CRandom(s32 _seed)	: holdrand(_seed)			{};

	IC 	void	seed	(s32 val)					{ holdrand=val;	}
	IC 	s32		maxI	()							{ return 32767;	}

#ifdef XR_PORT
	static s32&		xr_fixed_state	();		// below: with "-fixed" the common Random has its own numbers in each thread
	bool			xr_fixed_mine	() const;
	static void		xr_fixed_drawn	(void* by);	// xrcore_port.cpp: "-rand FROM TO" logs who draws in these frames
	ICN	s32		randI	()							{ const bool mine = xr_fixed_mine(); if (mine) xr_fixed_drawn(__builtin_return_address(0)); volatile s32& h = mine ? xr_fixed_state() : holdrand; return(((h = h * 214013L + 2531011L) >> 16) & 0x7fff); }
#else
    ICN	s32		randI	()							{ return(((holdrand = holdrand * 214013L + 2531011L) >> 16) & 0x7fff); }
#endif
	IC 	s32		randI	(s32 max)					{ VERIFY(max);  return randI()%max; }
	IC 	s32		randI	(s32 min, s32 max)			{ return min+randI(max-min); }
	IC 	s32		randIs	(s32 range)					{ return randI(-range,range); }
	IC 	s32		randIs	(s32 range, s32 offs)		{ return offs+randIs(range); }

	IC 	float	maxF	()							{ return 32767.f;	}
	IC 	float	randF	()							{ return float(randI())/maxF();	}
	IC 	float	randF	(float max)					{ return randF()*max; }
	IC 	float	randF	(float min,float max)		{ return min+randF(max-min); }
	IC 	float	randFs	(float range)				{ return randF(-range,range); }
	IC 	float	randFs	(float range, float offs)	{ return offs+randFs(range); }
};

XRCORE_API extern CRandom	Random;
#ifdef XR_PORT
extern XRCORE_API int			xr_fixed;				// FTimer.h
XRCORE_API extern __thread s32	xr_fixed_rand;
IC s32&		CRandom::xr_fixed_state	()			{ return xr_fixed_rand; }
IC bool		CRandom::xr_fixed_mine	() const	{ return xr_fixed && this==&Random; }
IC void		xr_fixed_seed			(u32 frame, u32 part)	{ if (xr_fixed) xr_fixed_rand = s32(frame*2654435761u+part*40503u+12345u); }
// Particle systems update on several cores (xrGame/ParticlesObject.cpp). Each has random numbers of its own then, set for the
// thread while it updates; everything else draws from Random as before.
XRCORE_API extern __thread CRandom*	xr_random_local;
IC CRandom&		xr_random		()	{ return xr_random_local ? *xr_random_local : Random; }
// What particle systems share while they update on several cores: the effect lists, made and deleted models, the level's ray picks
XRCORE_API extern volatile bool		xr_particles_parallel;
XRCORE_API void	xr_particles_lock	();
XRCORE_API void	xr_particles_unlock	();
struct xr_particles_guard { xr_particles_guard() { xr_particles_lock(); } ~xr_particles_guard() { xr_particles_unlock(); } };
#endif

#endif