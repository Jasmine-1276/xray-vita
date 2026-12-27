#include "stdafx.h"
#include "IGame_Level.h"
#include "Feel_Vision.h"
#include "Render.h"
#include "xr_object.h"
#include "xr_collide_form.h"
#include "cl_intersect.h"

#ifdef XR_PORT
#include "xr_pool.h"
#endif
#ifdef XR_PORT
int	xr_sight_rays;	// for "r_slow" (CustomMonster.cpp); only the second thread looks
#endif
namespace Feel {

	Vision::Vision():pure_relcase(&Vision::feel_vision_relcase)
	{	
#ifdef XR_PORT
		xr_later	= 0;
#endif
	}
	Vision::~Vision()
	{	
	}

	struct SFeelParam	{
		Vision*						parent;
		Vision::feel_visible_Item*	item;
		float						vis;
		float						vis_threshold;
		SFeelParam(Vision* _parent, Vision::feel_visible_Item* _item, float _vis_threshold):parent(_parent),item(_item),vis(1.f),vis_threshold(_vis_threshold){}
	};
	IC BOOL feel_vision_callback(collide::rq_result& result, LPVOID params)
	{
		SFeelParam* fp	= (SFeelParam*)params;
		float vis		= fp->parent->feel_vision_mtl_transp(result.O, result.element);
		fp->vis			*= vis;
		if (NULL==result.O && fis_zero(vis)){
			CDB::TRI* T	= g_pGameLevel->ObjectSpace.GetStaticTris()+result.element;
			Fvector* V	= g_pGameLevel->ObjectSpace.GetStaticVerts();
			fp->item->Cache.verts[0].set	(V[T->verts[0]]);
			fp->item->Cache.verts[1].set	(V[T->verts[1]]);
			fp->item->Cache.verts[2].set	(V[T->verts[2]]);
		}
		return (fp->vis>fp->vis_threshold); 
	}
	void	Vision::o_new		(CObject* O)
	{
		feel_visible.push_back	(feel_visible_Item());
		feel_visible_Item&	I	= feel_visible.back();
		I.O						= O;
		I.Cache_vis				= 1.f;
		I.Cache.verts[0].set	(0,0,0);
		I.Cache.verts[1].set	(0,0,0);
		I.Cache.verts[2].set	(0,0,0);
		I.fuzzy					= -EPS_S;
		I.cp_LP.set				(0,0,0);
	}
	void	Vision::o_delete	(CObject* O)
	{
		xr_vector<feel_visible_Item>::iterator I=feel_visible.begin(),TE=feel_visible.end();
		for (; I!=TE; I++)
			if (I->O==O) {
				feel_visible.erase(I);
				return;
			}
	}

	void	Vision::feel_vision_clear	()
	{
		seen.clear			();
		query.clear			();
		diff.clear			();
		feel_visible.clear	();
	}

	void	Vision::feel_vision_relcase	(CObject* object)
	{
		xr_vector<CObject*>::iterator Io;
		Io = std::find		(seen.begin(),seen.end(),object);
		if (Io!=seen.end())	seen.erase	(Io);
		Io = std::find		(query.begin(),query.end(),object);
		if (Io!=query.end())query.erase	(Io);
		Io = std::find		(diff.begin(),diff.end(),object);
		if (Io!=diff.end())	diff.erase	(Io);
		xr_vector<feel_visible_Item>::iterator Ii=feel_visible.begin(),IiE=feel_visible.end();
		for (; Ii!=IiE; ++Ii)if (Ii->O==object){ feel_visible.erase(Ii); break; }
	}

