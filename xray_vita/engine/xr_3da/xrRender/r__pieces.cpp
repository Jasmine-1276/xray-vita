#include "stdafx.h"
// For the PC test: which of the drawn pieces have no pixel in the finished picture, and what kind of test would have found them
// before drawing ("hidden" in tests/game_pc.cpp, with XR_PIECES=1). The drawing half is in d3d9_gl.cpp.
#if defined(XR_PORT) && !defined(__vita__)
#include "../Fmesh.h"
#include "FTreeVisual.h"
#include <map>
#include <set>
#include <string>

struct xr_piece_cost { unsigned draws, triangles, pixels, blended_pixels; bool blend, test; };
extern bool	xr_pieces_on;
extern int	xr_piece_now;		// -1: each draw counts as one piece
void		xr_pieces_begin		();
void		xr_pieces_end		(std::vector<xr_piece_cost>& costs, std::vector<int>& owner, std::vector<float>& depth, std::vector<unsigned>& colour, int& w, int& h);
int			xr_piece_new		();

int			xr_pieces_wanted;	// frames to count; -1: check the method
struct piece { IRender_Visual* V; Fmatrix M; bool moving; const char* kind; };
static std::map<int,piece>			pieces;
static std::set<IRender_Visual*>	skipped;
bool		xr_pieces_keep;		// the lists are drawn again
static const char*					kind_now;

void	xr_pieces_kind	(const char* kind)	{ kind_now = kind; }
bool	xr_piece_begin	(IRender_Visual* V, const Fmatrix* M)
{
	if (!xr_pieces_on)							return true;
	if (!M && skipped.count(V))					return false;
	const int	id	= xr_pieces_on ? xr_piece_new() : -1;
	piece		p	= {V, M?*M:Fidentity, M!=0, kind_now};
	pieces[id]		= p;
	xr_piece_now	= id;
	return true;
}
void	xr_piece_end	()	{ xr_piece_now = -1; }

// The nearest depth of a box and its place in the picture (0..1). false: reaches behind the camera
static bool	project		(const piece& p, float& x0, float& y0, float& x1, float& y1, float& z)
{
	Fbox	B	= p.V->vis.box;
	if (p.moving)	B.xform(p.M);
	const Fmatrix&	X	= Device.mFullTransform;
	x0=y0=z=1e9f; x1=y1=-1e9f;
	for (int k=0; k<8; k++)	{
		const float	a=k&1?B.max.x:B.min.x, b=k&2?B.max.y:B.min.y, c=k&4?B.max.z:B.min.z;
		const float	cz=a*X._13+b*X._23+c*X._33+X._43, cw=a*X._14+b*X._24+c*X._34+X._44;
		if (cz<EPS)	return false;
		const float	sx=(a*X._11+b*X._21+c*X._31+X._41)/cw*.5f+.5f, sy=.5f-(a*X._12+b*X._22+c*X._32+X._42)/cw*.5f;
		x0=_min(x0,sx); x1=_max(x1,sx); y0=_min(y0,sy); y1=_max(y1,sy); z=_min(z,cz/cw);
	}
	return true;
}
struct grid {			// the farthest depth in each cell
	int w,h; std::vector<float> d;
	grid(const std::vector<float>& full, int W, int H, int w_, int h_) : w(w_), h(h_), d(w_*h_,0.f) {
		for (int y=0; y<H; y++) for (int x=0; x<W; x++)	{ float& c=d[y*h/H*w+x*w/W]; c=_max(c,full[y*W+x]); }
	}
	bool hides(float x0, float y0, float x1, float y1, float z) const {
		const int a=clampr(iFloor(x0*w),0,w-1), b=clampr(iFloor(x1*w),0,w-1), c=clampr(iFloor(y0*h),0,h-1), e=clampr(iFloor(y1*h),0,h-1);
		for (int y=c; y<=e; y++) for (int x=a; x<=b; x++)	if (z<=d[y*w+x])	return false;
		return true;
	}
};
struct total { unsigned n, draws, tris; void add(const xr_piece_cost& c) { n++; draws+=c.draws; tris+=c.triangles; } };

