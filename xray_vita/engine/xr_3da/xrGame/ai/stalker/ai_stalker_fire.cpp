////////////////////////////////////////////////////////////////////////////
//	Module 		: ai_stalker_fire.cpp
//	Created 	: 25.02.2003
//  Modified 	: 25.02.2003
//	Author		: Dmitriy Iassenev
//	Description : Fire and enemy parameters for monster "Stalker"
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "ai_stalker.h"
#include "ai_stalker_impl.h"
#include "../../script_entity_action.h"
#include "../../Inventory.h"
#include "../../ef_storage.h"
#include "../../stalker_decision_space.h"
#include "../../script_game_object.h"
#include "../../CustomZone.h"
#include "../../../SkeletonAnimated.h"
#include "../../agent_manager.h"
#include "../../stalker_animation_manager.h"
#include "../../stalker_planner.h"
#include "../../ef_pattern.h"
#include "../../memory_manager.h"
#include "../../hit_memory_manager.h"
#include "../../enemy_manager.h"
#include "../../item_manager.h"
#include "../../stalker_movement_manager.h"
#include "../../EntityCondition.h"
#include "../../sound_player.h"
#include "../../cover_point.h"
#include "../../agent_member_manager.h"
#include "../../agent_location_manager.h"
#include "../../danger_cover_location.h"
#include "../../object_handler_planner.h"
#include "../../object_handler_space.h"
#include "../../visual_memory_manager.h"
#include "../../Weapon.h"
#include "ai_stalker_space.h"
#include "../../EffectorShot.h"
#include "../../BoneProtections.h"
#include "../../RadioactiveZone.h"
#include "../../restricted_object.h"
#include "../../ai_object_location.h"
#include "../../Missile.h"
#include "../../PHWorld.h"
#include "../../stalker_animation_names.h"
#include "../../agent_corpse_manager.h"
#include "../../CharacterPhysicsSupport.h"
#include "../../stalker_planner.h"
#include "../../stalker_decision_space.h"
#include "../../script_game_object.h"
#include "../../Inventory.h"

using namespace StalkerSpace;

const float DANGER_DISTANCE				= 3.f;
const u32	DANGER_INTERVAL				= 120000;

const float PRECISE_DISTANCE			= 2.5f;
const float FLOOR_DISTANCE				= 2.f;
const float NEAR_DISTANCE				= 2.5f;
const u32	FIRE_MAKE_SENSE_INTERVAL	= 10000;

float CAI_Stalker::GetWeaponAccuracy	() const
{
	float				base = PI/180.f;
	
	//влияние ранга на меткость
	base				*= m_fRankDisperison;

	if (!movement().path_completed()) {
		if (movement().movement_type() == eMovementTypeWalk)
			if (movement().body_state() == eBodyStateStand)
				return		(base*m_disp_walk_stand);
			else
				return		(base*m_disp_walk_crouch);
		else
			if (movement().movement_type() == eMovementTypeRun)
				if (movement().body_state() == eBodyStateStand)
					return	(base*m_disp_run_stand);
				else
					return	(base*m_disp_run_crouch);
	}
	
	if (movement().body_state() == eBodyStateStand)
		if (zoom_state())
			return			(base*m_disp_stand_stand);
		else
			return			(base*m_disp_stand_stand_zoom);
	else
		if (zoom_state())
			return			(base*m_disp_stand_crouch);
		else
			return			(base*m_disp_stand_crouch_zoom);
}

void CAI_Stalker::g_fireParams(const CHudItem* pHudItem, Fvector& P, Fvector& D)
{
//.	VERIFY				(inventory().ActiveItem());
	if (!inventory().ActiveItem()) {
#ifdef DEBUG
		Msg				("! CAI_Stalker::g_fireParams() : VERIFY(inventory().ActiveItem())");
#endif // DEBUG
		P				= Position();
		D				= Fvector().set(0.f,0.f,1.f);
		return;
	}

	CWeapon				*weapon = smart_cast<CWeapon*>(inventory().ActiveItem());
	if (!weapon) {
		CMissile		*missile = smart_cast<CMissile*>(inventory().ActiveItem());
		if (missile) {
			update_throw_params	();
			P			= m_throw_position;
			D			= m_throw_direction;
			VERIFY		(!fis_zero(D.square_magnitude()));
			return;
		}
		P				= eye_matrix.c;
		D				= eye_matrix.k;
		if (weapon_shot_effector().IsActive())
			D			= weapon_shot_effector_direction(D);
		VERIFY			(!fis_zero(D.square_magnitude()));
		return;
	}

	if (!g_Alive() || !animation().script_animations().empty()) {
		P				= weapon->get_LastFP();
		D				= weapon->get_LastFD();
		VERIFY			(!fis_zero(D.square_magnitude()));
		return;
	}

	switch (movement().body_state()) {
		case eBodyStateStand : {
			if (movement().movement_type() == eMovementTypeStand) {
				P		= eye_matrix.c;
				D		= eye_matrix.k;
				if (weapon_shot_effector().IsActive())
					D	= weapon_shot_effector_direction(D);
				VERIFY	(!fis_zero(D.square_magnitude()));
			}
			else {
				D.setHP	(-movement().m_head.current.yaw,-movement().m_head.current.pitch);
				if (weapon_shot_effector().IsActive())
					D			= weapon_shot_effector_direction(D);
				Center	(P);
				P.mad	(D,.5f);
				P.y		+= .50f;
//				P		= weapon->get_LastFP();
//				D		= weapon->get_LastFD();
				VERIFY	(!fis_zero(D.square_magnitude()));
			}
			return;
		}
		case eBodyStateCrouch : {
			P			= eye_matrix.c;
			D			= eye_matrix.k;
			if (weapon_shot_effector().IsActive())
				D		= weapon_shot_effector_direction(D);
			VERIFY		(!fis_zero(D.square_magnitude()));
			return;
		}
		default			: NODEFAULT;
	}

#ifdef DEBUG
	P					= weapon->get_LastFP();
	D					= weapon->get_LastFD();
	VERIFY				(!fis_zero(D.square_magnitude()));
#endif
}

