// Turning the console to aim ("g_gyro_aim": always, only while aiming, off; "g_gyro_sens") and the aim assist ("g_aim_assist": how much slower the
// stick turns the view while the crosshair is on an enemy, or nearly). platform/src/input_port.cpp asks once a frame. The sensor, and who is near the
// crosshair, are the fourth core's (platform/src/xr_aim.cpp); here is only what must happen between two frames: the turn itself and where enemies stand.
// The assist neither turns the view nor changes where bullets go.
#include "pch_script.h"
#include "Actor.h"
#include "actor_memory.h"
#include "visual_memory_manager.h"
#include "Inventory.h"
#include "Weapon.h"
#include "WeaponKnife.h"
#include "Level.h"
#include "relation_registry.h"
#include "xr_level_controller.h"
#include "../CameraBase.h"
#include "../../../platform/include/xr_aim.h"

extern ENGINE_API int	xr_gyro_mode;			// platform/src/input_port.cpp. 0: off, 1: only while aiming, 2: always
extern ENGINE_API float	xr_gyro_sens, xr_aim_assist;
extern bool				g_bDisableAllInput;

namespace {
u16			enemies[16];						// those in sight, looked up five times a second
int			enemy_count;
u32			enemies_at;
float		held;								// how much the assist holds, follows the answer softly

bool		hostile			(CEntityAlive* E, CActor* A)
{
	if (E->cast_base_monster())	return true;
	CInventoryOwner* O		= smart_cast<CInventoryOwner*>(E);
	return O && RELATION_REGISTRY().GetRelationType(O,smart_cast<CInventoryOwner*>(A))==ALife::eRelationTypeEnemy;
}
void		find_enemies	(CActor* A)
{
	enemies_at				= Device.dwTimeContinual;
	enemy_count				= 0;
	const CVisualMemoryManager&	V = A->memory().visual();
	const CVisualMemoryManager::VISIBLES&	all = V.objects();
	for (u32 i=0; i<all.size() && enemy_count<16; i++)
	{
		if (!all[i].m_object || !V.visible_now(all[i].m_object))	continue;
		CEntityAlive* E		= smart_cast<CEntityAlive*>(const_cast<CGameObject*>(all[i].m_object));
		if (E && E!=A && E->g_Alive() && hostile(E,A))	enemies[enemy_count++] = E->ID();
	}
}
}
// Returns by how much the stick turns the view: 1: as ever
float		xr_aim			(bool busy, float dt)
{
	CActor*			A		= g_pGameLevel && !busy && !g_bDisableAllInput && !Device.Paused()?smart_cast<CActor*>(Level().CurrentEntity()):0;
	if (A && (!A->g_Alive() || A->Holder()))	A = 0;
	CWeapon*		W		= A?smart_cast<CWeapon*>(A->inventory().ActiveItem()):0;
	const bool		turns	= A && (xr_gyro_mode==2 || (xr_gyro_mode==1 && A->IsZoomAimingMode()));
	CCameraBase*	C		= A?A->cam_Active():0;
	const float		zoom	= C?C->f_fov/g_fov:1.f;
	xr_gyro_run		(turns);
	if (turns)
	{
		float		left, up;
		xr_gyro_take			(left,up);
		const float	k		= xr_gyro_sens*zoom/A->GetLookFactor();		// through a scope it is as much slower as the stick is
		if (left!=0.f)			C->Move(left>0.f?kLEFT:kRIGHT,_abs(left)*k);
		if (up!=0.f)			C->Move(up>0.f?kDOWN:kUP,_abs(up)*k);			// the names are those of the angle, not of the view
	}
	// The assist: for whoever has something to shoot with in hand
	if (!A || !W || smart_cast<CWeaponKnife*>(W) || xr_aim_assist<=0.f)	{ held = 0.f; enemy_count = 0; return 1.f; }
	if (Device.dwTimeContinual-enemies_at>=200)	find_enemies(A);
	xr_aim_view		v;
	v.count					= 0;
	for (int i=0; i<enemy_count; i++)
	{
		CEntityAlive*	E	= smart_cast<CEntityAlive*>(Level().Objects.net_Find(enemies[i]));
		if (!E || !E->g_Alive())	continue;
		Fvector		c;		E->Center(c);
		const Fvector&	p	= E->Position();
		xr_aim_target&	t	= v.who[v.count++];
		t.x = p.x; t.y = p.y; t.z = p.z;
		t.height			= _max(2.f*(c.y-p.y),.3f);
		t.radius			= E->cast_base_monster()?_max(.35f,.5f*E->Radius()):.35f;
	}
	float			near_by	= 0.f;
	if (v.count)
	{
		Fvector		n;
		C->Get				(*(Fvector*)v.eye,*(Fvector*)v.dir,n);
		v.range				= deg2rad(3.f)*zoom;
		xr_aim_ask			(v);
		near_by				= xr_aim_near();
	}
	held					+= (near_by-held)*_min(dt*20.f,1.f);
	return					1.f-.6f*xr_aim_assist*held;
}
