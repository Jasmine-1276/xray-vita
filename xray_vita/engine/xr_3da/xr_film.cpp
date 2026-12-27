// The player of the game's films: see platform/include/xr_film.h. The caller gives the time, which follows the sound.
#include "stdafx.h"
#pragma hdrstop
#include "xr_film.h"
#include "xr_film_file.h"
#include "../xrCore/stream_reader.h"

u32 xr_film_filter = 1;			// "r_film_filter", the options menu's "Movie scaling": 1 bilinear, 0 nearest neighbour

CTheoraSurface::CTheoraSurface		() : file(0), sizes(0), w(16), h(16), as_w(16), as_h(16), rate(1), scale(1), count(0), largest(0), next(0), start(0), playing(FALSE), looped(FALSE), decoder(0), failed(false), frame(0) {}
CTheoraSurface::~CTheoraSurface		()
{
	if (decoder)					xr_film_close(decoder);
	if (file)						FS.r_close(file);
	xr_free							(sizes);
	xr_free							(frame);
}
BOOL CTheoraSurface::Load			(const char* name)
{
	file							= FS.rs_open_window(0,name,256*1024);
	if (!file)						return FALSE;
	xr_film_head					head;
	if (file->length()<sizeof(head))	return FALSE;
	file->r							(&head,sizeof(head));
	if (memcmp(head.mark,"XFM1",4) || !head.w || !head.h || (head.w|head.h)&15 || !head.as_w || !head.as_h || !head.rate || !head.scale || !head.count || head.count>(file->length()-sizeof(head))/4)	return FALSE;
	w = head.w; h = head.h; as_w = head.as_w; as_h = head.as_h; rate = head.rate; scale = head.scale; count = head.count; largest = head.largest;
	sizes							= xr_alloc<u32>(count);
	file->r							(sizes,count*4);
	u32								left = file->length()-file->tell();
	for (u32 i=0; i<count; i++)		{ if (sizes[i]>left || sizes[i]>largest) return FALSE; left -= sizes[i]; }
	return							TRUE;
}
void CTheoraSurface::rewind			()
{
	file->seek						(sizeof(xr_film_head)+count*4);
	next							= 0;
}
void CTheoraSurface::Play			(BOOL _looped, u32 time)
{
	playing = TRUE; looped = _looped; start = time;
	if (next)						rewind();
}
bool CTheoraSurface::open			()
{
	if (!decoder && !failed)		{
		if (xr_film_busy())			return false;		// the film before this one is not gone yet: the next frame tries again
		frame						= xr_alloc<u8>(largest);
		decoder						= xr_film_open(w,h,largest);
		failed						= !decoder;
		Msg							("* [film] %ux%u, %u frames, %.1f s%s",w,h,count,float(count)*scale/rate,failed?": cannot be played":"");
	}
	return							!!decoder;
}
BOOL CTheoraSurface::Update			(u32 time)
{
	if (!playing)					return FALSE;
	u64								now = u64(time-start)*rate/(u64(scale)*1000);
	if (int(time-start)<0)			now = 0;
	if (now>=count)	{
		if (!looped)				{ playing = FALSE; return FALSE; }
		start						= time;
		now							= 0;
		rewind						();
	}
	if (!open())					return FALSE;
	bool							fresh = false;
	for (; next<=now; next++)		{		// each frame builds on the one before it
		file->r						(frame,sizes[next]);
		fresh						|= xr_film_decode(decoder,frame,sizes[next]);
	}
	return							fresh;
}
const void* CTheoraSurface::picture	()	{ return xr_film_picture(decoder); }
