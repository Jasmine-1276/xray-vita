////////////////////////////////////////////////////////////////////////////
//	Module 		: space_restriction_composition.cpp
//	Created 	: 17.08.2004
//  Modified 	: 27.08.2004
//	Author		: Dmitriy Iassenev
//	Description : Space restriction composition
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "space_restriction_bridge.h"
#include "space_restriction_composition.h"
#include "space_restriction_holder.h"
#include "space_restriction_bridge.h"
#include "restriction_space.h"
#include "ai_space.h"
#include "level_graph.h"
#include "graph_engine.h"

#pragma warning(push)
#pragma warning(disable:4995)
#include <malloc.h>
#pragma warning(pop)

#ifdef DEBUG
#	include "Level.h"
#	include "space_restrictor.h"
#endif // DEBUG

int g_restriction_checker = 0;

#ifdef XR_PORT
u32 xr_restrictors_changed = 1;		// goes up when a restrictor comes, goes or moves
static xrCriticalSection	xr_map_section;
struct CSpaceRestrictionComposition::xr_map_t {
	enum					{ side = 32 };
	static constexpr float	margin = 1.f;	// for larger spheres all restrictions are asked
	u32						changed;
	float					x, z, scale_x, scale_z;
	u32						first[side*side + 1];
	xr_vector<u16>			list;
};

CSpaceRestrictionComposition::xr_map_t *CSpaceRestrictionComposition::xr_map	()
{
	xr_map_t					*map = m_map;
	if (map && map->changed == xr_restrictors_changed)
		return					(map);

	xr_map_section.Enter		();
	map							= m_map;
	if (!map || map->changed != xr_restrictors_changed) {
		map						= xr_new<xr_map_t>();
		map->changed			= xr_restrictors_changed;
		const u32				n = m_restrictions.size();
		xr_vector<Fvector4>		box(n);			// min x, min z, max x, max z
		float					x0 = flt_max, z0 = flt_max, x1 = -flt_max, z1 = -flt_max;
		for (u32 i=0; i<n; ++i) {
			const bool			known = m_restrictions[i]->initialized();
			const Fsphere		s = known ? m_restrictions[i]->sphere() : m_sphere;
			const float			r = s.R + xr_map_t::margin + EPS_L;
			box[i].set			(s.P.x - r,s.P.z - r,s.P.x + r,s.P.z + r);
			x0 = _min(x0,box[i].x); z0 = _min(z0,box[i].y); x1 = _max(x1,box[i].z); z1 = _max(z1,box[i].w);
			if (!known)			box[i].set(-flt_max,-flt_max,flt_max,flt_max);
		}
		if (!n)					x0 = z0 = x1 = z1 = 0.f;
		map->x					= x0;
		map->z					= z0;
		map->scale_x			= float(xr_map_t::side)/_max(x1 - x0,1.f);
		map->scale_z			= float(xr_map_t::side)/_max(z1 - z0,1.f);
		for (u32 pass=0; pass<2; ++pass) {		// counts, then fills
			if (!pass)			Memory.mem_fill(map->first,0,sizeof(map->first));
			for (u32 i=0; i<n; ++i) {
				// the same formula as for the point, so rounding cannot lose one
				int				a = iFloor(_max(-1.f,_min(float(xr_map_t::side),(box[i].x - x0)*map->scale_x)));
				int				b = iFloor(_max(-1.f,_min(float(xr_map_t::side),(box[i].z - x0)*map->scale_x)));
				int				c = iFloor(_max(-1.f,_min(float(xr_map_t::side),(box[i].y - z0)*map->scale_z)));
				int				d = iFloor(_max(-1.f,_min(float(xr_map_t::side),(box[i].w - z0)*map->scale_z)));
				a = _max(a,0); c = _max(c,0); b = _min(b,int(xr_map_t::side)-1); d = _min(d,int(xr_map_t::side)-1);
				for (int z=c; z<=d; ++z)	for (int x=a; x<=b; ++x) {
					const u32	cell = z*xr_map_t::side + x;
					if (!pass)	map->first[cell + 1]++;
					else		map->list[map->first[cell]++] = u16(i);
				}
			}
			if (!pass) {
				for (u32 k=0; k<xr_map_t::side*xr_map_t::side; ++k)	map->first[k + 1] += map->first[k];
				map->list.resize(map->first[xr_map_t::side*xr_map_t::side]);
			}
			else {
				for (u32 k=xr_map_t::side*xr_map_t::side; k; --k)	map->first[k] = map->first[k - 1];
				map->first[0]	= 0;
			}
		}
		xr_delete				(m_map_old);
		m_map_old				= m_map;
		__sync_synchronize		();
		m_map					= map;
	}
	xr_map_section.Leave		();
	return						(map);
}