	// The order in which somebody looks at things. With "-fixed" (xrCore/FTimer.h) by number: addresses differ from run to run.
	static bool	xr_before	(CObject* a, CObject* b)	{ return xr_fixed ? a->ID()<b->ID() : a<b; }
	void	Vision::feel_vision_query	(Fmatrix& mFull, Fvector& P)
	{
		CFrustum								Frustum		;
		Frustum.CreateFromMatrix				(mFull,FRUSTUM_P_LRTB|FRUSTUM_P_FAR);

		// Traverse object database
		r_spatial.clear_not_free				();
		g_SpatialSpace->q_frustum
			(
			r_spatial,
			0,
			STYPE_VISIBLEFORAI,
			Frustum
			);

		// Determine visibility for dynamic part of scene
		seen.clear_and_reserve					()	;
		for (u32 o_it=0; o_it<r_spatial.size(); o_it++)
		{
			ISpatial*	spatial								= r_spatial					[o_it];
			CObject*	object								= spatial->dcast_CObject	();
			if (object && feel_vision_isRelevant(object))	seen.push_back				(object);
		}
		if (seen.size()>1) 
		{
			std::sort							(seen.begin(),seen.end(),xr_before);
			xr_vector<CObject*>::iterator end	= std::unique	(seen.begin(),seen.end());
			if (end!=seen.end()) seen.erase		(end,seen.end());
		}
	}