void CAI_Stalker::g_WeaponBones	(int &L, int &R1, int &R2)
{
	int				r_hand, r_finger2, l_finger1;
	CObjectHandler::weapon_bones(r_hand, r_finger2, l_finger1);
	R1				= r_hand;
	R2				= r_finger2;
	if (!animation().script_animations().empty() && animation().script_animations().front().hand_usage())
		L			= R2;
	else
		L			= l_finger1;
}

void			CAI_Stalker::Hit					(SHit* pHDS)
{
	if (invulnerable())
		return;

//	pHDS->power						*= .1f;

	//хит может меняться в зависимости от ранга (новички получают больше хита, чем ветераны)
	SHit							HDS = *pHDS;
	HDS.power						*= m_fRankImmunity;
	if (m_boneHitProtection && HDS.hit_type == ALife::eHitTypeFireWound){
		float						BoneArmour = m_boneHitProtection->getBoneArmour(HDS.bone());	
		float						NewHitPower = HDS.damage() - BoneArmour;
		if (NewHitPower < HDS.power*m_boneHitProtection->m_fHitFrac) HDS.power = HDS.power*m_boneHitProtection->m_fHitFrac;
		else
			HDS.power				= NewHitPower;

		if (wounded())
			HDS.power				= 1000.f;
	}

	if (g_Alive()) {
		bool						already_critically_wounded = critically_wounded();

		if (!already_critically_wounded) {
			const CCoverPoint		*cover = agent_manager().member().member(this).cover();
			if (cover && pHDS->initiator() && (pHDS->initiator()->ID() != ID()) && !fis_zero(pHDS->damage()) && brain().affect_cover())
				agent_manager().location().add	(xr_new<CDangerCoverLocation>(cover,Device.dwTimeGlobal,DANGER_INTERVAL,DANGER_DISTANCE));
		}

		const CEntityAlive	*entity_alive = smart_cast<const CEntityAlive*>(pHDS->initiator());
		if (entity_alive && !wounded()) {
			if (is_relation_enemy(entity_alive))
				sound().play		(eStalkerSoundInjuring);
//			else
//				sound().play		(eStalkerSoundInjuringByFriend);
		}

		int							weapon_type = -1;
		if (best_weapon())
			weapon_type				= best_weapon()->object().ef_weapon_type();

		if	(
				!wounded() &&
				!already_critically_wounded)
		{
			bool					became_critically_wounded = update_critical_wounded(HDS.boneID,HDS.power);
			if	(
				!became_critically_wounded &&
				animation().script_animations().empty() &&
				(pHDS->bone() != BI_NONE)
			)
			{
				Fvector					D;
				float					yaw, pitch;
				D.getHP					(yaw,pitch);

	#pragma todo("Dima to Dima : forward-back bone impulse direction has been determined incorrectly!")
				float					power_factor = m_power_fx_factor*pHDS->damage()/100.f;
				clamp					(power_factor,0.f,1.f);

				CKinematicsAnimated		*tpKinematics = smart_cast<CKinematicsAnimated*>(Visual());
	#ifdef DEBUG
				tpKinematics->LL_GetBoneInstance	(pHDS->bone());
				if (pHDS->bone() >= tpKinematics->LL_BoneCount()) {
					Msg					("tpKinematics has no bone_id %d",pHDS->bone());
					pHDS->_dump			();
				}
	#endif
//				int						fx_index = iFloor(tpKinematics->LL_GetBoneInstance(pHDS->bone()).get_param(1) + (angle_difference(movement().m_body.current.yaw,-yaw) <= PI_DIV_2 ? 0 : 1));
//				if (fx_index != -1)
//					animation().play_fx	(power_factor,fx_index);
			}
			else {
				if (!already_critically_wounded && became_critically_wounded) {
					if (HDS.who) {
						CAI_Stalker		*stalker = smart_cast<CAI_Stalker*>(HDS.who);
						if (stalker)
							stalker->on_critical_wound_initiator	(this);
					}
				}
			}
		}
	}

	inherited::Hit					(&HDS);
}

void CAI_Stalker::HitSignal				(float amount, Fvector& vLocalDir, CObject* who, s16 element)
{
	if (getDestroy())
		return;

	if (g_Alive())
		memory().hit().add	(amount,vLocalDir,who,element);
}

void CAI_Stalker::OnItemTake			(CInventoryItem *inventory_item)
{
	CObjectHandler::OnItemTake	(inventory_item);
	m_item_actuality			= false;
	m_sell_info_actuality		= false;
}

void CAI_Stalker::OnItemDrop			(CInventoryItem *inventory_item)
{
	CObjectHandler::OnItemDrop	(inventory_item);

	m_item_actuality			= false;
	m_sell_info_actuality		= false;

	if (!g_Alive())
		return;

	if (!critically_wounded())
		return;

//	VERIFY						(inventory().ActiveItem());

	if (inventory().ActiveItem() && (inventory().ActiveItem() != inventory_item))
		return;

	brain().CStalkerPlanner::m_storage.set_property(StalkerDecisionSpace::eWorldPropertyCriticallyWounded,false);
}

