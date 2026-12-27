#include "stdafx.h"
#pragma hdrstop

#include "cl_intersect.h"
#include "SoundRender_Core.h"
#include "SoundRender_Emitter.h"
#include "SoundRender_Target.h"
#include "SoundRender_Source.h"
#ifdef XR_PORT
#include "../xrCore/xr_slow.h"
#include "../../platform/include/xr_pool.h"
int	xr_sound_split = 1;		// "snd_split": 0 all rays of the sounds one after the other
#endif

CSoundRender_Emitter*	CSoundRender_Core::i_play(ref_sound* S, BOOL _loop, float delay)
{
	VERIFY					(S->_p->feedback==0);
	CSoundRender_Emitter* E	=	xr_new<CSoundRender_Emitter>();
	S->_p->feedback			=	E;
	E->start				(S,_loop,delay);
	s_emitters.push_back	(E);
	return E;
}

void CSoundRender_Core::update	( const Fvector& P, const Fvector& D, const Fvector& N )
{
	u32 it;

	if (0==bReady)				return;
    bLocked						= TRUE;
	u32 new_tm					= Timer.GetElapsed_ms();
	Timer_Delta					= new_tm-Timer_Value;
	float dt					= float(Timer_Delta)/1000.f;
	Timer_Value					= new_tm;

	s_emitters_u	++	;
#ifdef XR_PORT
	if (xr_sound_split)	{ xr_slow_step xr_step("sound: rays"); look_ahead(); }
#endif

	// Firstly update emitters, which are now being rendered
	//Msg	("! update: r-emitters");
	for (it=0; it<s_targets.size(); it++)
	{
		CSoundRender_Target*	T	= s_targets	[it];
		CSoundRender_Emitter*	E	= T->get_emitter();
		if (E) {
			E->update	(dt);
			E->marker	= s_emitters_u;
			E			= T->get_emitter();	// update can stop itself
			if (E)		T->priority	= E->priority();
			else		T->priority	= -1;
		} else {
			T->priority	= -1;
		}
	}

	// Update emmitters
	//Msg	("! update: emitters");
	for (it=0; it<s_emitters.size(); it++)
	{
		CSoundRender_Emitter*	pEmitter = s_emitters[it];
		if (pEmitter->marker!=s_emitters_u)
		{
			pEmitter->update		(dt);
			pEmitter->marker		= s_emitters_u;
		}
		if (!pEmitter->isPlaying())		
		{
			// Stopped
			xr_delete		(pEmitter);
			s_emitters.erase(s_emitters.begin()+it);
			it--;
		}
	}

	// Get currently rendering emitters
	//Msg	("! update: targets");
	s_targets_defer.clear	();
	s_targets_pu			++;
	// u32 PU				= s_targets_pu%s_targets.size();
	for (it=0; it<s_targets.size(); it++)
	{
		CSoundRender_Target*	T	= s_targets	[it];
		if (T->get_emitter())
		{
			// Has emmitter, maybe just not started rendering
			if		(T->get_Rendering())	
			{
				/*if	(PU == it)*/	T->fill_parameters	();
				T->update		();
			}
			else 	
				s_targets_defer.push_back		(T);
		}
	}

	// Commit parameters from pending targets
	if (!s_targets_defer.empty())
	{
		//Msg	("! update: start render - commit");
		s_targets_defer.erase	(std::unique(s_targets_defer.begin(),s_targets_defer.end()),s_targets_defer.end());
		for (it=0; it<s_targets_defer.size(); it++)
			s_targets_defer[it]->fill_parameters();
	}

	// update EAX
    if (psSoundFlags.test(ss_EAX) && bEAX){
        if (bListenerMoved){
            bListenerMoved			= FALSE;
            e_target				= *get_environment	(P);
        }
        e_current.lerp				(e_current,e_target,dt);

        i_eax_listener_set			(&e_current);
		i_eax_commit_setting		();
	}

    // update listener
    update_listener					(P,D,N,dt);
    
	// Start rendering of pending targets
	if (!s_targets_defer.empty())
	{
		//Msg	("! update: start render");
		for (it=0; it<s_targets_defer.size(); it++)
			s_targets_defer[it]->render	();
	}

	// Events
#ifdef XR_PORT
	xr_slow_step xr_step			("sound: who hears it");
#endif
#ifdef XR_PORT
	if (!xr_events_later)
#endif
	update_events					();

    bLocked							= FALSE;
}

