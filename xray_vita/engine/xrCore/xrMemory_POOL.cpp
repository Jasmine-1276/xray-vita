#include "stdafx.h"
#pragma hdrstop

#include "xrMEMORY_POOL.h"
#include "xrMemory_align.h"
#ifdef XR_PORT
#include <pthread.h>
#endif

#ifdef XR_PORT
// The pools never give their sectors back: some 4000 of 16 KB, 70 MB. Each on its own lay wherever the heap had room at that moment, and after
// a few levels no free piece of the heap was larger than 2 MB, with 40 MB free. Now they lie together: in one block taken at the start, of the
// size they reach in any case, and what they need beyond it in blocks of 1 MB.
// 58 MB: what they reached on the Army Warehouses after two levels, since the game's dialogs and characters are kept as text (64 before).
u32		xr_sectors_used			= 0, xr_sectors_blocks = 0;		// for the log
#ifdef __vita__
extern "C" void	xr_area_lasting	(bool on) __attribute__((weak));	// app/spare_memory.cpp, which only the game has
#else
static void	xr_area_lasting		(bool)		{}
#endif
static u8*	xr_sector			(u32 size, u32 offset)
{
	static pthread_mutex_t		lock	= PTHREAD_MUTEX_INITIALIZER;	// pools of all threads
	static u8*					next	= 0;
	static u32					left	= 0;
	pthread_mutex_lock			(&lock);
	const u32	ALL				= (next ? 1024*1024 : 58*1024*1024)-64;		// with the heap's own numbers and the alignment not more than that
	const u32	step			= (size+15)&~15;
	if (left<step)	{
		if (xr_area_lasting)	xr_area_lasting(true);
		next					= (u8*)	xr_aligned_offset_malloc	(ALL,16,offset);
		if (xr_area_lasting)	xr_area_lasting(false);
		left					= next ? ALL : 0;
		xr_sectors_blocks		++;
	}
	xr_sectors_used				+= step;
	u8*			S				= 0;
	if (left>=step)	{ S = next; next += step; left -= step; }
	pthread_mutex_unlock		(&lock);
	return						S;
}
#endif
void	MEMPOOL::block_create	()
{
	// Allocate
	R_ASSERT				(0==list);
#ifdef XR_PORT
	list					= xr_sector	(s_sector,s_offset);
#else
	list					= (u8*)		xr_aligned_offset_malloc	(s_sector,16,s_offset);
#endif

	// Partition
	for (u32 it=0; it<(s_count-1); it++)
	{
		u8*	E				= list + it*s_element;
		*access(E)			= E+s_element;
	}
	*access	(list+(s_count-1)*s_element)	= NULL;
	block_count				++;
}

void	MEMPOOL::_initialize	(u32 _element, u32 _sector, u32 _header)
{
	R_ASSERT		(_element < _sector/2);
	s_sector		= _sector;
	s_element		= _element;
	s_count			= s_sector/s_element;
	s_offset		= _header;
	list			= NULL;
	block_count		= 0;
}
