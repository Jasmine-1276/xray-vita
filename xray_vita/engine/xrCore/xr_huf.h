#pragma once
// The packed form of archive indices and of packed chunks: repeats within the last 4 KB, written with a code tree that adapts to what was
// sent before (the format is known as LZHUF). Written for this port from the format; the engine and the converter share it.
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <vector>

namespace xr_huf {

typedef unsigned char byte;

enum {
	WINDOW		= 4096,
	LONGEST		= 60,
	SHORTEST	= 3,
	SYMBOLS		= 256+LONGEST-SHORTEST+1,	// a byte, or a repeat of 3..60 bytes
	NODES		= SYMBOLS*2-1,
	ROOT		= NODES-1,
	FULL		= 0x4000					// uses counted before all counts are halved
};

// The nodes stand in the order of their use, so the two below one parent are always neighbours: "kid" and kid+1
struct tree {
	unsigned	used[NODES+1];
	int			kid	[NODES];				// a leaf has NODES + its symbol
	int			up	[NODES+SYMBOLS];		// the parent of a node; for NODES + symbol: its leaf

	void own(int node, int what)			// puts a leaf's symbol, or a pair, below this node
	{
		kid[node]			= what;
		up[what]			= node;
		if (what<NODES)		up[what+1] = node;
	}
	// The leaves are in place: joins two and two, each pair put behind all that are used no more than it is
	void join()
	{
		for (int pair=0, count=SYMBOLS; count<NODES; pair+=2, count++) {
			const unsigned	sum = used[pair]+used[pair+1];
			const int		at = int(std::upper_bound(used,used+count,sum)-used);
			std::memmove	(used+at+1,used+at,(count-at)*sizeof(used[0]));
			std::memmove	(kid+at+1,kid+at,(count-at)*sizeof(kid[0]));
			used[at]		= sum;
			kid[at]			= pair;
		}
		for (int i=0; i<NODES; i++)	own(i,kid[i]);
		used[NODES]			= ~0u;
		up[ROOT]			= -1;
	}
	tree()
	{
		for (int s=0; s<SYMBOLS; s++)	{ used[s] = 1; kid[s] = NODES+s; }
		join();
	}
	void halve()
	{
		int leaves = 0;
		for (int i=0; i<NODES; i++)
			if (kid[i]>=NODES)	{ const unsigned u = used[i]; const int k = kid[i]; used[leaves] = (u+1)/2; kid[leaves++] = k; }
		join();
	}
	void count(int symbol)
	{
		if (used[ROOT]==FULL)	halve();
		for (int node=up[NODES+symbol]; node>=0; node=up[node]) {
			// the last of those used as often may be counted up without breaking the order; it changes places with this one
			int last = node;
			while (used[last+1]==used[node])	last++;
			used[last]++;
			if (last!=node) {
				const int a = kid[node], b = kid[last];
				own(last,a);
				own(node,b);
				node = last;
			}
		}
	}
};

// The upper six bits of a distance: 1 code of 3 bits, 3 of 4 bits, 8 of 5, 12 of 6, 24 of 7, 16 of 8, counted through
struct far_code { int bits, how_many; };
static const far_code far_codes[6] = { {3,1}, {4,3}, {5,8}, {6,12}, {7,24}, {8,16} };

struct bit_reader {
	const byte	*at, *end;
	unsigned	held, left;
	bool		dry;
	bit_reader(const byte* from, const byte* to) : at(from), end(to), held(0), left(0), dry(false) {}
	int bit()
	{
		if (!left) {
			if (at==end)	{ dry = true; return 0; }
			held = *at++;	left = 8;
		}
		return (held>>--left)&1;
	}
	int bits(int n)			{ int v = 0; while (n--) v = v*2+bit(); return v; }
};

inline unsigned unpacked_size(const void* packed, size_t size)
{
	const byte* p = (const byte*)packed;
	return size<4 ? 0 : p[0] | p[1]<<8 | p[2]<<16 | unsigned(p[3])<<24;
}

// The first "want" bytes of what was packed. Less than that is returned if the data ends early.
inline size_t unpack(void* to, size_t want, const void* packed, size_t size)
{
	byte*			out = (byte*)to;
	size_t			n = 0;
	if (size<4)		return 0;
	bit_reader		in((const byte*)packed+4,(const byte*)packed+size);
	tree			codes;
	while (n<want) {
		int			at = codes.kid[ROOT];
		while (at<NODES)	at = codes.kid[at+in.bit()];
		if (in.dry)	return n;
		const int	symbol = at-NODES;
		codes.count	(symbol);
		if (symbol<256)	{ out[n++] = byte(symbol); continue; }

		int			code = in.bits(far_codes[0].bits), first = 0, value = 0;
		for (int k=0; k<6; k++) {
			if (code-first<far_codes[k].how_many)	{ value += code-first; break; }
			value	+= far_codes[k].how_many;
			first	= (first+far_codes[k].how_many)*2;
			code	= code*2+in.bit();
		}
		const size_t back = size_t((value&63)<<6 | in.bits(6))+1;
		if (in.dry)	return n;
		size_t		length = std::min(size_t(symbol-256+SHORTEST),want-n);
		for (; length && back>n; length--, n++)	out[n] = ' ';		// what stands before the beginning
		for (; length; length--, n++)			out[n] = out[n-back];
	}
	return n;
}

struct bit_writer {
	std::vector<byte>&	out;
	unsigned			held, count;
	bit_writer(std::vector<byte>& o) : out(o), held(0), count(0) {}
	void bit(int b)			{ held = held*2+b; if (++count==8) { out.push_back(byte(held)); held = count = 0; } }
	void bits(int v, int n)	{ while (n--) bit((v>>n)&1); }
	void end()				{ while (count) bit(0); }
};

inline void pack(std::vector<byte>& out, const void* from, size_t size)
{
	const byte*			src = (const byte*)from;
	out.clear			();
	out.reserve			(size/2+16);
	for (int k=0; k<4; k++)	out.push_back(byte(size>>(8*k)));
	if (!size)			return;

	const int			KEYS = 4096, TRIES = 64, REACH = WINDOW-LONGEST;
	std::vector<int>	newest(KEYS,-1), before(WINDOW,-1);			// places with the same three bytes, by a hash
	auto				key = [src](size_t i) { return ((src[i]<<16 | src[i+1]<<8 | src[i+2])*0x9E3779B1u)>>20; };
	auto				remember = [&](size_t i) { if (i+2<size) { int& n = newest[key(i)]; before[i%WINDOW] = n; n = int(i); } };

	bit_writer			w(out);
	tree				codes;
	auto				send = [&](int symbol) {
		byte			way[NODES];
		int				n = 0;
		for (int node=codes.up[NODES+symbol]; node!=ROOT; node=codes.up[node])	way[n++] = byte(node&1);	// a pair starts at an even place
		while (n)		w.bit(way[--n]);
		codes.count		(symbol);
	};
	for (size_t i=0; i<size; ) {
		const size_t	most = std::min(size_t(LONGEST),size-i);
		size_t			best = 0, back = 0;
		if (most>=SHORTEST) {
			int			p = newest[key(i)];
			for (int t=0; t<TRIES && p>=0 && i-p<=size_t(REACH); t++) {
				if (!best || src[p+best]==src[i+best]) {
					size_t	l = 0;
					while (l<most && src[p+l]==src[i+l])	l++;
					if (l>best)	{ best = l; back = i-p; if (l==most) break; }
				}
				const int	next = before[p%WINDOW];
				if (next>=p)	break;
				p			= next;
			}
		}
		if (best<SHORTEST)	{ send(src[i]); best = 1; }
		else {
			send			(int(best)-SHORTEST+256);
			int				value = int(back-1)>>6, first = 0;
			for (int k=0; k<6; k++) {
				if (value<far_codes[k].how_many)	{ w.bits(first+value,far_codes[k].bits); break; }
				value		-= far_codes[k].how_many;
				first		= (first+far_codes[k].how_many)*2;
			}
			w.bits			(int(back-1)&63,6);
		}
		for (; best; best--)	remember(i++);
	}
	w.end();
}

}	// namespace xr_huf