#ifdef XR_PORT
// "snd_apart" 1: the update runs beside the physics on another core, 2: beside all the second thread does. Who hears what is told afterwards, on the
// second thread, as before. What the physics makes sound begins one frame later than without it
int					xr_sound_apart	= 0;
volatile int		xr_sound_going	= 0;
static xr_beside	xr_snd_job		("sound");
static Fvector		xr_snd_at		[3];
static DWORD		xr_snd_owner;
static bool			xr_snd_begun;
static __thread bool	xr_snd_here;
static void			xr_snd_work		(void*)
{
	static CRandom	random;
	if (xr_fixed)	random.seed(SoundRender->update_number());
	CRandom*		before			= xr_random_local;
	xr_random_local	= &random;		xr_snd_here = true;
	SoundRender->update				(xr_snd_at[0],xr_snd_at[1],xr_snd_at[2]);
	xr_random_local	= before;		xr_snd_here = false;
	__atomic_store_n				(&xr_sound_going,0,__ATOMIC_RELEASE);
}
void				xr_sound_begin	(const Fvector& P, const Fvector& D, const Fvector& N)
{
	if (!SoundRender || xr_snd_begun)	return;
	xr_snd_at[0]	= P;	xr_snd_at[1] = D;	xr_snd_at[2] = N;
	xr_snd_owner	= GetCurrentThreadId();
	SoundRender->xr_events_later	= true;
	xr_snd_begun	= true;
	__atomic_store_n				(&xr_sound_going,1,__ATOMIC_RELEASE);
	xr_beside_go					(xr_snd_job,&xr_snd_work,0);
}
bool				xr_sound_end	()		// false: had not been begun
{
	if (!xr_snd_begun)				return false;
	xr_beside_end					(xr_snd_job);
	xr_snd_begun	= false;
	SoundRender->xr_events_later	= false;
	SoundRender->update_events		();
	return							true;
}
void				xr_sound_settle	()
{
	if (xr_snd_here)				return;
	if (GetCurrentThreadId()==xr_snd_owner)	{ xr_beside_end(xr_snd_job); return; }
	for (unsigned n=0; __atomic_load_n(&xr_sound_going,__ATOMIC_ACQUIRE); n++)	{ if (xr_beside_given(xr_snd_job)) xr_beside_meet(xr_snd_job); else xr_pool_pause(n); }
}
#endif

static	u32	g_saved_event_count		= 0;
void	CSoundRender_Core::update_events		()
{
	g_saved_event_count				= s_events.size();
	for (u32 it=0; it<s_events.size(); it++)
	{
		event&	E	= s_events[it];
		Handler		(E.first,E.second);
	}
	s_events.clear_not_free	();
}

void	CSoundRender_Core::statistic			(CSound_stats*  dest, CSound_stats_ext*  ext )
{
#ifdef XR_PORT
	xr_sound_wait		();
#endif
	if (dest){
		dest->_rendered		= 0;
		for (u32 it=0; it<s_targets.size(); it++)	{
			CSoundRender_Target*	T	= s_targets	[it];
			if (T->get_emitter() && T->get_Rendering())	dest->_rendered++;
		}
		dest->_simulated	= s_emitters.size();
		dest->_cache_hits	= cache._stat_hit;
		dest->_cache_misses	= cache._stat_miss;
		dest->_events		= g_saved_event_count;
		cache.stats_clear	();
	}
	if (ext){
		for (u32 it=0; it<s_emitters.size(); it++){
			CSoundRender_Emitter*	_E = s_emitters[it];	
			CSound_stats_ext::SItem _I;
			_I._3D					= !_E->b2D;
			_I._rendered			= !!_E->target;
			_I.name					= _E->source->fname;
			_I.params				= _E->p_source;
			_I.volume				= _E->smooth_volume;
			if (_E->owner_data){
				_I.game_object		= _E->owner_data->g_object;
				_I.game_type		= _E->owner_data->g_type;
				_I.type				= _E->owner_data->s_type;
			}else{
				_I.game_object		= 0;
				_I.game_type		= 0;
				_I.type				= st_Effect;
			}
			ext->append				(_I);
		}
	}
}



float CSoundRender_Core::get_occlusion_to( const Fvector& hear_pt, const Fvector& snd_pt, float dispersion )
{
#ifdef XR_PORT
	xr_sound_wait		();
#endif
	float occ_value			= 1.f;

	if (0!=geom_SOM){
		// Calculate RAY params
		Fvector	pos,dir;
		pos.random_dir			(xr_random());
		pos.mul					(dispersion);
		pos.add					(snd_pt);
		dir.sub					(pos,hear_pt);
		float range				= dir.magnitude	();
		dir.div					(range);

#ifdef _EDITOR
		ETOOLS::ray_options		(CDB::OPT_CULL);
		ETOOLS::ray_query		(geom_SOM,hear_pt,dir,range);
		u32 r_cnt				= ETOOLS::r_count();
		CDB::RESULT*	_B 		= ETOOLS::r_begin();
#else
		geom_DB.ray_options		(CDB::OPT_CULL);
		geom_DB.ray_query		(geom_SOM,hear_pt,dir,range);
		u32 r_cnt				= geom_DB.r_count();
		CDB::RESULT*	_B 		= geom_DB.r_begin();
#endif            
		if (0!=r_cnt){
			for (u32 k=0; k<r_cnt; k++){
				CDB::RESULT* R	 = _B+k;
				occ_value		*= *(float*)&R->dummy;
			}
		}
	}
	return occ_value;
}

