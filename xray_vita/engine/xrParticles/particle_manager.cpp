//---------------------------------------------------------------------------
#include "stdafx.h"
#pragma hdrstop

#include "particle_manager.h"
#include "particle_effect.h"
#include "particle_actions_collection.h"

using namespace PAPI;

// system
CParticleManager PM;
PARTICLES_API IParticleManager* PAPI::ParticleManager(){	return &PM; }

// 
CParticleManager::CParticleManager	()
{
#ifdef XR_PORT
	// Read without a lock while systems update on several cores: these must not move then
	effect_vec.reserve	(8192);
	alist_vec.reserve	(8192);
#endif
}

CParticleManager::~CParticleManager	()
{
}

ParticleEffect*	CParticleManager::GetEffectPtr(int effect_id)
{
#ifdef XR_PORT
	// While systems update on several cores another thread may be adding to the list: its size changes, its place does not
	R_ASSERT(effect_id>=0&&effect_id<(int)effect_vec.capacity());
#else
	R_ASSERT(effect_id>=0&&effect_id<(int)effect_vec.size());
#endif
	return effect_vec[effect_id];
}

ParticleActions* CParticleManager::GetActionListPtr(int a_list_num)
{
#ifdef XR_PORT
	// While systems update on several cores another thread may be adding to the list: its size changes, its place does not
	R_ASSERT(a_list_num>=0&&a_list_num<(int)alist_vec.capacity());
#else
	R_ASSERT(a_list_num>=0&&a_list_num<(int)alist_vec.size());
#endif
	return alist_vec[a_list_num];
}

// create
int CParticleManager::CreateEffect(u32 max_particles)
{
#ifdef XR_PORT
	xr_particles_guard	guard;
	R_ASSERT2			(!xr_particles_parallel || effect_vec.size()<effect_vec.capacity(),"too many particle effects");
#endif
	int eff_id 		= -1;
	for(int i=0; i<(int)effect_vec.size(); i++)
		if(!effect_vec[i]){ eff_id=i; break;}
	
    if (eff_id<0){
        // Couldn't find a big enough gap. Reallocate.
        eff_id 		= effect_vec.size();
        effect_vec.push_back	(0);
    }

    effect_vec[eff_id]	= xr_new<ParticleEffect>(max_particles);
	
	return eff_id;
}
void CParticleManager::DestroyEffect(int effect_id)
{
#ifdef XR_PORT
	xr_particles_guard	guard;
#endif
	R_ASSERT(effect_id>=0&&effect_id<(int)effect_vec.size());
    xr_delete(effect_vec[effect_id]);
}
int	CParticleManager::CreateActionList()
{
#ifdef XR_PORT
	xr_particles_guard	guard;
	R_ASSERT2			(!xr_particles_parallel || alist_vec.size()<alist_vec.capacity(),"too many particle action lists");
#endif
	int list_id 		= -1;
	for(int i=0; i<(int)alist_vec.size(); i++)
		if(!alist_vec[i]){ list_id=i; break;}
	
    if (list_id<0){
        // Couldn't find a big enough gap. Reallocate.
        list_id		= alist_vec.size();
        alist_vec.push_back	(0);
    }

    alist_vec[list_id]	= xr_new<ParticleActions>();
	
	return list_id;
}
void CParticleManager::DestroyActionList(int alist_id)
{
#ifdef XR_PORT
	xr_particles_guard	guard;
#endif
	R_ASSERT(alist_id>=0&&alist_id<(int)alist_vec.size());
    xr_delete(alist_vec[alist_id]);
}

