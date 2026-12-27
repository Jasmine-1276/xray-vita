// Reads and writes the byte format the game's archives and saved games are packed with (known as LZO1X). Written for this port from the
// format alone; no code of the LZO library is in here.
//
// The format: a list of orders. A match copies LENGTH bytes from DISTANCE bytes back. "more" means: 255 for each zero byte, then a last byte.
//   first byte 18..255       that many literals less 17 (only at the very beginning)
//   0000LLLL                 L+3 literals; L=0: 18+more. Only where no literals went directly before, otherwise a match:
//   0000DDSS H               after 1 to 3 literals: 2 bytes from (H<<2)+D+1; after a longer run: 3 bytes from that + 2048
//   0001DLLL low high        L+2 bytes (L=0: 9+more) from 16384 + (D<<14) + (high:low >> 2); a distance of just 16384 is the end
//   001LLLLL low high        L+2 bytes (L=0: 33+more) from (high:low >> 2) + 1
//   LLLDDDSS H               (L >= 2) L+1 bytes from (H<<3)+D+1
// SS, the lowest two bits of a match's first or, where there are three, second byte: that many literals follow the match directly.
#pragma once
#include <string.h>

namespace xr_lz {
typedef unsigned char	byte;
typedef unsigned int	uint;

enum { TABLE_BITS = 14, TABLE_SIZE = 1 << TABLE_BITS, FAR_MOST = 0xBFFF };

inline uint		packed_most		(uint size)		{ return size + size/64 + 19; }

struct Writer {
	byte*	at;
	byte*	low_bits;	// where a match left room for the number of literals after it

