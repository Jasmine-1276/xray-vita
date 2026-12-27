#include "stdafx.h"
#include "xrStripify.h"

// Orders the triangles of a small mesh (grass) so that the GPU finds more of their vertices in its cache. Written for this port.

struct xr_vertex_cache	// the last so many different vertices, the oldest goes first
{
	xr_vector<int>		held;
	u32					next;
			xr_vertex_cache	(int size) : next(0)	{ held.assign(size,-1); }
	bool	has				(int v) const	{ return std::find(held.begin(),held.end(),v)!=held.end(); }
	bool	use				(int v)			// true if it was not there
	{
		if (has(v))			return false;
		held[next]			= v;
		next				= (next+1)%held.size();
		return				true;
	}
};

int xrSimulate (xr_vector<u16> &indices, int iCacheSize )
{
	xr_vertex_cache			C(iCacheSize);
	int						count = 0;
	for (u32 i=0; i<indices.size(); i++)	count += C.use(indices[i]);
	return					count;
}

// "perturb": which old vertex each new one is; the new ones are numbered as they are first used
void xrStripify		(xr_vector<u16> &indices, xr_vector<u16> &perturb, int iCacheSize)
{
	const u32				faces	= indices.size()/3;
	xr_vector<u16>			result;
	xr_vector<u8>			done;		done.assign(faces,0);
	xr_vector<int>			open;		open.assign(perturb.size(),0);	// faces still to come at each vertex
	xr_vertex_cache			C(iCacheSize);
	for (u32 i=0; i<indices.size(); i++)	open[indices[i]]++;
	result.reserve			(indices.size());
	for (u32 n=0; n<faces; n++) {
		// the face with the most vertices in the cache; among those, one whose vertices are soonest done with
		int					best = -1, best_value = 0;
		for (u32 f=0; f<faces; f++) {
			if (done[f])	continue;
			int				value = 0;
			for (u32 k=0; k<3; k++) {
				const int	v = indices[f*3+k];
				value		+= (C.has(v) ? 1000 : 0) - open[v];
			}
			if (best<0 || value>best_value)	{ best = int(f); best_value = value; }
		}
		done[best]			= 1;
		for (u32 k=0; k<3; k++) {
			const u16		v = indices[best*3+k];
			C.use			(v);
			open[v]--;
			result.push_back(v);
		}
	}

	xr_vector<int>			number;		number.assign(perturb.size(),-1);
	u16						next	= 0;
	for (u32 i=0; i<result.size(); i++) {
		int&				at = number[result[i]];
		if (at<0)			{ at = next; perturb[next++] = result[i]; }
		indices[i]			= u16(at);
	}
	for (u32 v=0; v<number.size(); v++)		if (number[v]<0)	perturb[next++] = u16(v);
}
