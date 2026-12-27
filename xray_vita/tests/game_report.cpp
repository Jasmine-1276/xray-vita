// What the game is doing, once a second, for the PC test. XR_REPORT=2 also lists everyone nearby.
#include "pch_script.h"
#include "../x_ray.h"
#include "Actor.h"
#include "ActorCondition.h"
#include "HUDManager.h"
#include "Inventory.h"
#include "Level.h"
#include "ai_space.h"
#include "action_planner.h"
#include "ai/monsters/basemonster/base_monster.h"
#include "ai/stalker/ai_stalker.h"
#include "alife_object_registry.h"
#include "alife_simulator.h"
#include "character_info.h"
#include "date_time.h"
#include "game_graph.h"
#include "script_engine.h"
#include "stalker_planner.h"
#include "ui/UIDialogWnd.h"
#include "UIDialogHolder.h"
#include "UI.h"
#include "../../../platform/include/xr_pad.h"

void game_report() {
    static u32 last, frames, skipped;
    ++frames;
    if (Device.dwTimeGlobal < last + 1000) return;
    const u32 ms = Device.dwTimeGlobal - last;
    last = Device.dwTimeGlobal;
    CActor* actor = g_pGameLevel ? smart_cast<CActor*>(Level().CurrentEntity()) : 0;
    if (!actor) { ++skipped; frames = 0; return; }
    u32 hours, minutes, seconds, milli, year, month, day;
    split_time(Level().GetGameTime(), year, month, day, hours, minutes, seconds, milli);
    u32 stalkers = 0, dead = 0, monsters = 0;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i) {
        CObject* o = Level().Objects.o_get_by_iterator(i);
        CAI_Stalker* s = smart_cast<CAI_Stalker*>(o);
        CBaseMonster* m = s ? 0 : smart_cast<CBaseMonster*>(o);
        if (s) ++stalkers;
        if (m) ++monsters;
        if ((s && !s->g_Alive()) || (m && !m->g_Alive())) ++dead;
    }
    const Fvector& p = actor->Position();
    CUIDialogWnd* window = HUD().GetUI() ? HUD().GetUI()->MainInputReceiver() : 0;
    printf("[%5.1f] %2u fps | %02u:%02u | at %.1f %.1f %.1f look %.2f | health %.2f | items %u | online %u, %u people, %u animals, %u dead | alife %u | %s lua %u KB, memory %u KB\n",
           Device.fTimeGlobal, frames * 1000 / ms, hours, minutes, p.x, p.y, p.z, actor->Orientation().yaw, actor->GetfHealth(), u32(actor->inventory().m_all.size()),
           Level().Objects.o_count(), stalkers, monsters, dead, ai().get_alife() ? u32(ai().alife().objects().objects().size()) : 0,
           window ? "window open |" : "", u32(lua_gc(ai().script_engine().lua(), LUA_GCCOUNT, 0)), Memory.mem_usage() / 1024);
    const char* more = getenv("XR_REPORT");
    static u32 count;
    if (more && *more == '2' && count++ % 5 == 0)
        for (u32 i = 0; i < Level().Objects.o_count(); ++i) {
            CObject* o = Level().Objects.o_get_by_iterator(i);
            CAI_Stalker* s = smart_cast<CAI_Stalker*>(o);
            if (!s && !smart_cast<CBaseMonster*>(o)) continue;
            const Fvector& q = o->Position();
            printf("    %-28s %6.1f m  (%.1f %.1f %.1f)  health %.2f", *o->cName(), q.distance_to(p), q.x, q.y, q.z, smart_cast<CEntityAlive*>(o)->GetfHealth());
            if (s && s->g_Alive() && s->brain().initialized()) printf("  action %u", u32(s->brain().current_action_id()));
            puts("");
        }
    frames = 0;
}

bool game_paused() { return !!Device.Paused(); }
double xr_script_time();
// Seconds since the loading screen went away, -1 before.
double game_world_time() {
    static double since;
    if (!since && g_pGameLevel && g_pGameLevel->CurrentEntity() && !pApp->loading() && !Device.dwPrecacheFrame) since = xr_script_time();
    return since ? xr_script_time() - since : -1;
}

// For XR_TICK: the number of the object that the player looks at, as for "use", and of the open menu's kind (0: none)
int game_target() {
    if (!g_pGameLevel || !g_pGameLevel->pHUD || !Level().CurrentEntity() || !HUD().GetUI()) return -1;
    CObject* o = HUD().GetCurrentRayQuery().O;
    return o && HUD().GetCurrentRayQuery().range < 2.f ? int(o->ID()) : -1;
}
int game_menu() { return g_pGameLevel && g_pGameLevel->pHUD && HUD().GetUI() && HUD().GetUI()->MainInputReceiver() ? 1 : 0; }
