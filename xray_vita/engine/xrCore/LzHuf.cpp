// Packed archive indices and chunks: xr_huf.h with the engine's memory

#include "stdafx.h"
#pragma hdrstop

#include <io.h>
#include "lzhuf.h"
#include "xr_huf.h"

void _compressLZ	(u8** dest, unsigned* dest_sz, void* src, unsigned src_sz)
{
	std::vector<xr_huf::byte>	packed;
	xr_huf::pack	(packed,src,src_sz);
	*dest_sz		= unsigned(packed.size());
	*dest			= (u8*)xr_malloc(*dest_sz);
	CopyMemory		(*dest,&packed.front(),*dest_sz);
}

void _decompressLZ	(u8** dest, unsigned* dest_sz, void* src, unsigned src_sz)
{
	const unsigned	size = xr_huf::unpacked_size(src,src_sz);
	*dest			= (u8*)xr_malloc(_max(size,1u));
	*dest_sz		= unsigned(xr_huf::unpack(*dest,size,src,src_sz));
}

unsigned _writeLZ	(int hf, void* d, unsigned size)
{
	std::vector<xr_huf::byte>	packed;
	xr_huf::pack	(packed,d,size);
	_write			(hf,&packed.front(),unsigned(packed.size()));
	return			unsigned(packed.size());
}

unsigned _readLZ	(int hf, void* &d, unsigned size)
{
	u8*				data = (u8*)xr_malloc(size);
	_read			(hf,data,size);
	u8*				result;
	unsigned		result_size;
	_decompressLZ	(&result,&result_size,data,size);
	xr_free			(data);
	d				= result;
	return			result_size;
}