	void	more			(uint n)
	{
		for (; n > 255; n -= 255)	*at++ = 0;
		*at++				= (byte)n;
	}
	void	literals		(const byte* from, uint n)
	{
		if (!n)				return;
		if (!low_bits && n <= 238)	*at++ = (byte)(17+n);
		else if (low_bits && n < 4)	*low_bits |= (byte)n;
		else if (n <= 18)			*at++ = (byte)(n-3);
		else						{ *at++ = 0; more(n-18); }
		// in pieces, as the two may be parts of one buffer; "at" is always the lower one then
		for (; n >= 8; n -= 8, at += 8, from += 8)	{ byte t[8]; memcpy(t,from,8); memcpy(at,t,8); }
		for (; n; --n)		*at++ = *from++;
	}
	void	match			(uint distance, uint length)
	{
		if (length <= 8 && distance <= 2048) {
			distance		-= 1;
			low_bits		= at;
			*at++			= (byte)((length-1)<<5 | (distance&7)<<2);
			*at++			= (byte)(distance>>3);
			return;
		}
		uint				kind,most;
		if (distance <= 16384)	{ distance -= 1; kind = 32; most = 33; }
		else					{ distance -= 16384; kind = 16 | (distance>>14)<<3; most = 9; }
		if (length <= most)		*at++ = (byte)(kind | (length-2));
		else					{ *at++ = (byte)kind; more(length-most); }
		low_bits			= at;
		*at++				= (byte)(distance<<2);
		*at++				= (byte)((distance&16383)>>6);
	}
};

// Packs size bytes; the room at "to" has to be packed_most(size). "table" is working memory. The two buffers may overlap if "to" is lower
// than "from" by at least 48 KB + size/64 + 19: what is written never gets nearer to the place it reads than FAR_MOST.
inline uint		pack		(byte* to, const byte* from, uint size, uint table[TABLE_SIZE])
{
	Writer		w			= { to, 0 };
	uint		done		= 0;	// what is written
	if (size > 8) {
		memset				(table,0,TABLE_SIZE*sizeof(uint));
		const uint	last	= size-8;
		for (uint i = 1; i < last; ) {
			uint			now,then;
			memcpy			(&now,from+i,4);
			uint&			place = table[(now*2654435761u)>>(32-TABLE_BITS)];
			uint			k = place;
			place			= i;
			const uint		distance = i-k;
			if (distance <= FAR_MOST)	memcpy(&then,from+k,4);
			else						then = ~now;
			if (then != now) { i += 1 + ((i-done)>>9); continue; }	// faster through what does not pack
			uint			end = i+4, back = i;
			k				+= 4;
			while (end < size && from[end] == from[k])	{ ++end; ++k; }
			while (back > done && back > distance && from[back-1] == from[back-1-distance])	--back;
			const uint		length = end-back, before = back-done;
			// three bytes for a match of four save nothing after a run of literals that itself needs two bytes
			if (length == 4 && distance > 2048 && before > 18)	{ ++i; continue; }
			w.literals		(from+done,before);
			w.match			(distance,length);
			done			= i = end;
			if (i < last)	{ memcpy(&now,from+i-2,4); table[(now*2654435761u)>>(32-TABLE_BITS)] = i-2; }
		}
	}
	w.literals				(from+done,size-done);
	*w.at++ = 17; *w.at++ = 0; *w.at++ = 0;
	return					(uint)(w.at-to);
}

// Unpacks into a room of "room" bytes and returns how many there are. Damaged data never leads outside the two buffers; "whole", if given,
// says whether the end was where it should be.
inline uint		unpack		(byte* to, uint room, const byte* from, uint size, bool* whole = 0)
{
	const byte*				in = from;
	const byte* const		in_end = from+size;
	byte*					out = to;
	byte* const				out_end = to+room;
	uint					before = 0;		// literals directly before: 0, 1-3, or 4 for a longer run
	uint					n;
	if (whole)				*whole = false;

#define XR_LZ_NEED(count)	if ((size_t)(in_end-in) < (size_t)(count)) return (uint)(out-to)
#define XR_LZ_MORE(n,base)	{ n = base; for (;;) { XR_LZ_NEED(1); const uint b = *in++; if (b) { n += b; break; } n += 255; } }
	if (size && *in > 17)	{ n = *in++ - 17; before = n < 4 ? n : 4; goto literals; }
	for (;;) {
		XR_LZ_NEED			(1);
		{
			const uint		t = *in++;
			uint			distance,length,tail;
			if (t >= 64) {
				XR_LZ_NEED	(1);
				length		= (t>>5)+1;
				distance	= (uint(*in++)<<3) + ((t>>2)&7) + 1;
				tail		= t&3;
			} else if (t >= 16) {
				const uint	bits = t >= 32 ? 31 : 7;
				length		= t&bits;
				if (!length)	XR_LZ_MORE(length,bits);
				length		+= 2;
				XR_LZ_NEED	(2);
				const uint	word = in[0] | uint(in[1])<<8;
				in			+= 2;
				distance	= (word>>2)+1;
				tail		= word&3;
				if (t < 32) {
					distance	+= ((t&8)<<11) - 1;
					if (!distance)	{ if (whole) *whole = in == in_end; return (uint)(out-to); }
					distance	+= 16384;
				}
			} else if (before) {
				XR_LZ_NEED	(1);
				length		= before == 4 ? 3 : 2;
				distance	= (uint(*in++)<<2) + (t>>2) + 1 + (before == 4 ? 2048 : 0);
				tail		= t&3;
			} else {
				n			= t;
				if (!n)		XR_LZ_MORE(n,15);
				n			+= 3;
				before		= 4;
				goto		literals;
			}

			if (distance > (size_t)(out-to) || length > (size_t)(out_end-out))	return (uint)(out-to);
			const byte*		k = out-distance;
			byte* const		stop = out+length;
			if (distance >= 8 && (size_t)(out_end-out) >= (size_t)length+8) {
				do { memcpy(out,k,8); out += 8; k += 8; } while (out < stop);
				out			= stop;
			} else if (distance == 1) {
				memset		(out,*k,length);
				out			= stop;
			} else while (out < stop)	*out++ = *k++;

			before			= tail;
			n				= tail;
			if (!n)			continue;
			if (in_end-in >= 4 && out_end-out >= 4)	{ memcpy(out,in,4); in += n; out += n; continue; }
		}
literals:
		if (n > (size_t)(in_end-in) || n > (size_t)(out_end-out))	return (uint)(out-to);
		if (n <= 16 && in_end-in >= 16 && out_end-out >= 16)	memcpy(out,in,16);
		else				memcpy(out,in,n);
		in					+= n;
		out					+= n;
	}
#undef XR_LZ_NEED
#undef XR_LZ_MORE
}
}
