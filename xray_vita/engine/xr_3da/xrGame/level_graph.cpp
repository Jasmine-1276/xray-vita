////////////////////////////////////////////////////////////////////////////
//	Module 		: level_graph.cpp
//	Created 	: 02.10.2001
//  Modified 	: 11.11.2003
//	Author		: Oles Shihkovtsov, Dmitriy Iassenev
//	Description : Level graph
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "level_graph.h"
#if defined(XR_PORT) && !defined(AI_COMPILER)
#	include "ai_space.h"
#endif
#include "profiler.h"

LPCSTR LEVEL_GRAPH_NAME = "level.ai";

#ifdef AI_COMPILER
CLevelGraph::CLevelGraph		(LPCSTR filename)
#else
CLevelGraph::CLevelGraph		()
#endif
{
#ifndef AI_COMPILER
#ifdef DEBUG
	sh_debug.create				("debug\\ai_nodes","$null");
#endif
	string_path					file_name;
	FS.update_path				(file_name,"$level$",LEVEL_GRAPH_NAME);
#else
	string256					file_name;
	strconcat					(file_name,filename,LEVEL_GRAPH_NAME);
#endif
	m_reader					= FS.r_open	(file_name);

	// m_header & data
	m_header					= (CHeader*)m_reader->pointer();
	R_ASSERT					(header().version() == XRAI_CURRENT_VERSION);
	m_reader->advance			(sizeof(CHeader));
	m_nodes						= (CVertex*)m_reader->pointer();
	m_row_length				= iFloor((header().box().max.z - header().box().min.z)/header().cell_size() + EPS_L + 1.5f);
	m_column_length				= iFloor((header().box().max.x - header().box().min.x)/header().cell_size() + EPS_L + 1.5f);
	m_access_mask.assign		(header().vertex_count(),true);
	unpack_xz					(vertex_position(header().box().max),m_max_x,m_max_z);

#ifdef DEBUG
#	ifndef AI_COMPILER
		m_current_level_id		= -1;
		m_current_actual		= false;
		m_current_center		= Fvector().set(flt_max,flt_max,flt_max);
		m_current_radius		= Fvector().set(flt_max,flt_max,flt_max);
#	endif
#endif
}

CLevelGraph::~CLevelGraph		()
{
	FS.r_close					(m_reader);
}

#ifdef XR_PORT
int	xr_map_search	= 1;		// "g_map_search 0": looks at every point of the level, as the original does (0.9 s on the Vita)
// The same point as that search finds, the first of several equally near. The points lie in columns of the same x, sorted by z: from the nearest column
// outwards, until even the next one's edge is further away than the best so far.
static u32	xr_nearest		(const CLevelGraph& graph, const CLevelGraph::CVertex* B, u32 count, u32 row, const Fvector& position)
{
	const float				cell = graph.header().cell_size();
	const float				fx = (position.x - graph.header().box().min.x)/cell, fz = (position.z - graph.header().box().min.z)/cell;
	if (!count || !(_abs(fx) < 1e5f) || !(_abs(fz) < 1e5f))	return u32(-1);
	const int				cx = iFloor(fx + .5f), last = int(B[count-1].position().xz()/row);
	const int				farthest = _max(_abs(cx),_abs(last - cx));
	float					best = flt_max;
	u32						found = u32(-1);
	for (int k = cx < 0 ? -cx : cx > last ? cx - last : 0; k <= farthest; ++k) {
		if ((float(k) - 1.5f)*cell > best)	break;
		for (int side = 0; side < (k ? 2 : 1); ++side) {
			const int		x = side ? cx + k : cx - k;
			if (x < 0 || x > last)	continue;
			const float		reach = best/cell + 1.5f;		// in cells: a point's square reaches half a cell to each side
			const float		low = fz - reach, high = fz + reach;
			const u32		from = u32(x)*row + (low > 0.f ? u32(_min(low,float(row - 1))) : 0);
			const u32		to = u32(x)*row + (high < float(row - 1) ? (high > 0.f ? u32(high) + 1 : 0) : row - 1);
			for (const CLevelGraph::CVertex* I = std::lower_bound(B,B + count,from); I != B + count && I->position().xz() <= to; ++I) {
				const float	dist = graph.distance(u32(I - B),position);
				if (dist < best || (dist == best && u32(I - B) < found))	best = dist, found = u32(I - B);
			}
		}
	}
	return					found;
}
#endif

