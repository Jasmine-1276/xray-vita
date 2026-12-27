#include "stdafx.h"
#pragma hdrstop

#include "xrMemory_align.h"
#include <malloc.h>
#include <stdint.h>

// Memory whose address plus "offset" can be divided by "alignment". The C library's block is a little larger; where it begins is noted
// directly before the address given out, at whatever address that is, so the note is copied, not read as a pointer.

#ifdef XR_PORT
#	define XR_MSIZE			malloc_usable_size
void (*xr_out_of_memory)(size_t size) = 0;	// the app says how full memory is
#else
#	define XR_MSIZE			_msize
#endif

static void*	block_of		(void* given)
{
	void*		block;
	memcpy						(&block,(u8*)given-sizeof(block),sizeof(block));
	return						block;
}

void* __stdcall	xr_aligned_offset_malloc	(size_t size, size_t alignment, size_t offset)
{
	const size_t	extra	= sizeof(void*)+alignment-1;
	void*			block	= size+extra>size ? malloc(size+extra) : 0;
	if (!block) {
#ifdef XR_PORT
		if (xr_out_of_memory)	xr_out_of_memory	(size);
#endif
		return					0;
	}
	uintptr_t		at		= (uintptr_t)block+sizeof(void*)+offset;
	at						= (at+alignment-1) & ~(uintptr_t)(alignment-1);
	void*			given	= (void*)(at-offset);
	memcpy						((u8*)given-sizeof(block),&block,sizeof(block));
	return						given;
}

void* __stdcall	xr_aligned_malloc			(size_t size, size_t alignment)
{
	return						xr_aligned_offset_malloc	(size,alignment,0);
}

void __stdcall	xr_aligned_free				(void* given)
{
	if (given)					free	(block_of(given));
}

u32 __stdcall	xr_aligned_msize			(void* given)
{
	if (!given)					return 0;
	void*			block	= block_of(given);
	return						u32(XR_MSIZE(block) - ((u8*)given-(u8*)block));
}

void* __stdcall	xr_aligned_offset_realloc	(void* given, size_t size, size_t alignment, size_t offset)
{
	if (!given)					return xr_aligned_offset_malloc	(size,alignment,offset);
	if (!size)					{ xr_aligned_free(given); return 0; }
	void*			larger	= xr_aligned_offset_malloc	(size,alignment,offset);
	if (!larger)				return 0;	// the old one stays
	const size_t	old		= xr_aligned_msize	(given);
	memcpy						(larger,given,old<size ? old : size);
	xr_aligned_free				(given);
	return						larger;
}

void* __stdcall	xr_aligned_realloc			(void* given, size_t size, size_t alignment)
{
	return						xr_aligned_offset_realloc	(given,size,alignment,0);
}