void CAI_Stalker::update_best_item_info	()
{
	ai().ef_storage().alife_evaluation(false);

	if	(
			m_item_actuality &&
			m_best_item_to_kill &&
			m_best_item_to_kill->can_kill()
		) {
		
		if (!memory().enemy().selected()) 
			return;

		ai().ef_storage().non_alife().member()	= this;
		ai().ef_storage().non_alife().enemy()	= memory().enemy().selected() ? memory().enemy().selected() : this;
		ai().ef_storage().non_alife().member_item()	= &m_best_item_to_kill->object();
		float									value;
		value									= ai().ef_storage().m_pfWeaponEffectiveness->ffGetValue();
		if (fsimilar(value,m_best_item_value))
			return;
	}

	// initialize parameters
	m_item_actuality							= true;
	ai().ef_storage().non_alife().member()		= this;
	ai().ef_storage().non_alife().enemy()		= memory().enemy().selected() ? memory().enemy().selected() : this;
	m_best_item_to_kill			= 0;
	m_best_ammo					= 0;
	m_best_found_item_to_kill	= 0;
	m_best_found_ammo			= 0;
	m_best_item_value			= 0.f;

	// try to find the best item which can kill
	{
		TIItemContainer::iterator					I = inventory().m_all.begin();
		TIItemContainer::iterator					E = inventory().m_all.end();
		for ( ; I != E; ++I) {
			if ((*I)->can_kill()) {
				ai().ef_storage().non_alife().member_item()	= &(*I)->object();
				float								value;
				if (memory().enemy().selected())
					value							= ai().ef_storage().m_pfWeaponEffectiveness->ffGetValue();
				else
					value							= (float)(*I)->object().ef_weapon_type();

				if (!fsimilar(value,m_best_item_value) && (value < m_best_item_value))
					continue;

				if (!fsimilar(value,m_best_item_value) && (value > m_best_item_value)) {
					m_best_item_value	= value;
					m_best_item_to_kill = *I;
					continue;
				}

				VERIFY					(fsimilar(value,m_best_item_value));
				if (m_best_item_to_kill && ((*I)->object().ef_weapon_type() <= m_best_item_to_kill->object().ef_weapon_type()))
					continue;

				m_best_item_value		= value;
				m_best_item_to_kill		= *I;
			}
		}
	}

	// check if we found
	if (m_best_item_to_kill) {
		m_best_ammo				= m_best_item_to_kill;
		return;
	}

	// so we do not have such an item
	// check if we remember we saw item which can kill
	// or items which can make my item killing
	{
		xr_vector<const CGameObject*>::const_iterator	I = memory().item().objects().begin();
		xr_vector<const CGameObject*>::const_iterator	E = memory().item().objects().end();
		for ( ; I != E; ++I) {
			const CInventoryItem	*inventory_item = smart_cast<const CInventoryItem*>(*I);
			if (!inventory_item || !memory().item().useful(&inventory_item->object()))
				continue;
			CInventoryItem			*item			= inventory_item->can_kill(&inventory());
			if (item) {
				ai().ef_storage().non_alife().member_item()	= &inventory_item->object();
				float value							= ai().ef_storage().m_pfWeaponEffectiveness->ffGetValue();
				if (value > m_best_item_value) {
					m_best_item_value				= value;
					m_best_found_item_to_kill		= inventory_item;
					m_best_found_ammo				= 0;
					m_best_ammo						= item;
				}
			}
			else {
				item								= inventory_item->can_make_killing(&inventory());
				if (!item)
					continue;

				ai().ef_storage().non_alife().member_item()	= &item->object();
				float value							= ai().ef_storage().m_pfWeaponEffectiveness->ffGetValue();
				if (value > m_best_item_value) {
					m_best_item_value				= value;
					m_best_item_to_kill				= item;
					m_best_found_item_to_kill		= 0;
					m_best_found_ammo				= inventory_item;
				}
			}
		}
	}

	// check if we found such an item
	if (m_best_found_item_to_kill || m_best_found_ammo)
		return;

	// check if we remember we saw item to kill
	// and item which can make this item killing
	xr_vector<const CGameObject*>::const_iterator	I = memory().item().objects().begin();
	xr_vector<const CGameObject*>::const_iterator	E = memory().item().objects().end();
	for ( ; I != E; ++I) {
		const CInventoryItem	*inventory_item = smart_cast<const CInventoryItem*>(*I);
		if (!inventory_item || !memory().item().useful(&inventory_item->object()))
			continue;
		const CInventoryItem	*item = inventory_item->can_kill(memory().item().objects());
		if (item) {
			ai().ef_storage().non_alife().member_item()	= &inventory_item->object();
			float value							= ai().ef_storage().m_pfWeaponEffectiveness->ffGetValue();
			if (value > m_best_item_value) {
				m_best_item_value			= value;
				m_best_found_item_to_kill	= inventory_item;
				m_best_found_ammo			= item;
			}
		}
	}
}

bool CAI_Stalker::item_to_kill			()
{
	update_best_item_info	();
	return					(!!m_best_item_to_kill);
}

bool CAI_Stalker::item_can_kill			()
{
	update_best_item_info	();
	return					(!!m_best_ammo);
}

bool CAI_Stalker::remember_item_to_kill	()
{
	update_best_item_info	();
	return					(!!m_best_found_item_to_kill);
}

bool CAI_Stalker::remember_ammo			()
{
	update_best_item_info	();
	return					(!!m_best_found_ammo);
}

bool CAI_Stalker::ready_to_kill			()
{
	return					(
		m_best_item_to_kill && 
		inventory().ActiveItem() && 
		(inventory().ActiveItem()->object().ID() == m_best_item_to_kill->object().ID()) &&
		m_best_item_to_kill->ready_to_kill()
	);
}

bool CAI_Stalker::ready_to_detour		()
{
	if (!ready_to_kill())
		return			(false);

	CWeapon				*weapon = smart_cast<CWeapon*>(m_best_item_to_kill);
	if (!weapon)
		return			(false);

	return				(weapon->GetAmmoElapsed() > weapon->GetAmmoMagSize()/2);
}

class ray_query_param	{
public:
	CAI_Stalker				*m_holder;
	float					m_power;
	float					m_power_threshold;
	bool					m_can_kill_enemy;
	bool					m_can_kill_member;
	float					m_pick_distance;
#ifdef XR_PORT
	CEntityAlive			*m_hit;		// not judged yet, if m_judge_later
	bool					m_judge_later;
#endif

public:
	IC				ray_query_param		(const CAI_Stalker *holder, float power_threshold, float distance)
	{
		m_holder			= const_cast<CAI_Stalker*>(holder);
		m_power_threshold	= power_threshold;
		m_power				= 1.f;
		m_can_kill_enemy	= false;
		m_can_kill_member	= false;
		m_pick_distance		= distance;
#ifdef XR_PORT
		m_hit				= 0;
		m_judge_later		= false;
#endif
	}
};