u32	CLevelGraph::vertex		(const Fvector &position) const
{
#ifdef XR_PORT
	if (xr_map_search) {
		const u32			found = xr_nearest(*this,m_nodes,header().vertex_count(),m_row_length,position);
		if (valid_vertex_id(found))	return found;
	}
#endif
	CLevelGraph::CPosition	_node_position;
	vertex_position			(_node_position,position);
	float					min_dist = flt_max;
	u32						selected;
	set_invalid_vertex		(selected);
	for (u32 i=0; i<header().vertex_count(); ++i) {
		float				dist = distance(i,position);
		if (dist < min_dist) {
			min_dist		= dist;
			selected		= i;
		}
	}

	VERIFY					(valid_vertex_id(selected));
	return					(selected);
}

#if defined(XR_PORT) && !defined(AI_COMPILER)
// "g_map_test N": both searches for N places in and around the level, compared and timed
void	xr_map_test	(LPCSTR args)
{
	if (!ai().get_level_graph())	return;
	const CLevelGraph&	G = ai().level_graph();
	Fbox				box = G.header().box();
	const int			kept = xr_map_search;
	int					other = 0, n = _max(1,atoi(args));
	float				time[4] = {}, longest[4] = {};		// both searches, for places anywhere and for places beside the ways
	int					many[2] = {};
	for (int k = 0; k < n; ++k) {
		Fvector			p;
		if (k % 3 == 1)	p = G.vertex_position(Random.randI(G.header().vertex_count())), p.x += Random.randF(-9,9), p.y += Random.randF(-3,3), p.z += Random.randF(-9,9);
		else			p.set(Random.randF(box.min.x - 40,box.max.x + 40),Random.randF(box.min.y - 5,box.max.y + 5),Random.randF(box.min.z - 40,box.max.z + 40));
		const int		near = k % 3 == 1; ++many[near];
		u32				found[2];
		for (int w = 0; w < 2; ++w) {
			CTimer		T; T.Start(); xr_map_search = w; found[w] = G.xr_search(p);
			const float	ms = T.GetElapsed_sec()*1000; time[w + near*2] += ms; longest[w + near*2] = _max(longest[w + near*2],ms);
		}
		if (found[0] != found[1]) { ++other; Msg("! map search: %u, not %u, at %f %f %f",found[1],found[0],p.x,p.y,p.z); }
	}
	xr_map_search		= kept;
	for (int f = 0; f < 2; ++f)
		if (many[f])	Msg("* map search, %s: %d places of %u points; all points %.3f ms (longest %.3f), nearest columns %.4f ms (longest %.4f)",f ? "beside the ways" : "anywhere",
			many[f],G.header().vertex_count(),time[f*2]/many[f],longest[f*2],time[f*2 + 1]/many[f],longest[f*2 + 1]);
	Msg("* map search: %d of %d differ",other,n);
}
#endif