void CSoundRender_Core::aim_occlusion(const Fvector& P, float R, Fvector& dir, float& range)
{
	Fvector	pos;
	pos.random_dir			(xr_random());
	pos.mul					(R);
	pos.add					(P);
	dir.sub					(pos,listener_position());
	range = dir.magnitude	();
	dir.div					(range);
}

float CSoundRender_Core::get_occlusion(Fvector& P, float R, Fvector* occ)
{
	Fvector	dir;
	float	range;
	aim_occlusion			(P,R,dir,range);
	return					get_occlusion(listener_position(),dir,range,occ,geom_DB);
}

// In a fight with 25 people, each sound asking for a ray of its own to the listener took much of the update. The helpers share them out: each writes only
// its emitter's entries. The random directions are chosen before, on this thread.
static const int			SOUND_PART = 3;
struct sound_rays			{ CSoundRender_Core* core; Fvector base; xr_vector<CSoundRender_Emitter*> list; };
static void					sound_part(void* arg, int part)
{
	sound_rays&				A = *(sound_rays*)arg;
	CDB::COLLIDER			DB;
	for (u32 k=u32(part*SOUND_PART), end=_min(u32(A.list.size()),k+SOUND_PART); k<end; k++)	{
		CSoundRender_Emitter*	E = A.list[k];
		E->ahead			= A.core->get_occlusion(A.base,E->ahead_dir,E->ahead_range,E->occluder,DB);
	}
}
void CSoundRender_Core::look_ahead()
{
	static sound_rays		A;
	A.core					= this;
	A.base					= listener_position();
	A.list.clear_not_free	();
	for (u32 it=0; it<s_emitters.size(); it++)	if (s_emitters[it]->will_look())	A.list.push_back(s_emitters[it]);
	if (A.list.size()<=u32(SOUND_PART))	return;
	for (u32 it=0; it<A.list.size(); it++)	{
		aim_occlusion		(A.list[it]->p_source.position,.2f,A.list[it]->ahead_dir,A.list[it]->ahead_range);
		A.list[it]->ahead_of	= s_emitters_u;
	}
	xr_pool_run				(&sound_part,&A,int((A.list.size()+SOUND_PART-1)/SOUND_PART));
}

float CSoundRender_Core::get_occlusion(const Fvector& base, const Fvector& dir, float range, Fvector* occ, CDB::COLLIDER& DB)
{
	float occ_value			= 1.f;
	if (0!=geom_MODEL){
		bool bNeedFullTest	= true;
		// 1. Check cached polygon
		float _u,_v,_range;
		if (CDB::TestRayTri(base,dir,occ,_u,_v,_range,true))
			if (_range>0 && _range<range){occ_value=psSoundOcclusionScale; bNeedFullTest=false;}
		// 2. Polygon doesn't picked up - real database query
		if (bNeedFullTest){
#ifdef _EDITOR
			ETOOLS::ray_options		(CDB::OPT_ONLYNEAREST);
			ETOOLS::ray_query		(geom_MODEL,base,dir,range);
			if (0!=ETOOLS::r_count()){ 
				// cache polygon
				const CDB::RESULT*	R = ETOOLS::r_begin			();
#else
			DB.ray_options		(CDB::OPT_ONLYNEAREST);
			DB.ray_query		(geom_MODEL,base,dir,range);
			if (0!=DB.r_count()){ 
				// cache polygon
				const CDB::RESULT*	R = DB.r_begin		();
#endif            
				const CDB::TRI&		T = geom_MODEL->get_tris	() [ R->id ];
				const Fvector*		V = geom_MODEL->get_verts	();
				occ[0].set			(V[T.verts[0]]);
				occ[1].set			(V[T.verts[1]]);
				occ[2].set			(V[T.verts[2]]);
				occ_value			= psSoundOcclusionScale;
			}
		}
	}
	if (0!=geom_SOM){
#ifdef _EDITOR
		ETOOLS::ray_options		(CDB::OPT_CULL);
		ETOOLS::ray_query		(geom_SOM,base,dir,range);
		u32 r_cnt				= ETOOLS::r_count();
        CDB::RESULT*	_B 		= ETOOLS::r_begin();
#else
		DB.ray_options		(CDB::OPT_CULL);
		DB.ray_query		(geom_SOM,base,dir,range);
		u32 r_cnt				= DB.r_count();
        CDB::RESULT*	_B 		= DB.r_begin();
#endif            
		if (0!=r_cnt){
			for (u32 k=0; k<r_cnt; k++){
				CDB::RESULT* R	 = _B+k;
				occ_value		*= *(float*)&R->dummy;
			}
		}
	}
	return occ_value;
}