IC BOOL ray_query_callback	(collide::rq_result& result, LPVOID params)
{
	ray_query_param						*param = (ray_query_param*)params;
	float								power = param->m_holder->feel_vision_mtl_transp(result.O,result.element);
	param->m_power						*= power;

//	if (power >= .05f) {
//		param->m_pick_distance			= result.range;
//		return							(true);
//	}

	if (!result.O) {
		if (param->m_power > param->m_power_threshold)
			return						(true);

		param->m_pick_distance			= result.range;
		return							(false);
	}

	CEntityAlive						*entity_alive = smart_cast<CEntityAlive*>(result.O);
	if (!entity_alive) {
		if (param->m_power > param->m_power_threshold)
			return						(true);

		param->m_pick_distance			= result.range;
		return							(false);
	}

#ifdef XR_PORT
	if (param->m_judge_later)
		param->m_hit					= entity_alive;
	else
#endif
	if (param->m_holder->is_relation_enemy(entity_alive))
		param->m_can_kill_enemy			= true;
	else
		param->m_can_kill_member		= true;

	param->m_pick_distance				= result.range;
	return								(false);
}

void CAI_Stalker::can_kill_entity		(const Fvector &position, const Fvector &direction, float distance, collide::rq_results& rq_storage)
{
	VERIFY							(!fis_zero(direction.square_magnitude()));

	collide::ray_defs				ray_defs(position,direction,distance,CDB::OPT_CULL,collide::rqtBoth);
	VERIFY							(!fis_zero(ray_defs.dir.square_magnitude()));
	
	ray_query_param					params(this,memory().visual().transparency_threshold(),distance);

#ifdef XR_PORT
	if (params.m_power_threshold>=0.f)	// the callback then ends at anything nothing is seen through
		Level().ObjectSpace.RaySight	(rq_storage,ray_defs,ray_query_callback,&params,this);
	else
#endif
	Level().ObjectSpace.RayQuery	(rq_storage,ray_defs,ray_query_callback,&params,NULL,this);
	m_can_kill_enemy				= m_can_kill_enemy  || params.m_can_kill_enemy;
	m_can_kill_member				= m_can_kill_member || params.m_can_kill_member;
	m_pick_distance					= _max(m_pick_distance,params.m_pick_distance);
}

#ifdef XR_PORT
#include "../../../../../platform/include/xr_pool.h"
// Who fires asks with five rays in every frame whether one of his own is in the way, on the Vita 2 ms. The rays know nothing of each other, so the helpers
// share them; what they found is then put together in the old order, with the old end once both answers are known. "g_pick_split 0": one after the other
int							xr_pick_split = 1;
struct xr_picks				{ Fvector position, direction[5]; float distance; ray_query_param* params[5]; CAI_Stalker* self; };
static void					xr_pick_one		(void* arg, int i)
{
	xr_picks				&P = *(xr_picks*)arg;
	collide::rq_results		storage;
	collide::ray_defs		ray_defs(P.position,P.direction[i],P.distance,CDB::OPT_CULL,collide::rqtBoth);
	if (P.params[i]->m_power_threshold>=0.f)
		Level().ObjectSpace.RaySight	(storage,ray_defs,ray_query_callback,P.params[i],P.self);
	else
		Level().ObjectSpace.RayQuery	(storage,ray_defs,ray_query_callback,P.params[i],NULL,P.self);
}
#endif

void CAI_Stalker::can_kill_entity_from	(const Fvector &position, Fvector direction, float distance)
{
#ifdef XR_PORT
	if (xr_pick_split)	{
		const float			threshold = memory().visual().transparency_threshold(), angle = 1.f*PI_DIV_8*.5f;
		ray_query_param		one(this,threshold,distance), two(one), three(one), four(one), five(one);
		xr_picks			P = {position,{direction,direction,direction,direction,direction},distance,{&one,&two,&three,&four,&five},this};
		float				yaw, pitch;
		direction.getHP		(yaw,pitch);
		P.direction[1].setHP(yaw - angle,pitch);
		P.direction[2].setHP(yaw + angle,pitch);
		P.direction[3].setHP(yaw,pitch - angle);
		P.direction[4].setHP(yaw,pitch + angle);
		for (int i=0; i<5; i++)	P.params[i]->m_judge_later = true;
		xr_pool_run			(&xr_pick_one,&P,5);
		m_pick_distance		= 0.f;
		for (int i=0; i<5; i++)	{
			const ray_query_param	&p = *P.params[i];
			if (p.m_hit)	{
				if (is_relation_enemy(p.m_hit))	m_can_kill_enemy = true;
				else							m_can_kill_member = true;
			}
			m_pick_distance	= _max(m_pick_distance,p.m_pick_distance);
			if (m_can_kill_member && m_can_kill_enemy)	return;
		}
		return;
	}
#endif
	m_pick_distance			= 0.f;
	rq_storage.r_clear		();
	can_kill_entity			(position,direction,distance,rq_storage);
	if (m_can_kill_member && m_can_kill_enemy)
		return;

	float					yaw, pitch, safety_fire_angle = 1.f*PI_DIV_8*.5f;
	direction.getHP			(yaw,pitch);

	direction.setHP			(yaw - safety_fire_angle,pitch);
	can_kill_entity			(position,direction,distance,rq_storage);
	if (m_can_kill_member && m_can_kill_enemy)
		return;

	direction.setHP			(yaw + safety_fire_angle,pitch);
	can_kill_entity			(position,direction,distance,rq_storage);
	if (m_can_kill_member && m_can_kill_enemy)
		return;

	direction.setHP			(yaw,pitch - safety_fire_angle);
	can_kill_entity			(position,direction,distance,rq_storage);
	if (m_can_kill_member && m_can_kill_enemy)
		return;

	direction.setHP			(yaw,pitch + safety_fire_angle);
	can_kill_entity			(position,direction,distance,rq_storage);
}