u32 CLevelGraph::vertex		(u32 current_node_id, const Fvector& position) const
{
	START_PROFILE("Level_Graph::find vertex")
#ifndef AI_COMPILER
	Device.Statistic->AI_Node.Begin	();
#endif

	u32						id;

	if (valid_vertex_position(position)) {
		// so, our position is inside the level graph bounding box
		if (valid_vertex_id(current_node_id) && inside(vertex(current_node_id),position)) {
			// so, our node corresponds to the position
#ifndef AI_COMPILER
			Device.Statistic->AI_Node.End();
#endif
			return				(current_node_id);
		}

		// so, our node doesn't correspond to the position
		// try to search it with O(logN) time algorithm
		u32						_vertex_id = vertex_id(position);
		if (valid_vertex_id(_vertex_id)) {
			// so, there is a node which corresponds with x and z to the position
			bool				ok = true;
			if (valid_vertex_id(current_node_id)) {
				float				y0 = vertex_plane_y(current_node_id,position.x,position.z);
				float				y1 = vertex_plane_y(_vertex_id,position.x,position.z);
				bool				over0 = position.y > y0;
				bool				over1 = position.y > y1;
				float				y_dist0 = position.y - y0;
				float				y_dist1 = position.y - y1;
				if (over0) {
					if (over1) {
						if (y_dist1 - y_dist0 > 1.f)
							ok		= false;
						else
							ok		= true;
					}
					else {
						ok			= false;
					}
				}
				else {
					if (over1) {
						ok			= true;
					}
					else {
						ok			= false;
					}
				}
			}
			if (ok) {
#ifndef AI_COMPILER
				Device.Statistic->AI_Node.End();
#endif
				return			(_vertex_id);
			}
		}
	}

	if (!valid_vertex_id(current_node_id)) {
		// so, we do not have a correct current node
		// performing very slow full search
		id					= vertex(position);
		VERIFY				(valid_vertex_id(id));
#ifndef AI_COMPILER
		Device.Statistic->AI_Node.End();
#endif
		return				(id);
	}

	// so, our position is outside the level graph bounding box
	// or
	// there is no node for the current position
	// try to search the nearest one iteratively
	SContour			_contour;
	Fvector				point;
	u32					best_vertex_id = current_node_id;
	contour				(_contour,current_node_id);
	nearest				(point,position,_contour);
	float				best_distance_sqr = position.distance_to_sqr(point);
	const_iterator		i,e;
	begin				(current_node_id,i,e);
	for ( ; i != e; ++i) {
		u32				level_vertex_id = value(current_node_id,i);
		if (!valid_vertex_id(level_vertex_id))
			continue;

		contour			(_contour,level_vertex_id);
		nearest			(point,position,_contour);
		float			distance_sqr = position.distance_to_sqr(point);
		if (best_distance_sqr > distance_sqr) {
			best_distance_sqr	= distance_sqr;
			best_vertex_id		= level_vertex_id;
		}
	}

#ifndef AI_COMPILER
	Device.Statistic->AI_Node.End();
#endif
	return					(best_vertex_id);

	STOP_PROFILE
}

u32	CLevelGraph::vertex_id				(const Fvector &position) const
{
	CPosition			_vertex_position = vertex_position(position);
	CVertex				*B = m_nodes;
	CVertex				*E = m_nodes + header().vertex_count();
	CVertex				*I = std::lower_bound	(B,E,_vertex_position.xz());
	if ((I == E) || ((*I).position().xz() != _vertex_position.xz()))
		return			(u32(-1));

	u32					best_vertex_id = u32(I - B);
	float				y = vertex_plane_y(best_vertex_id,position.x,position.z);
	for (++I; I != E; ++I) {
		if ((*I).position().xz() != _vertex_position.xz())
			break;

		u32				new_vertex_id = u32(I - B);
		float			_y = vertex_plane_y(new_vertex_id,position.x,position.z);
		if (y <= position.y) {
			// so, current node is under the specified position
			if (_y <= position.y) {
				// so, new node is under the specified position
				if (position.y - _y < position.y - y) {
					// so, new node is closer to the specified position
					y				= _y;
					best_vertex_id	= new_vertex_id;
				}
			}
		}
		else
			// so, current node is over the specified position
			if (_y <= position.y) {
				// so, new node is under the specified position
				y				= _y;
				best_vertex_id	= new_vertex_id;
			}
			else
				// so, new node is over the specified position
				if (_y - position.y  < y - position.y) {
					// so, new node is closer to the specified position
					y				= _y;
					best_vertex_id	= new_vertex_id;
				}
	}

	return			(best_vertex_id);
}