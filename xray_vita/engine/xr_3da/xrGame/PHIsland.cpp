#include "StdAfx.h"
#include "PHIsland.h"
#include "Physics.h"
#include "../../xrCore/xr_slow.h"
#ifdef XR_PORT
void	xr_ode_seed	(unsigned long s);	// misc.cpp of ODE
int		ph_exact			= 1;		// the exact solver for bodies of the dead
u64		xr_ph_solver[2]		= {0,0};
u32		xr_ph_solved[2]		= {0,0};
#endif
#ifdef XR_PORT
bool	CPHIsland::xr_exact()
{
	return ph_exact && m_flags.is_exact_integration_prefeared() && nj<max_joint_allowed_for_exeact_integration;
}
#endif
void	CPHIsland::	Step(dReal step)
{
	if(!m_flags.is_active()) return;
	//dWorldStepFast1	(DWorld(),	fixed_step,	phIterations/*+Random.randI(0,phIterationCycle)*/);
#ifdef XR_PORT
	const bool	exact	= xr_exact();
	const u64	began	= CPU::QPC();
	if (xr_fixed)	xr_ode_seed(u32(nb)*31+u32(nj));
	if (exact)	dWorldStep		(DWorld(),fixed_step);
	else		dWorldQuickStep	(DWorld(),fixed_step);
	if (xr_slow)	{
		const u64	took	= CPU::QPC()-began;
		if (took*1000>=u64(CPU::qpc_freq))	{ string64 s; sprintf_s(s,"%d bodies, %d joints",nb,nj); xr_slow_note(exact?"pile, exact:":"pile, quick:",s,took); }
	}
	if (nb>4)	{ __atomic_add_fetch(&xr_ph_solver[exact?0:1],CPU::QPC()-began,__ATOMIC_RELAXED); __atomic_add_fetch(&xr_ph_solved[exact?0:1],1,__ATOMIC_RELAXED); }	// bodies of the dead, not the small things
#else
	if(m_flags.is_exact_integration_prefeared() && nj	<	max_joint_allowed_for_exeact_integration)
		dWorldStep(DWorld(),fixed_step);
	else
		dWorldQuickStep		(DWorld(),	fixed_step);
#endif
	//dWorldStep(DWorld(),fixed_step);
}

void CPHIsland::Enable()
{
	if(!m_flags.is_active()) return;

	for (dxBody  *body = DWorld()->firstbody; body; body = (dxBody *) body->next)body->flags &= ~dxBodyDisabled;
	
}
void CPHIsland::Repair()
{
	if(!m_flags.is_active()) return;
	dBodyID body;
	for (body = firstbody; body; body = (dxBody *) body->next)
	{
		if(!dV_valid(dBodyGetAngularVel(body)))
				dBodySetAngularVel(body,0.f,0.f,0.f);
		if(!dV_valid(dBodyGetLinearVel(body)))
				dBodySetLinearVel(body,0.f,0.f,0.f);
		if(!dV_valid(dBodyGetPosition(body)))
				dBodySetPosition(body,0.f,0.f,0.f);
		if(!dQ_valid(dBodyGetQuaternion(body)))
		{
			dQuaternion q={1.f,0.f,0.f,0.f};//dQSetIdentity(q);
			dBodySetQuaternion(body,q);
		}
	}
}