	void	Vision::feel_vision_update	(CObject* parent, Fvector& P, float dt, float vis_threshold)
	{
		// B-A = objects, that become visible
		if (!seen.empty()) 
		{
			xr_vector<CObject*>::iterator E		= std::remove(seen.begin(),seen.end(),parent);
			seen.resize			(E-seen.begin());

			{
				diff.resize	(_max(seen.size(),query.size()));
				xr_vector<CObject*>::iterator	E = std::set_difference(
					seen.begin(), seen.end(),
					query.begin(),query.end(),
					diff.begin(), xr_before );
				diff.resize(E-diff.begin());
				for (u32 i=0; i<diff.size(); i++)
					o_new(diff[i]);
			}
		}

		// A-B = objects, that are invisible
		if (!query.empty()) 
		{
			diff.resize	(_max(seen.size(),query.size()));
			xr_vector<CObject*>::iterator	E = std::set_difference(
				query.begin(),query.end(),
				seen.begin(), seen.end(),
				diff.begin(), xr_before );
			diff.resize(E-diff.begin());
			for (u32 i=0; i<diff.size(); i++)
				o_delete(diff[i]);
		}

		// Copy results and perform traces
		query				= seen;
		o_trace				(P,dt,vis_threshold);
	}
#ifdef XR_PORT
	// The rays of one creature's look, shared out to the helper threads: each asks for one thing and writes only that one's entry. On the Vita a guard with
	// many things in view held up the frame for 30 ms (Dark Valley, 2026-12-23). What follows from them is done afterwards, in the old order: the points
	// that are looked at next come from the common random numbers.
	struct sight_ray	{ Vision::feel_visible_Item* I; Fvector D; float f, vis; };
	struct sight_rays	{ Vision* self; Fvector P; float threshold; sight_ray* rays; int count; };
	static const int	SIGHT_PART = 4;
	static void			sight_ask	(collide::rq_results& R, Vision* self, const Fvector& P, float vis_threshold, sight_ray& r)
	{
		Vision::feel_visible_Item*	I = r.I;
		collide::ray_defs	RD		(P,r.D,r.f,CDB::OPT_CULL,collide::rq_target(collide::rqtStatic|collide::rqtObstacle));
		SFeelParam			feel_params	(self,I,vis_threshold);
		if (vis_threshold>=0.f	// the callback then ends at anything nothing is seen through
			? g_pGameLevel->ObjectSpace.RaySight	(R, RD, feel_vision_callback, &feel_params, NULL)
			: g_pGameLevel->ObjectSpace.RayQuery	(R, RD, feel_vision_callback, &feel_params, NULL, NULL))	{
			I->Cache_vis	= feel_params.vis	;
			I->Cache.set	(P,r.D,r.f,TRUE	)	;
		}else
			I->Cache.set	(P,r.D,r.f,FALSE)	;
		r.vis			= feel_params.vis;
	}
	static void			sight_part	(void* arg, int part)
	{
		sight_rays&		A	= *(sight_rays*)arg;
		collide::rq_results	R;
		for (int k=part*SIGHT_PART, e=_min(A.count,k+SIGHT_PART); k<e; k++)	sight_ask(R,A.self,A.P,A.threshold,A.rays[k]);
	}
	struct xr_look		{ Vision* self; Fvector P; float dt, threshold; xr_vector<sight_ray> all, ask; };	// all: vis -1 is asked for, its answer is in "ask", in the same order
	static xr_vector<xr_look*>	looks;
	static xr_vector<std::pair<u32,u32> >	look_parts;		// whose, from which ray on
	static void			look_judge	(xr_look& L)
	{
		u32						next = 0;
		for (u32 k=0; k<L.all.size(); k++)	{
			Vision::feel_visible_Item*	I	= L.all[k].I;
			const bool			near_by = L.all[k].vis==2.f;
			const float			vis	= L.all[k].vis==-1.f ? L.ask[next++].vis : L.all[k].vis;
			if (!near_by && vis<L.threshold){
				// INVISIBLE, choose next point
				I->fuzzy				-=	fuzzy_update_novis*L.dt;
				clamp					(I->fuzzy,-.5f,1.f);
				I->cp_LP.random_dir		();
				I->cp_LP.mul			(.7f);
			}else{
				// VISIBLE
				I->fuzzy				+=	fuzzy_update_vis*L.dt;
				clamp					(I->fuzzy,-.5f,1.f);
			}
		}
	}
	struct xr_look*		xr_look_new	(int i)
	{
		while (int(looks.size())<=i)	looks.push_back(xr_new<xr_look>());
		looks[i]->self		= 0;
		looks[i]->all.clear_not_free(); looks[i]->ask.clear_not_free();
		return				looks[i];
	}
	struct xr_look*		xr_look_at	(int i)	{ return looks[i]; }
	// The rays know only the level, the things that stand in the way (with the space's lock) and their own entry, and what they find is not needed before the
	// next frame. So they go on beside the physics and the sound, which the second thread did after them until 2026-12-23.
	static const u32	LOOK_PART = 2;
	static volatile LONG	look_next, look_done;
	static void			look_work	(void*)
	{
		collide::rq_results	R;
		for (;;)	{
			const u32		i	= u32(InterlockedIncrement(&look_next)-1);
			if (i>=look_parts.size())	return;
			xr_look&		L	= *looks[look_parts[i].first];
			for (u32 k=look_parts[i].second, end=_min(u32(L.ask.size()),k+LOOK_PART); k<end; k++)	sight_ask(R,L.self,L.P,L.threshold,L.ask[k]);
			InterlockedIncrement(&look_done);
			xr_beside_lend	();
		}
	}
	static xr_beside	look_beside[2] = {xr_beside("sight"),xr_beside("sight 2")};
	void				xr_look_begin	(int count)
	{
		for (int k=0; k<2; k++)	xr_beside_end(look_beside[k]);	// one may still have lent a hand elsewhere
		look_parts.clear_not_free	();
		for (int i=0; i<count; i++)
			for (u32 k=0; k<looks[i]->ask.size(); k+=LOOK_PART)	look_parts.push_back(std::pair<u32,u32>(u32(i),k));
		look_next			= look_done = 0;
		for (int k=0; k<2 && look_parts.size()>u32(k); k++)	xr_beside_go(look_beside[k],&look_work,0);
	}
	void				xr_look_end		()
	{
		look_work			(0);
		const u32	all		= look_parts.size();
		for (u32 n=0; u32(__atomic_load_n(&look_done,__ATOMIC_ACQUIRE))<all; n++)	if (n>200) Sleep(0);	// the last parts, about 0.5 ms
	}
	void				xr_look_done	(int i)	{ look_judge(*looks[i]); }