void	xr_pieces_start	()	{ pieces.clear(); xr_piece_now = -1; kind_now = "other"; xr_pieces_begin(); }
void	xr_pieces_show	()
{
	std::vector<xr_piece_cost> costs; std::vector<int> owner; std::vector<float> depth; std::vector<unsigned> colour; int W=0,H=0;
	xr_pieces_end		(costs,owner,depth,colour,W,H);
	if (!W)	{ Msg("[pieces] nothing drawn"); return; }
	// Depth of solid level geometry alone; elsewhere one can see through
	std::vector<float>	walls(depth.size(),1.f);
	std::vector<int>	solid(costs.size(),0);
	total				wall = {};
	for (auto& i : pieces)	{
		const u32 T = i.second.V->Type;
		if (!i.second.moving && T!=MT_TREE_ST && T!=MT_TREE_PM && !costs[i.first].test && !costs[i.first].blend && costs[i.first].pixels)
			solid[i.first] = 1, wall.add(costs[i.first]);
	}
	for (size_t k=0; k<owner.size(); k++)	if (owner[k]>=0 && solid[owner[k]])	walls[k] = depth[k];
	const int			sizes[4][2] = {{64,64},{120,68},{240,136},{W,H}};
	std::vector<grid>	of_all, of_walls;
	for (int k=0; k<4; k++)	{ of_all.push_back(grid(depth,W,H,sizes[k][0],sizes[k][1])); of_walls.push_back(grid(walls,W,H,sizes[k][0],sizes[k][1])); }

	if (getenv("XR_PIECES") && atoi(getenv("XR_PIECES"))>1)	for (size_t id=0; id<costs.size(); id++)	{	// each one that is drawn
		auto at = pieces.find(int(id));	if (at==pieces.end() || !costs[id].draws) continue;
		const piece&	i	= at->second;	Fvector P; i.M.transform_tiny(P,i.V->vis.sphere.P); if (!i.moving) P = i.V->vis.sphere.P;
		Msg	("[piece] %s type %d moving %d triangles %u pixels %u blended %u at %.1f m radius %.1f",i.kind,i.V->Type,i.moving,costs[id].triangles,costs[id].pixels,costs[id].blended_pixels,P.distance_to(Device.vCameraPosition),i.V->vis.sphere.R);
	}
	extern int	xr_see_off;
	if (!xr_see_off)	{	// r__see.cpp: what it left out, and what would have been visible of that
		static Fvector	was;
		unsigned		drawn=0,tris=0,out=0,out_tris=0,hidden=0,missing=0,pixels=0,most=0;
		IRender_Visual*	worst = 0;
		for (size_t id=0; id<costs.size(); id++)	{
			const xr_piece_cost& c = costs[id]; if (!c.draws) continue;
			auto at = pieces.find(int(id));
			if (at!=pieces.end() && !xr_strcmp(at->second.kind,"left out"))	{
				const unsigned p = c.pixels+c.blended_pixels;
				out += c.draws; out_tris += c.triangles; pixels += p; missing += p!=0; if (p>most) { most = p; worst = at->second.V; }
			} else	{ drawn += c.draws; tris += c.triangles; if (!c.pixels && !c.blended_pixels)	hidden += c.draws; }
		}
		Msg	("[see] frame %u moved %.2f looking %.2f %.2f: drawn %u (%u hidden) %u triangles, left out %u, %u triangles; missing %u pieces %u pixels, at most %u",Device.dwFrame,
			was.distance_to(Device.vCameraPosition),Device.vCameraDirection.x,Device.vCameraDirection.z,drawn,hidden,tris,out,out_tris,missing,pixels,most);
		if (most>400)	Msg("[see]    worst: type %d radius %.1f at %.1f m, tested %d frames ago, in view for %d, partly %d, back %d",worst->Type,worst->vis.sphere.R,worst->vis.sphere.P.distance_to(Device.vCameraPosition),Device.dwFrame-worst->xr_see.tested,Device.dwFrame-worst->xr_see.since,worst->xr_see.partly,worst->xr_see.back);
		was				= Device.vCameraPosition;
		pieces.clear	();
		return;
	}
	struct row { total all, hidden, now, caught[8]; unsigned wrong[8], behind, few; };
	std::map<std::string,row>	rows;
	for (size_t id=0; id<costs.size(); id++)	{
		const xr_piece_cost&	c = costs[id];
		if (!c.draws)	continue;
		auto			at	= pieces.find(int(id));
		std::string		kind= "not pieces (grass, flat trees, sky, effects)";
		if (at!=pieces.end())	{
			const u32	T	= at->second.V->Type;
			kind		= at->second.kind;
			if (kind=="level")	kind = at->second.moving ? "moving" : T==MT_TREE_ST||T==MT_TREE_PM ? "trees, bushes" : c.test ? "level, holes in texture" : "level, solid";
		}
		row&			r	= rows[kind];
		r.all.add		(c);
		const bool		hidden = !c.pixels && !c.blended_pixels;
		if (hidden)		r.hidden.add(c);
		else if (c.pixels+c.blended_pixels<16)	r.few++;
		if (at==pieces.end())	continue;
		float			x0,y0,x1,y1,z;
		const bool		front = project(at->second,x0,y0,x1,y1,z);
		if (!front)		{ if (hidden) r.behind++; continue; }
		for (int k=0; k<8; k++)	if ((k<4?of_walls[k]:of_all[k-4]).hides(x0,y0,x1,y1,z))	{ if (hidden) r.caught[k].add(c); else r.wrong[k]++; }
		Fbox			B = at->second.V->vis.box;	if (at->second.moving)	B.xform(at->second.M);
		if (hidden && !RImplementation.HOM.visible(B))	r.now.add(c);
	}
	Msg	("[pieces] camera %.1f %.1f %.1f, looking %.2f %.2f %.2f; visible walls and ground: %u pieces, %u triangles",VPUSH(Device.vCameraPosition),VPUSH(Device.vCameraDirection),wall.n,wall.tris);
	for (auto& i : rows)	{
		const row& r = i.second;
		Msg	("[pieces] %-44s all %u %u %u hidden %u %u %u stale %u %u %u few %u around %u",i.first.c_str(),r.all.n,r.all.draws,r.all.tris,r.hidden.n,r.hidden.draws,r.hidden.tris,r.now.n,r.now.draws,r.now.tris,r.few,r.behind);
		for (int k=0; k<8; k++)	Msg("[pieces]    by %s %dx%d: %u %u %u, wrongly %u",k<4?"walls":"all",sizes[k&3][0],sizes[k&3][1],r.caught[k].n,r.caught[k].draws,r.caught[k].tris,r.wrong[k]);
	}
	pieces.clear		();
}
// Draws the level, then again without what was hidden: the picture has to stay the same
void	xr_pieces_check	()
{
	std::vector<xr_piece_cost> c1,c2; std::vector<int> o1,o2; std::vector<float> d1,d2; std::vector<unsigned> p1,p2; int W=0,H=0;
	xr_pieces_keep		= true;
	std::vector<unsigned>	p0;
	for (int pass=-2; pass<2; pass++)	{	// the first one resets the keys by which the lists are sorted, the second shows what differs anyway
		Device.Clear		();
		xr_pieces_start		();
		xr_pieces_kind		("level");
		RImplementation.r_dsgraph_render_graph	(0,false);
		xr_pieces_end		(pass>0?c2:c1,pass>0?o2:o1,pass>0?d2:d1,pass>0?p2:p1,W,H);
		if (pass==-1)	p0 = p1;
		if (!pass)	for (auto& i : pieces)	if (!i.second.moving && !c1[i.first].pixels && !c1[i.first].blended_pixels)	skipped.insert(i.second.V);
	}
	size_t	colours=0, depths=0, anyway=0;
	for (size_t k=0; k<p0.size(); k++)	anyway += p0[k]!=p1[k];
	for (size_t k=0; k<p1.size() && k<p2.size(); k++)	colours += p1[k]!=p2[k], depths += d1[k]!=d2[k];
	Msg	("[pieces] check: %u pieces, again without %u hidden ones: %u pieces; %u of %u pixels differ, %u depths; between two full ones %u pixels",c1.size(),skipped.size(),c2.size(),unsigned(colours),unsigned(p1.size()),unsigned(depths),unsigned(anyway));
	// Whose pixels changed, by piece of the first picture
	std::map<int,unsigned>	lost;
	for (size_t k=0; k<p1.size() && k<p2.size(); k++)	if (p1[k]!=p2[k] || d1[k]!=d2[k])	lost[o1[k]]++;
	unsigned shown=0;
	for (auto& i : lost)	if (i.second>200 && shown++<12)
		Msg("[pieces]    %u changed pixels had piece %d: blend %d test %d pixels %u blended %u",i.second,i.first,i.first<0?0:c1[i.first].blend,i.first<0?0:c1[i.first].test,i.first<0?0:c1[i.first].pixels,i.first<0?0:c1[i.first].blended_pixels);
	skipped.clear		();
	pieces.clear		();
	xr_pieces_keep		= false;
	Device.Clear		();
}
#endif