#endif

CSpaceRestrictionComposition::~CSpaceRestrictionComposition	()
{
#ifdef XR_PORT
	xr_delete					(*(xr_map_t**)&m_map);
	xr_delete					(m_map_old);
#endif
	--g_restriction_checker;
}

struct CMergePredicate {
	CSpaceRestrictionComposition *m_restriction;

	IC	CMergePredicate	(CSpaceRestrictionComposition *restriction)
	{
		m_restriction	= restriction;
	}

	IC	bool operator()	(u32 level_vertex_id) const
	{
		return			(m_restriction->inside(level_vertex_id,false));
	}
};

IC	void CSpaceRestrictionComposition::merge	(CBaseRestrictionPtr restriction)
{
	m_restrictions.push_back	(restriction);
	m_border.insert				(m_border.begin(),restriction->border().begin(),restriction->border().end());
}

bool CSpaceRestrictionComposition::inside					(const Fsphere &sphere)
{
	if (!initialized()) {
		initialize				();
		if (!initialized())
			return				(true);
	}

	if (!m_sphere.intersect(sphere))
		return					(false);

#ifdef XR_PORT
	if (sphere.R <= xr_map_t::margin) {
		const xr_map_t			*map = xr_map();
		const int				x = iFloor((sphere.P.x - map->x)*map->scale_x), z = iFloor((sphere.P.z - map->z)*map->scale_z);
		if (x<0 || z<0 || x>=xr_map_t::side || z>=xr_map_t::side)
			return				(false);
		const u32				cell = z*xr_map_t::side + x;
		for (u32 k=map->first[cell], e=map->first[cell+1]; k<e; ++k)
			if (m_restrictions[map->list[k]]->inside(sphere))
				return			(true);
		return					(false);
	}
#endif
	RESTRICTIONS::iterator		I = m_restrictions.begin();
	RESTRICTIONS::iterator		E = m_restrictions.end();
	for ( ; I != E; ++I)
		if ((*I)->inside(sphere))
			return				(true);

	return						(false);
}

void CSpaceRestrictionComposition::initialize	()
{
	u32							n = _GetItemCount(*m_space_restrictors);
	VERIFY						(n);
	if (n == 1) {
#ifdef DEBUG		
		m_correct				= true;
		check_restrictor_type	();
#endif
		return;
	}

	string256					element;

	for (u32 i=0; i<n ;++i)
		if (!m_space_restriction_holder->restriction(_GetItem(*m_space_restrictors,i,element))->initialized())
			return;

	Fsphere						*spheres = (Fsphere*)_alloca(n*sizeof(Fsphere));
	for (u32 i=0; i<n ;++i) {
		SpaceRestrictionHolder::CBaseRestrictionPtr	restriction = 
			m_space_restriction_holder->restriction(
				_GetItem(
					*m_space_restrictors,
					i,
					element
				)
			);

		merge					(restriction);

		spheres[i]				= restriction->sphere();
	}

	// computing almost minimum sphere which covers all the almost minimum spheres
	Fbox3						temp;
	temp.min.x					= spheres[0].P.x - spheres[0].R;
	temp.min.y					= spheres[0].P.y - spheres[0].R;
	temp.min.z					= spheres[0].P.z - spheres[0].R;
	temp.max.x					= spheres[0].P.x + spheres[0].R;
	temp.max.y					= spheres[0].P.y + spheres[0].R;
	temp.max.z					= spheres[0].P.z + spheres[0].R;

	for (u32 i=1; i<n; ++i) {
		temp.min.x				= _min(temp.min.x,spheres[i].P.x - spheres[i].R);
		temp.min.y				= _min(temp.min.y,spheres[i].P.y - spheres[i].R);
		temp.min.z				= _min(temp.min.z,spheres[i].P.z - spheres[i].R);
		temp.max.x				= _max(temp.max.x,spheres[i].P.x + spheres[i].R);
		temp.max.y				= _max(temp.max.y,spheres[i].P.y + spheres[i].R);
		temp.max.z				= _max(temp.max.z,spheres[i].P.z + spheres[i].R);
	}

	m_sphere.P.mad				(temp.min,temp.max,.5f);
	m_sphere.R					= m_sphere.P.distance_to(spheres[0].P) + spheres[0].R;

	for (u32 i=1; i<n ;++i)
		m_sphere.R				= _max(m_sphere.R,m_sphere.P.distance_to(spheres[i].P) + spheres[i].R);

	m_sphere.R					+= EPS_L;

	m_initialized				= true;

	m_border.erase				(
		std::remove_if(
			m_border.begin(),
			m_border.end(),
			CMergePredicate(this)
		),
		m_border.end()
	);

	process_borders				();

#ifdef DEBUG
	test_correctness			();
#endif
}