	int					xr_sight_split = 1;		// "g_sight_split": 0 all rays on one thread, 2 asks them again there and counts differences
	void Vision::o_trace	(Fvector& P, float dt, float vis_threshold)	{
		RQR.r_clear			();
		if (feel_visible.empty())	return;
		xr_look				own;
		xr_look&			L	= xr_later?*xr_later:own;
		xr_vector<sight_ray>&	all = L.all;	xr_vector<sight_ray>&	ask = L.ask;
		L.self = this; L.P = P; L.dt = dt; L.threshold = vis_threshold;
		all.reserve			(feel_visible.size());	ask.reserve	(feel_visible.size());
		for (xr_vector<feel_visible_Item>::iterator I=feel_visible.begin(),E=feel_visible.end(); I!=E; I++){
			if (0==I->O->CFORM())	{ I->fuzzy = -1; continue; }

			// verify relation
			if (positive(I->fuzzy) && I->O->Position().similar(I->cp_LR_dst,lr_granularity) && P.similar(I->cp_LR_src,lr_granularity))
				continue;

			I->cp_LR_dst		= I->O->Position();
			I->cp_LR_src		= P;

			// Fetch data
			Fvector				OP;
			Fmatrix				mE;
			const Fbox&			B = I->O->CFORM()->getBBox();
			const Fmatrix&		M = I->O->XFORM();

			// Build OBB + Ellipse and X-form point
			Fvector				c,r;
			Fmatrix				T,mR,mS;
			B.getcenter			(c);
			B.getradius			(r);
			T.translate			(c);
			mR.mul_43			(M,T);
			mS.scale			(r);
			mE.mul_43			(mR,mS);
			mE.transform_tiny	(OP,I->cp_LP);
			I->cp_LAST			= OP;

			sight_ray			S;
			S.I					= &*I;
			S.D.sub				(OP,P);
			S.f					= S.D.magnitude();
			S.vis				= 2.f;			// near: seen
			if (S.f>fuzzy_guaranteed){
				S.D.div						(S.f);
				float _u,_v,_range;
				if (I->Cache.result&&I->Cache.similar(P,S.D,S.f))		S.vis = I->Cache_vis;	// similar with previous query
				else if (CDB::TestRayTri(P,S.D,I->Cache.verts,_u,_v,_range,false)&&(_range>0 && _range<S.f))	S.vis = 0.f;
				else							{ S.vis = -1.f; ask.push_back(S); }	// cache outdated. real query.
			}
			all.push_back		(S);
		}
		if (xr_later)		return;		// the rays come with those of the others
		if (!ask.empty())	{
			xr_sight_rays		+= int(ask.size());
			sight_rays			A;
			A.self = this; A.P = P; A.threshold = vis_threshold; A.rays = &*ask.begin(); A.count = int(ask.size());
			xr_vector<feel_visible_Item>	was;
			if (xr_sight_split==2)	for (int k=0; k<A.count; k++)	was.push_back(*A.rays[k].I);
			if (xr_sight_split && A.count>SIGHT_PART)	xr_pool_run(&sight_part,&A,(A.count+SIGHT_PART-1)/SIGHT_PART);
			else										for (int k=0; k<A.count; k++)	sight_ask(RQR,this,P,vis_threshold,A.rays[k]);
			for (u32 k=0; k<was.size(); k++)	{	// again, one after the other: the same must come out
				sight_ray		r = A.rays[k];
				r.I				= &was[k];
				sight_ask		(RQR,this,P,vis_threshold,r);
				const feel_visible_Item&	now = *A.rays[k].I;
				static int		rays, wrong;
				if (r.vis!=A.rays[k].vis || was[k].Cache_vis!=now.Cache_vis || memcmp(was[k].Cache.verts,now.Cache.verts,sizeof(now.Cache.verts)) || was[k].Cache.result!=now.Cache.result)	wrong++;
				if (!(++rays%2000))	Msg("* [sight] %d rays asked twice, %d differ",rays,wrong);
			}
		}
		look_judge			(L);
	}
#else
	void Vision::o_trace	(Fvector& P, float dt, float vis_threshold)	{
		RQR.r_clear			();
		xr_vector<feel_visible_Item>::iterator I=feel_visible.begin(),E=feel_visible.end();
		for (; I!=E; I++){
			if (0==I->O->CFORM())	{ I->fuzzy = -1; continue; }

			// verify relation
			if (positive(I->fuzzy) && I->O->Position().similar(I->cp_LR_dst,lr_granularity) && P.similar(I->cp_LR_src,lr_granularity))
				continue;

			I->cp_LR_dst		= I->O->Position();
			I->cp_LR_src		= P;

			// Fetch data
			Fvector				OP;
			Fmatrix				mE;
			const Fbox&			B = I->O->CFORM()->getBBox();
			const Fmatrix&		M = I->O->XFORM();

			// Build OBB + Ellipse and X-form point
			Fvector				c,r;
			Fmatrix				T,mR,mS;
			B.getcenter			(c);
			B.getradius			(r);
			T.translate			(c);
			mR.mul_43			(M,T);
			mS.scale			(r);
			mE.mul_43			(mR,mS); 
			mE.transform_tiny	(OP,I->cp_LP);
			I->cp_LAST			= OP;

			// 
			Fvector				D;	
			D.sub				(OP,P);
			float				f = D.magnitude();
			if (f>fuzzy_guaranteed){
				D.div						(f);
				// setup ray defs & feel params
				collide::ray_defs RD		(P,D,f,CDB::OPT_CULL,collide::rq_target(collide::rqtStatic|collide::rqtObstacle));
				SFeelParam	feel_params		(this,&*I,vis_threshold);
				// check cache
				if (I->Cache.result&&I->Cache.similar(P,D,f)){
					// similar with previous query
					feel_params.vis			= I->Cache_vis;
//					Log("cache 0");
				}else{
					float _u,_v,_range;
					if (CDB::TestRayTri(P,D,I->Cache.verts,_u,_v,_range,false)&&(_range>0 && _range<f))	{
						feel_params.vis		= 0.f;
//						Log("cache 1");
					}else{
						// cache outdated. real query.
						VERIFY(!fis_zero(RD.dir.square_magnitude()));
						if (vis_threshold>=0.f	// XR_PORT: the callback then ends at anything nothing is seen through
							? g_pGameLevel->ObjectSpace.RaySight	(RQR, RD, feel_vision_callback, &feel_params, NULL)
							: g_pGameLevel->ObjectSpace.RayQuery	(RQR, RD, feel_vision_callback, &feel_params, NULL, NULL))	{
							I->Cache_vis	= feel_params.vis	;
							I->Cache.set	(P,D,f,TRUE	)		;
						}else{
							I->Cache.set	(P,D,f,FALSE)		;
						}
//						Log("query");
					}
				}
//				Log("Vis",feel_params.vis);
				if (feel_params.vis<feel_params.vis_threshold){
					// INVISIBLE, choose next point
					I->fuzzy				-=	fuzzy_update_novis*dt;
					clamp					(I->fuzzy,-.5f,1.f);
					I->cp_LP.random_dir		();
					I->cp_LP.mul			(.7f);
				}else{
					// VISIBLE
					I->fuzzy				+=	fuzzy_update_vis*dt;
					clamp					(I->fuzzy,-.5f,1.f);
				}
			}
			else {
				// VISIBLE, 'cause near
				I->fuzzy				+=	fuzzy_update_vis*dt;
				clamp					(I->fuzzy,-.5f,1.f);
			}
		}
	}
#endif
};

#ifdef XR_PORT
int* xr_sight_split_at() { return &Feel::xr_sight_split; }
#endif
