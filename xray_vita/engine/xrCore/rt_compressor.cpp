#include "stdafx.h"
#pragma hdrstop

#include "xr_lz.h"

static __declspec(thread) u32	rtc_table	[xr_lz::TABLE_SIZE];

void	rtc_initialize	()
{
}

u32		rtc_csize		(u32 in)
{
	VERIFY			(in);
	return			xr_lz::packed_most(in);
}

// Packs what lies at the end of a buffer into its beginning. pack() reads at most 48 KB behind the place it is at, and has written at most
// 1/64 more than it has read. So with this gap between the two it never reads what it has written over.
u32		rtc_gap			(u32 src_len)	{ return src_len/16 + (64u<<10); }
u32		rtc_pack_inside	(void* buffer, u32 src_len)
{
	u8*		at			= (u8*)buffer + rtc_gap(src_len);
	return				rtc_compress(buffer,rtc_csize(src_len),at,src_len);
}

u32		rtc_compress	(void *dst, u32 dst_len, const void* src, u32 src_len)
{
	VERIFY			(dst_len>=rtc_csize(src_len));
	return			xr_lz::pack((u8*)dst,(const u8*)src,src_len,rtc_table);
}
u32		rtc_decompress	(void *dst, u32 dst_len, const void* src, u32 src_len)
{
	bool			whole;
	const u32		size = xr_lz::unpack((u8*)dst,dst_len,(const u8*)src,src_len,&whole);
	if (!whole)		Msg("! Packed data is damaged: %u of %u bytes could be read",size,dst_len);
	return			size;
}