#ifdef XR_PORT
// all fields of an action, for one that was made for the same line of the same definition
static bool	copy_action	(ParticleAction* to, const ParticleAction* from)
{
	if (to->type!=from->type)	return false;
	switch (from->type)	{
	case PAAvoidID:	*static_cast<PAAvoid*>(to) = *static_cast<const PAAvoid*>(from);	return true;
	case PABounceID:	*static_cast<PABounce*>(to) = *static_cast<const PABounce*>(from);	return true;
	case PACopyVertexBID:	*static_cast<PACopyVertexB*>(to) = *static_cast<const PACopyVertexB*>(from);	return true;
	case PADampingID:	*static_cast<PADamping*>(to) = *static_cast<const PADamping*>(from);	return true;
	case PAExplosionID:	*static_cast<PAExplosion*>(to) = *static_cast<const PAExplosion*>(from);	return true;
	case PAFollowID:	*static_cast<PAFollow*>(to) = *static_cast<const PAFollow*>(from);	return true;
	case PAGravitateID:	*static_cast<PAGravitate*>(to) = *static_cast<const PAGravitate*>(from);	return true;
	case PAGravityID:	*static_cast<PAGravity*>(to) = *static_cast<const PAGravity*>(from);	return true;
	case PAJetID:	*static_cast<PAJet*>(to) = *static_cast<const PAJet*>(from);	return true;
	case PAKillOldID:	*static_cast<PAKillOld*>(to) = *static_cast<const PAKillOld*>(from);	return true;
	case PAMatchVelocityID:	*static_cast<PAMatchVelocity*>(to) = *static_cast<const PAMatchVelocity*>(from);	return true;
	case PAMoveID:	*static_cast<PAMove*>(to) = *static_cast<const PAMove*>(from);	return true;
	case PAOrbitLineID:	*static_cast<PAOrbitLine*>(to) = *static_cast<const PAOrbitLine*>(from);	return true;
	case PAOrbitPointID:	*static_cast<PAOrbitPoint*>(to) = *static_cast<const PAOrbitPoint*>(from);	return true;
	case PARandomAccelID:	*static_cast<PARandomAccel*>(to) = *static_cast<const PARandomAccel*>(from);	return true;
	case PARandomDisplaceID:	*static_cast<PARandomDisplace*>(to) = *static_cast<const PARandomDisplace*>(from);	return true;
	case PARandomVelocityID:	*static_cast<PARandomVelocity*>(to) = *static_cast<const PARandomVelocity*>(from);	return true;
	case PARestoreID:	*static_cast<PARestore*>(to) = *static_cast<const PARestore*>(from);	return true;
	case PASinkID:	*static_cast<PASink*>(to) = *static_cast<const PASink*>(from);	return true;
	case PASinkVelocityID:	*static_cast<PASinkVelocity*>(to) = *static_cast<const PASinkVelocity*>(from);	return true;
	case PASourceID:	*static_cast<PASource*>(to) = *static_cast<const PASource*>(from);	return true;
	case PASpeedLimitID:	*static_cast<PASpeedLimit*>(to) = *static_cast<const PASpeedLimit*>(from);	return true;
	case PATargetColorID:	*static_cast<PATargetColor*>(to) = *static_cast<const PATargetColor*>(from);	return true;
	case PATargetSizeID:	*static_cast<PATargetSize*>(to) = *static_cast<const PATargetSize*>(from);	return true;
	case PATargetRotateID:	*static_cast<PATargetRotate*>(to) = *static_cast<const PATargetRotate*>(from);	return true;
	case PATargetVelocityID:	*static_cast<PATargetVelocity*>(to) = *static_cast<const PATargetVelocity*>(from);	return true;
	case PAVortexID:	*static_cast<PAVortex*>(to) = *static_cast<const PAVortex*>(from);	return true;
	case PATurbulenceID:	*static_cast<PATurbulence*>(to) = *static_cast<const PATurbulence*>(from);	return true;
	case PAScatterID:	*static_cast<PAScatter*>(to) = *static_cast<const PAScatter*>(from);	return true;
	case PATargetRotateDID:	*static_cast<PATargetRotate*>(to) = *static_cast<const PATargetRotate*>(from);	return true;
	case PATargetVelocityDID:	*static_cast<PATargetVelocity*>(to) = *static_cast<const PATargetVelocity*>(from);	return true;
	default:	return false;
	}
}
bool CParticleManager::Renew(int effect_id, int alist_id, int fresh)
{
	ParticleEffect*		pe	= GetEffectPtr(effect_id);
	ParticleActions		*to	= GetActionListPtr(alist_id), *from = GetActionListPtr(fresh);
	pe->p_count			= 0;
	pe->b_cb			= 0;
	pe->d_cb			= 0;
	pe->owner			= 0;
	pe->param			= 0;
	if (to->size()!=from->size())	return false;
	PAVecIt				f = from->begin();
	for (PAVecIt it=to->begin(); it!=to->end(); it++, f++)
		if (!copy_action(*it,*f))	return false;
	return				true;
}
#endif
// control
void CParticleManager::PlayEffect(int effect_id, int alist_id)
{
	// effect
//    ParticleEffect* pe		= GetEffectPtr(effect_id);
	// Execute the specified action list.
	ParticleActions* pa	= GetActionListPtr(alist_id);
	if(pa == NULL)		return; // ERROR
	// Step through all the actions in the action list.
	for(PAVecIt it=pa->begin(); it!=pa->end(); it++){
		switch((*it)->type){
		case PASourceID: 	static_cast<PASource*>(*it)->m_Flags.set(PASource::flSilent,FALSE); break;
		case PAExplosionID: static_cast<PAExplosion*>(*it)->age = 0.f; break;
		case PATurbulenceID:static_cast<PATurbulence*>(*it)->age = 0.f; break;
		}
	}
}