IC	float CAI_Stalker::start_pick_distance	() const
{
	float					result = 50.f;
	if (!memory().enemy().selected())
		return				(result);

	return					(
		_max(
			result,
			memory().enemy().selected()->Position().distance_to(Position()) + 1.f
		)
	);
}

float CAI_Stalker::pick_distance		()
{
	if (!inventory().ActiveItem())
		return				(start_pick_distance());
		
	update_can_kill_info	();
	return					(m_pick_distance);
}

#ifdef XR_PORT
extern ENGINE_API int	xr_light_ai;	// xrSheduler.cpp, console g_light_ai
extern "C" { extern int xr_fast_check; extern unsigned xr_fast_asked[6], xr_fast_wrong[6]; }	// xrLua, xr_fast.h
u32		xr_aim_checks[3];		// "lua check 1": rays of the aim checks, those spared, and those that ended at the last one near the line
extern xr_vector<CEntityAlive*>	xr_alive_all;	// entity_alive.cpp
u32		xr_near_asked[2];		// "lua check 1": both ways, different
int		xr_aim_short	= 1;	// "g_aim_short": 0 as if everybody near a line mattered, and to its full length

// How far along this line is the last one alive, other than he, who could still tell something new: friends when no friend is known to be in the
// way yet, enemies likewise. 0: nobody
static float	xr_somebody_on		(const CAI_Stalker *self, xr_vector<ISpatial*> &near_line, const Fvector &position, const Fvector &direction, float distance, bool member, bool enemy)
{
	float						last = 0.f;
	near_line.clear_not_free	();
	if (xr_aim_short)	{		// only those who live, tested as the walk through the tree of all things does it (ISpatial_q_ray.cpp)
		for (u32 i=0; i<xr_alive_all.size(); i++)	{
			CEntityAlive		*alive = xr_alive_all[i];
			if (alive==self || !alive->spatial.node_ptr || !(alive->spatial.type & STYPE_COLLIDEABLE))	continue;
			const Fsphere		&S = alive->spatial.sphere;
			Fvector				to;	to.sub(S.P,position);
			const float			along = to.dotproduct(direction);
			if (to.square_magnitude() - along*along > S.R*S.R + .01f*(1.f + _abs(along)))	continue;	// surely beside it
			int					quantity;
			float				at[2];
			const Fsphere::ERP_Result	hit = alive->spatial.sphere.intersect(position,direction,distance,quantity,at);
			if (hit!=Fsphere::rpOriginInside && (hit!=Fsphere::rpOriginOutside || at[0]>=distance))	continue;
			if ((member || enemy) && (self->is_relation_enemy(alive) ? enemy : member))	continue;
			last				= _max(last,position.distance_to(S.P) + S.R + 1.f);
		}
		last					= _min(last,distance);
		if (xr_fast_check!=1)	return (last);
		const float				quick = last;		// "lua check 1": both ways
		last					= 0.f;
		g_SpatialSpace->q_ray	(near_line,0,STYPE_COLLIDEABLE,position,direction,distance);
		for (u32 i=0; i<near_line.size(); i++)	{
			CObject				*object = near_line[i]->dcast_CObject();
			CEntityAlive		*alive = object && object!=self ? smart_cast<CEntityAlive*>(object) : 0;
			if (!alive || ((member || enemy) && (self->is_relation_enemy(alive) ? enemy : member)))	continue;
			last				= _max(last,position.distance_to(near_line[i]->spatial.sphere.P) + near_line[i]->spatial.sphere.R + 1.f);
		}
		last					= _min(last,distance);
		xr_near_asked[0]++;
		if (last!=quick && xr_near_asked[1]++<20)	Msg("! near the line: %f, of the living %f",last,quick);
		return					(last);
	}
	g_SpatialSpace->q_ray		(near_line,0,STYPE_COLLIDEABLE,position,direction,distance);
	for (u32 i=0; i<near_line.size(); i++)	{
		CObject					*object = near_line[i]->dcast_CObject();
		CEntityAlive			*alive = object && object!=self ? smart_cast<CEntityAlive*>(object) : 0;
		if (!alive)				continue;
		if (!xr_aim_short)		return (distance);
		if ((member || enemy) && (self->is_relation_enemy(alive) ? enemy : member))	continue;
		last					= _max(last,position.distance_to(near_line[i]->spatial.sphere.P) + near_line[i]->spatial.sphere.R + 1.f);
	}
	return						(_min(last,distance));
}

