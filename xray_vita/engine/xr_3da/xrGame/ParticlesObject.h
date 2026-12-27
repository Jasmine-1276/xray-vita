#ifndef ParticlesObjectH
#define ParticlesObjectH

#include "../PS_instance.h"

extern const Fvector zero_vel;

class CParticlesObject		:	public CPS_Instance
{
	typedef CPS_Instance	inherited;

	u32					dwLastTime;
#ifdef XR_PORT
	u32					m_seen = 0;			// when it was last drawn
	CRandom				m_random;			// its own random numbers: it updates on any core (xr_particles_update)
	friend void			xr_particles_job	(void*, int);
	bool				m_listed = false;	// drawn in the last picture: xr_particles_seen
	friend void			xr_particles_update	();
	friend void			xr_particles_drawn	();
	friend void			xr_particles_settle	();
	friend bool			xr_particles_start	(bool);
	volatile int		m_ready = 0;		// updated, by whichever thread
	void				xr_mine				();	// before this thread touches it: wait until its update beside this thread is done
	bool				xr_alone			();	// its particles hit moving things: not beside those that move them
	signed char			m_alone = -1;
#endif
	void				Init				(LPCSTR p_name, IRender_Sector* S, BOOL bAutoRemove);
	void				UpdateSpatial		();

protected:
	bool				m_bLooped;			//флаг, что система зациклена
	bool				m_bStopping;		//вызвана функция Stop()

protected:
	u32					mt_dt;

protected:
	virtual				~CParticlesObject	();

public:
						CParticlesObject	(LPCSTR p_name, BOOL bAutoRemove, bool destroy_on_game_load);

	virtual bool		shedule_Needed		()	{return true;};
	virtual float		shedule_Scale		()	;
	virtual void		shedule_Update		(u32 dt);
	virtual void		renderable_Render	();
	void				PerformAllTheWork	(u32 dt);
	void	__stdcall	PerformAllTheWork_mt();

	Fvector&			Position			();
	void				SetXFORM			(const Fmatrix& m);
	IC	Fmatrix&		XFORM				()	{return renderable.xform;}
	void				UpdateParent		(const Fmatrix& m, const Fvector& vel);

	void				play_at_pos			(const Fvector& pos, BOOL xform=FALSE);
	virtual void		Play				();
	void				Stop				(BOOL bDefferedStop=TRUE);
	virtual BOOL		Locked				()				{ return mt_dt; }
	
	bool				IsLooped			() {return m_bLooped;}
	bool				IsAutoRemove		();
	bool				IsPlaying			();
	void				SetAutoRemove		(bool auto_remove);

	const shared_str			Name		();
public:
	static CParticlesObject*	Create		(LPCSTR p_name, BOOL bAutoRemove=TRUE, bool remove_on_game_load = true)
	{
		return xr_new<CParticlesObject>(p_name, bAutoRemove, remove_on_game_load);
	}
	static void					Destroy		(CParticlesObject*& p)
	{
		if (p){ 
			p->PSI_destroy		();
			p					= 0;
		}
	}
};

#endif /*ParticlesObjectH*/