void CParticleManager::StopEffect(int effect_id, int alist_id, BOOL deffered)
{
    // Execute the specified action list.
    ParticleActions* pa	= GetActionListPtr(alist_id);
    if(pa == NULL)		return; // ERROR
    // Step through all the actions in the action list.
    for(PAVecIt it=pa->begin(); it!=pa->end(); it++){
        switch((*it)->type){
        case PASourceID: static_cast<PASource*>(*it)->m_Flags.set(PASource::flSilent,TRUE);		break;
        }
    }
	if (!deffered){
    	// effect
        ParticleEffect* pe		= GetEffectPtr(effect_id);
        pe->p_count				= 0;
    }
}

// update&render
void CParticleManager::Update(int effect_id, int alist_id, float dt)
{
    ParticleEffect* pe	= GetEffectPtr(effect_id);
    ParticleActions* pa	= GetActionListPtr(alist_id);
	// Step through all the actions in the action list.
	for(PAVecIt it=pa->begin(); it!=pa->end(); it++)
    	(*it)->Execute	(pe,dt);
}
void CParticleManager::Render(int effect_id)
{
//    ParticleEffect* pe	= GetEffectPtr(effect_id);
}
void CParticleManager::Transform(int alist_id, const Fmatrix& full, const Fvector& vel)
{
	// Execute the specified action list.
	ParticleActions* pa	= GetActionListPtr(alist_id);

	if(pa == NULL)		return; // ERROR

	Fmatrix mT;			mT.translate(full.c);

	// Step through all the actions in the action list.
	for(PAVecIt it=pa->begin(); it!=pa->end(); it++){
		BOOL r 			= (*it)->m_Flags.is(ParticleAction::ALLOW_ROTATE);
		const Fmatrix& m = r?full:mT;
        (*it)->Transform(m);
		switch((*it)->type)
		{
		case PASourceID:
			static_cast<PASource*>(*it)->parent_vel = pVector(vel.x,vel.y,vel.z)*static_cast<PASource*>(*it)->parent_motion;
			break;
		}
	}
}

// effect
void CParticleManager::RemoveParticle(int effect_id, u32 p_id)
{
	ParticleEffect *pe = GetEffectPtr(effect_id);
	pe->Remove		(p_id);
}
void CParticleManager::SetMaxParticles(int effect_id, u32 max_particles)
{
	ParticleEffect *pe = GetEffectPtr(effect_id);
	pe->Resize		(max_particles);
}
void CParticleManager::SetCallback(int effect_id, OnBirthParticleCB b, OnDeadParticleCB d, void* owner, u32 param)
{
	ParticleEffect *pe = GetEffectPtr(effect_id);
	pe->b_cb		= b;
	pe->d_cb		= d;
    pe->owner		= owner;
    pe->param		= param;
}
void CParticleManager::GetParticles(int effect_id, Particle*& particles, u32& cnt)
{
	ParticleEffect *pe = GetEffectPtr(effect_id);
    particles		= pe->particles;
    cnt				= pe->p_count;
}
u32	CParticleManager::GetParticlesCount	(int effect_id)
{
	ParticleEffect *pe = GetEffectPtr(effect_id);
    return 			pe->p_count;
}