// can_kill_entity_from. A ray tells whether an enemy or a friend is in the line of fire, and how far the line is free. If that is
// "needed" far already and nobody alive is near the line, the ray can add nothing and is left out
int		xr_aim_share	= 0;	// "g_aim_share": the rays after the middle one all at once, on the cores that have time
struct xr_aims				{ xr_picks P[4]; };
static void					xr_aim_one	(void* arg, int i)	{ xr_pick_one(&((xr_aims*)arg)->P[i],0); }
u32		xr_aim_n[7];	u64	xr_aim_t[4];	// "profile": checks, rays, rays by how far the line was known to be free or not, checks again, full ones; ticks: whole, rays, who is near
void CAI_Stalker::xr_aim_rays		(const Fvector &position, const Fvector &direction, float distance, float needed)
{
	const float				angle = 1.f*PI_DIV_8*.5f;
	static const float		turns[5][2] = {{0.f,0.f},{-1.f,0.f},{1.f,0.f},{0.f,-1.f},{0.f,1.f}};
	float					yaw, pitch;
	direction.getHP			(yaw,pitch);
	m_pick_distance			= 0.f;
	m_pick_exact			= true;
	rq_storage.r_clear		();
	xr_aim_n[0]++;	if (needed==flt_max)	xr_aim_n[4]++;
	struct whole { u64 b; ~whole() { xr_aim_t[0] += CPU::QPC()-b; } } counted = {CPU::QPC()};
	for (int i=0; i<5; i++)	{
		Fvector				line = direction;
		if (i)				line.setHP(yaw + turns[i][0]*angle,pitch + turns[i][1]*angle);
		float				length = distance;
		if (m_pick_distance >= needed)	{
			const u64		b = CPU::QPC();
			length			= xr_somebody_on(this,m_near_line,position,line,distance,m_can_kill_member,m_can_kill_enemy);
			xr_aim_t[2]		+= CPU::QPC()-b;
			if (length <= 0.f)	{
				m_pick_exact	= false;
				xr_aim_checks[1]++;
				continue;
			}
			if (!i)			length = distance;		// how far the middle one is free is asked next
			else if (length < distance)	{ m_pick_exact = false; xr_aim_checks[2]++; }
		}
		xr_aim_checks[0]++;
		xr_aim_n[m_pick_distance>=needed?2:3]++;	xr_aim_n[1]++;
		const u64			b = CPU::QPC();
		can_kill_entity		(position,line,length,rq_storage);
		xr_aim_t[1]			+= CPU::QPC()-b;
		if (m_can_kill_member && m_can_kill_enemy)
			return;
		if (i || !xr_aim_share || xr_pool_helpers<=0)	continue;

		// The other four. Which of them are needed is decided with what the middle one told; one more or less than one after the other would take makes no
		// difference to the answers, they are put together in the old order and with the old end
		const float			threshold = memory().visual().transparency_threshold();
		ray_query_param		one(this,threshold,distance), two(one), three(one), four(one);
		ray_query_param*	all[4] = {&one,&two,&three,&four};
		xr_aims				A;
		int					n = 0;
		for (int k=1; k<5; k++)	{
			Fvector			other;
			other.setHP		(yaw + turns[k][0]*angle,pitch + turns[k][1]*angle);
			float			far_ = distance;
			if (m_pick_distance >= needed)	{
				const u64	b2 = CPU::QPC();
				far_		= xr_somebody_on(this,m_near_line,position,other,distance,m_can_kill_member,m_can_kill_enemy);
				xr_aim_t[2]	+= CPU::QPC()-b2;
				if (far_ < distance)	m_pick_exact = false;
				if (far_ <= 0.f)		{ xr_aim_checks[1]++; continue; }
				if (far_ < distance)	xr_aim_checks[2]++;
			}
			ray_query_param	*p = all[n];
			p->m_pick_distance	= far_;
			p->m_judge_later	= true;
			xr_picks		&P = A.P[n++];
			P.position		= position;	P.direction[0] = other;	P.distance = far_;	P.params[0] = p;	P.self = this;
		}
		if (!n)				return;
		xr_aim_checks[0]	+= n;	xr_aim_n[1] += n;	xr_aim_n[m_pick_distance>=needed?2:3] += n;
		const u64			b3 = CPU::QPC();
		if (n==1)			xr_aim_one(&A,0);
		else				xr_pool_run(&xr_aim_one,&A,n);
		xr_aim_t[1]			+= CPU::QPC()-b3;
		for (int k=0; k<n; k++)	{
			if (all[k]->m_hit)	{
				if (is_relation_enemy(all[k]->m_hit))	m_can_kill_enemy = true;
				else									m_can_kill_member = true;
			}
			m_pick_distance	= _max(m_pick_distance,all[k]->m_pick_distance);
			if (m_can_kill_member && m_can_kill_enemy)	return;
		}
		return;
	}
}

// update_can_kill_info for who asks only whether the line is free "needed" far, or not at all how far
void CAI_Stalker::xr_aim_info		(float needed)
{
	if (!xr_light_ai || xr_fast_check == 2)	{
		update_can_kill_info	();
		return;
	}
	const bool				again = m_pick_frame_id == Device.dwFrame;
	if (again && (m_pick_exact || m_pick_distance >= needed))
		return;

	const bool				member = m_can_kill_member, enemy = m_can_kill_enemy;
	m_pick_frame_id			= Device.dwFrame;
	m_can_kill_member		= false;
	m_can_kill_enemy		= false;
	Fvector					position, direction;
	g_fireParams			(0,position,direction);
	xr_aim_rays				(position,direction,start_pick_distance(),again ? flt_max : needed);
	if (again)	{			// of this frame they are known
		m_can_kill_member	= member;
		m_can_kill_enemy	= enemy;
		return;
	}
	if (xr_fast_check != 1)
		return;

	// both ways
	const bool				here_member = m_can_kill_member, here_enemy = m_can_kill_enemy, here_far = m_pick_distance >= needed;
	m_can_kill_member		= false;
	m_can_kill_enemy		= false;
	can_kill_entity_from	(position,direction,start_pick_distance());
	m_pick_exact			= true;
	xr_fast_asked[5]++;
	if ((here_member != m_can_kill_member || here_enemy != m_can_kill_enemy || here_far != (m_pick_distance >= needed)) && xr_fast_wrong[5]++ < 50)
		Msg					("! aim check of %s: friend %d enemy %d far %d, here %d %d %d",*cName(),m_can_kill_member,m_can_kill_enemy,m_pick_distance >= needed,here_member,here_enemy,here_far);
}
#endif

void CAI_Stalker::update_can_kill_info	()
{
#ifdef XR_PORT
	if (m_pick_frame_id != Device.dwFrame)	m_pick_exact = true;
#endif
	if (m_pick_frame_id == Device.dwFrame)
		return;

	m_pick_frame_id			= Device.dwFrame;
	m_can_kill_member		= false;
	m_can_kill_enemy		= false;

	Fvector					position, direction;
	VERIFY					(inventory().ActiveItem());
	g_fireParams			(0,position,direction);
	const u64				b = CPU::QPC();
	can_kill_entity_from	(position,direction,start_pick_distance());
	xr_aim_n[5]++;			xr_aim_t[3] += CPU::QPC()-b;
}

bool CAI_Stalker::undetected_anomaly	()
{
	return					(inside_anomaly() || brain().CStalkerPlanner::m_storage.property(StalkerDecisionSpace::eWorldPropertyAnomaly));
}