#ifdef DEBUG
void CSpaceRestrictionComposition::test_correctness()
{
	m_correct					= true;
	m_test_storage.clear		();

	{
		RESTRICTIONS::iterator		I = m_restrictions.begin();
		RESTRICTIONS::iterator		E = m_restrictions.end();
		for ( ; I != E; ++I)
			m_test_storage.insert	(m_test_storage.end(),(*I)->object().m_test_storage.begin(),(*I)->object().m_test_storage.end());
	}

	{
		std::sort					(m_test_storage.begin(),m_test_storage.end());
		m_test_storage.erase		(
			std::unique(	
				m_test_storage.begin(),
				m_test_storage.end()
			),
			m_test_storage.end()
		);
	}

	if (m_test_storage.empty()) {
		m_correct					= false;
		return;
	}

	xr_vector<u32>					nodes;
	{
		RESTRICTIONS::iterator		I = m_restrictions.begin();
		RESTRICTIONS::iterator		E = m_restrictions.end();
		for ( ; I != E; ++I) {
			VERIFY3							(!(*I)->object().m_test_storage.empty(),"Restrictor has no border",*(*I)->object().name());
			nodes.clear						();
			ai().level_graph().set_mask		(border());
			ai().graph_engine().search		(ai().level_graph(), (*I)->object().m_test_storage.back(), (*I)->object().m_test_storage.back(), &nodes, GraphEngineSpace::CFlooder());
			ai().level_graph().clear_mask	(border());
			
			if (nodes.size() == 65535)		
				m_correct = true;
			else
				m_correct						= (m_test_storage.size() <= nodes.size());
			
			if (!m_correct)
				break;
		}
	}
}
#endif

Fsphere CSpaceRestrictionComposition::sphere	() const
{
	NODEFAULT;
#ifdef DEBUG
	return							(m_sphere);
#endif
}

#ifdef DEBUG
void CSpaceRestrictionComposition::check_restrictor_type()
{
	if (_GetItemCount(*m_space_restrictors) == 1)
		return;

	if (!ai().get_alife())
		return;

	CObject							*object = Level().Objects.FindObjectByName(m_space_restrictors);
	if (!object)
		return;

	CSpaceRestrictor				*restrictor = smart_cast<CSpaceRestrictor*>(object);
	VERIFY3							(restrictor,"you are trying to use object as a restrictor",*m_space_restrictors);
	VERIFY2							(restrictor->restrictor_type() == RestrictionSpace::eRestrictorTypeNone,"you are trying to restrict yourself with restrictor with type eRestrictorTypeNone");
	VERIFY2							(restrictor->restrictor_type() != RestrictionSpace::eRestrictorTypeNone,"impossible situation: wrong net_Spawn branch used");
}
#endif // DEBUG