// action
ParticleAction* CParticleManager::CreateAction(PActionEnum type)
{
	ParticleAction* pa			= 0;
    switch(type){
    case PAAvoidID:				pa = xr_new<PAAvoid>();				break;
    case PABounceID:    		pa = xr_new<PABounce>();			break;
    case PACopyVertexBID:    	pa = xr_new<PACopyVertexB>();		break;
    case PADampingID:    		pa = xr_new<PADamping>();			break;
    case PAExplosionID:    		pa = xr_new<PAExplosion>();			break;
    case PAFollowID:    		pa = xr_new<PAFollow>();			break;
    case PAGravitateID:    		pa = xr_new<PAGravitate>();			break;
    case PAGravityID:    		pa = xr_new<PAGravity>();			break;
    case PAJetID:    			pa = xr_new<PAJet>();				break;
    case PAKillOldID:    		pa = xr_new<PAKillOld>();			break;
    case PAMatchVelocityID:    	pa = xr_new<PAMatchVelocity>();		break;
    case PAMoveID:    			pa = xr_new<PAMove>();				break;
    case PAOrbitLineID:    		pa = xr_new<PAOrbitLine>();			break;
    case PAOrbitPointID:    	pa = xr_new<PAOrbitPoint>();		break;
    case PARandomAccelID:    	pa = xr_new<PARandomAccel>();		break;
    case PARandomDisplaceID:    pa = xr_new<PARandomDisplace>();	break;
    case PARandomVelocityID:    pa = xr_new<PARandomVelocity>();	break;
    case PARestoreID:    		pa = xr_new<PARestore>();			break;
    case PASinkID:    			pa = xr_new<PASink>();				break;
    case PASinkVelocityID:    	pa = xr_new<PASinkVelocity>();		break;
    case PASourceID:    		pa = xr_new<PASource>();			break;
    case PASpeedLimitID:    	pa = xr_new<PASpeedLimit>();		break;
    case PATargetColorID:    	pa = xr_new<PATargetColor>();		break;
    case PATargetSizeID:    	pa = xr_new<PATargetSize>();		break;
    case PATargetRotateID:    	pa = xr_new<PATargetRotate>();		break;
    case PATargetRotateDID:    	pa = xr_new<PATargetRotate>();		break;
    case PATargetVelocityID:    pa = xr_new<PATargetVelocity>(); 	break;
    case PATargetVelocityDID:   pa = xr_new<PATargetVelocity>();	break;
    case PAVortexID:    		pa = xr_new<PAVortex>();			break;
    case PATurbulenceID:		pa = xr_new<PATurbulence>();		break;
    case PAScatterID:  			pa = xr_new<PAScatter>();			break;
    default: NODEFAULT;
    }
    pa->type					= type;
    return pa;
}
u32 CParticleManager::LoadActions(int alist_id, IReader& R)
{
	// Execute the specified action list.
	ParticleActions* pa		= GetActionListPtr(alist_id);
    pa->clear				();
    if (R.length()){
        u32 cnt					= R.r_u32();
        for (u32 k=0; k<cnt; k++){
            ParticleAction* act	= CreateAction	((PActionEnum)R.r_u32());
            act->Load			(R);
            pa->append			(act);
        }
    }
    return pa->size();
}
void CParticleManager::SaveActions(int alist_id, IWriter& W)
{
	// Execute the specified action list.
	ParticleActions* pa		= GetActionListPtr(alist_id);
    W.w_u32					(pa->size());
    for (PAVecIt it=pa->begin(); it!=pa->end(); it++)
        (*it)->Save			(W);
}