bool CAI_Stalker::inside_anomaly		()
{
	xr_vector<CObject*>::const_iterator	I = feel_touch.begin();
	xr_vector<CObject*>::const_iterator	E = feel_touch.end();
	for ( ; I != E; ++I) {
		CCustomZone			*zone = smart_cast<CCustomZone*>(*I);
		if (zone) {
			if (smart_cast<CRadioactiveZone*>(zone))
				continue;

			return			(true);
		}
	}
	return					(false);
}

bool CAI_Stalker::zoom_state			() const
{
	if (!inventory().ActiveItem())
		return				(false);

	if ((movement().movement_type() != eMovementTypeStand) && (movement().body_state() != eBodyStateCrouch) && !movement().path_completed())
		return				(false);

	switch (CObjectHandler::planner().current_action_state_id()) {
		case ObjectHandlerSpace::eWorldOperatorAim1 :
		case ObjectHandlerSpace::eWorldOperatorAim2 :
		case ObjectHandlerSpace::eWorldOperatorAimingReady1 :
		case ObjectHandlerSpace::eWorldOperatorAimingReady2 :
		case ObjectHandlerSpace::eWorldOperatorQueueWait1 :
		case ObjectHandlerSpace::eWorldOperatorQueueWait2 :
		case ObjectHandlerSpace::eWorldOperatorFire1 :
		// we need this 2 operators to prevent fov/range switching
		case ObjectHandlerSpace::eWorldOperatorReload1 :
		case ObjectHandlerSpace::eWorldOperatorReload2 :
		case ObjectHandlerSpace::eWorldOperatorForceReload1 :
		case ObjectHandlerSpace::eWorldOperatorForceReload2 :
			return			(true);
	}

	return					(false);
}

void CAI_Stalker::update_range_fov		(float &new_range, float &new_fov, float start_range, float start_fov)
{
	float					range = start_range, fov = start_fov;

	if (zoom_state())
		inventory().ActiveItem()->modify_holder_params(range,fov);

	return					(inherited::update_range_fov(new_range,new_fov,range,fov));
}

bool CAI_Stalker::fire_make_sense		()
{
	// if we do not have an enemy
	const CEntityAlive		*enemy = memory().enemy().selected();
	if (!enemy)
		return				(false);

#ifdef XR_PORT
	if (inventory().ActiveItem())	// a little more than the two tests of the distance below need
		xr_aim_info			(_max(Position().distance_to(enemy->Position()) - PRECISE_DISTANCE,NEAR_DISTANCE) + .01f);
#endif
	if ((pick_distance() + PRECISE_DISTANCE) < Position().distance_to(enemy->Position()))
		return				(false);

	if (_abs(Position().y - enemy->Position().y) > FLOOR_DISTANCE)
		return				(false);

	if (pick_distance() < NEAR_DISTANCE)
		return				(false);

	if (memory().visual().visible_right_now(enemy))
		return				(true);

	u32						last_time_seen = memory().visual().visible_object_time_last_seen(enemy);
	if (last_time_seen == u32(-1))
		return				(false);

	if (Device.dwTimeGlobal > last_time_seen + FIRE_MAKE_SENSE_INTERVAL)
		return				(false);

	// if we do not have a weapon
	if (!best_weapon())
		return				(false);

	// if we do not have automatic weapon
	if (best_weapon()->object().ef_weapon_type() != 6)
		return				(false);

	return					(true);
}

// shot effector stuff
void CAI_Stalker::on_weapon_shot_start		(CWeapon *weapon)
{
	weapon_shot_effector().SetRndSeed	(m_weapon_shot_random_seed);
	weapon_shot_effector().Shot			(weapon->camDispersion + weapon->camDispersionInc*float(weapon->ShotsFired()));
}

void CAI_Stalker::on_weapon_shot_stop		(CWeapon *weapon)
{
}

void CAI_Stalker::on_weapon_hide			(CWeapon *weapon)
{
}

void CAI_Stalker::notify_on_wounded_or_killed	(CObject *object)
{
	CAI_Stalker							*stalker = smart_cast<CAI_Stalker*>(object);
	if (!stalker)
		return;

	stalker->on_enemy_wounded_or_killed	(this);

	typedef CAgentCorpseManager::MEMBER_CORPSES	MEMBER_CORPSES;

	const MEMBER_CORPSES				&corpses = agent_manager().corpse().corpses();
	if (std::find(corpses.begin(),corpses.end(),this) != corpses.end())
		return;

	agent_manager().corpse().register_corpse(this);
}

void CAI_Stalker::notify_on_wounded_or_killed	()
{
	ALife::_OBJECT_ID					last_hit_object_id = memory().hit().last_hit_object_id();
	if (last_hit_object_id == ALife::_OBJECT_ID(-1))
		return;

	CObject								*object = Level().Objects.net_Find(last_hit_object_id);
	if (!object)
		return;

	notify_on_wounded_or_killed			(object);
}

void CAI_Stalker::wounded					(bool value)
{
	if (m_wounded == value)
		return;

	if (value)
		notify_on_wounded_or_killed	();

	m_wounded				= value;

	if(!m_wounded && g_Alive())
		character_physics_support()->CreateCharacter();

	if (!m_wounded)
		return;

	character_physics_support()->movement()->DestroyCharacter();

	if (!agent_manager().member().registered_in_combat(this))
		return;

	agent_manager().member().unregister_in_combat	(this);
}

bool CAI_Stalker::wounded					(const CRestrictedObject *object) const
{
	if (!wounded())
		return				(false);

	VERIFY					(object);
	if (!object->accessible(Position()))
		return				(false);
	
	if (!object->accessible(ai_location().level_vertex_id()))
		return				(false);

	return					(true);
}

bool CAI_Stalker::use_default_throw_force	()
{
	return					(false);
}

bool CAI_Stalker::use_throw_randomness		()
{
	return					(false);
}

float CAI_Stalker::missile_throw_force		() 
{
	update_throw_params		();
	VERIFY					(_valid(m_throw_force));
	return					(m_throw_force);
}

void CAI_Stalker::throw_target				(const Fvector &position)
{
	float					distance_to_sqr = position.distance_to_sqr(m_throw_target);
	m_throw_actual			= m_throw_actual && (distance_to_sqr < _sqr(.1f));
	m_throw_target			= position;
}

void CAI_Stalker::update_throw_params		()
{
	if (m_throw_actual) {
		if (m_computed_object_position.similar(Position())) {
			if (m_computed_object_direction.similar(Direction())) {
				VERIFY		(_valid(m_throw_force));
				return;
			}
		}
	}

	m_throw_actual			= true;
	m_computed_object_position	= Position();
	m_computed_object_direction	= Direction();

	m_throw_position		= eye_matrix.c;

	// computing velocity with minimum magnitude
	Fvector					velocity;
	velocity.sub			(m_throw_target,m_throw_position);
	float					time = ThrowMinVelTime(velocity,ph_world->Gravity());
	TransferenceToThrowVel	(velocity,time,ph_world->Gravity());
	m_throw_force			= velocity.magnitude();
	m_throw_direction		= velocity.normalize();
	VERIFY					(_valid(m_throw_force));
}

bool CAI_Stalker::critically_wounded		()
{
	if (critical_wound_type() == critical_wound_type_dummy)
		return					(false);

	if (!brain().CStalkerPlanner::m_storage.property(StalkerDecisionSpace::eWorldPropertyCriticallyWounded)) {
		critical_wounded_state_stop	();
		return						(false);
	}

	return						(true);
}

bool CAI_Stalker::critical_wound_external_conditions_suitable()
{
	if (movement().body_state() != eBodyStateStand)
		return						(false);

	if (animation().non_script_need_update())
		return						(false);

	CWeapon							*active_weapon = smart_cast<CWeapon*>(inventory().ActiveItem());
	if (!active_weapon)
		return						(false);

	switch (active_weapon->animation_slot()) {
		case 1: // pistols
		case 2: // automatic weapon
		case 3: // rifles
			break;
		default:
			return					(false);
	}

	if (!agent_manager().member().registered_in_combat(this))
		return						(false);

//	Msg								("%6d executing critical hit",Device.dwTimeGlobal);
	animation().global().make_inactual	();
	return							(true);
}

void CAI_Stalker::remove_critical_hit			()
{
	brain().CStalkerPlanner::m_storage.set_property	(
		StalkerDecisionSpace::eWorldPropertyCriticallyWounded,
		false
	);

	animation().global().remove_callback(
		CStalkerAnimationPair::CALLBACK_ID(
			this,
			&CAI_Stalker::remove_critical_hit
		)
	);
}

void CAI_Stalker::critical_wounded_state_start	()
{
	brain().CStalkerPlanner::m_storage.set_property(
		StalkerDecisionSpace::eWorldPropertyCriticallyWounded,
		true
	);

	animation().global().add_callback	(
		CStalkerAnimationPair::CALLBACK_ID(
			this,
			&CAI_Stalker::remove_critical_hit
		)
	);
}

bool CAI_Stalker::can_cry_enemy_is_wounded		() const
{
	if (!brain().initialized())
		return						(false);

	if (brain().current_action_id() != StalkerDecisionSpace::eWorldOperatorCombatPlanner)
		return						(false);

	typedef CActionPlannerActionScript<CAI_Stalker>	planner_type;
	planner_type					*planner = smart_cast<planner_type*>(&brain().current_action());
	VERIFY							(planner);

	switch (planner->current_action_id()) {
		case StalkerDecisionSpace::eWorldOperatorGetReadyToKill:
		case StalkerDecisionSpace::eWorldOperatorGetReadyToDetour:
		case StalkerDecisionSpace::eWorldOperatorKillEnemy:
		case StalkerDecisionSpace::eWorldOperatorTakeCover:
		case StalkerDecisionSpace::eWorldOperatorLookOut:
		case StalkerDecisionSpace::eWorldOperatorHoldPosition:
		case StalkerDecisionSpace::eWorldOperatorDetourEnemy:
		case StalkerDecisionSpace::eWorldOperatorSearchEnemy:
		case StalkerDecisionSpace::eWorldOperatorKillEnemyIfNotVisible:
		case StalkerDecisionSpace::eWorldOperatorKillEnemyIfCriticallyWounded:
			return					(true);
		case StalkerDecisionSpace::eWorldOperatorGetItemToKill:
		case StalkerDecisionSpace::eWorldOperatorRetreatFromEnemy:
		case StalkerDecisionSpace::eWorldOperatorPostCombatWait:
		case StalkerDecisionSpace::eWorldOperatorHideFromGrenade:
		case StalkerDecisionSpace::eWorldOperatorSuddenAttack:
		case StalkerDecisionSpace::eWorldOperatorKillEnemyIfPlayerOnThePath:
		case StalkerDecisionSpace::eWorldOperatorKillWoundedEnemy:
		case StalkerDecisionSpace::eWorldOperatorCriticallyWounded:
			return					(false);
		default : NODEFAULT;
	}
#ifdef DEBUG
	return							(false);
#endif // DEBUG
}

void CAI_Stalker::on_critical_wound_initiator	(const CAI_Stalker *critically_wounded)
{
	if (!can_cry_enemy_is_wounded())
		return;

	sound().play					(eStalkerSoundEnemyCriticallyWounded);
}

void CAI_Stalker::on_enemy_wounded_or_killed	(const CAI_Stalker *wounded_or_killed)
{
	if (!can_cry_enemy_is_wounded())
		return;

	sound().play					(eStalkerSoundEnemyKilledOrWounded);
}

bool CAI_Stalker::can_kill_member							()
{
	if (!animation().script_animations().empty())
		return				(false);

#ifdef XR_PORT
	xr_aim_info				(0.f);
#else
	update_can_kill_info	();
#endif
	return					(m_can_kill_member);
}

bool CAI_Stalker::can_kill_enemy							()
{
	VERIFY					(inventory().ActiveItem());
#ifdef XR_PORT
	xr_aim_info				(0.f);
#else
	update_can_kill_info	();
#endif
	return					(m_can_kill_enemy);
}
