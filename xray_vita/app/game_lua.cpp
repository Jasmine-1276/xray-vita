#include <sstream>
#include <string>
#include <vector>
// For tests: a line of the game's own script language, run at once.
#include "pch_script.h"
#include "Level.h"
#include "ai_space.h"
#include "Actor.h"
#include "../CameraBase.h"
#include "../ResourceManager.h"
#include "script_engine.h"
#include "eatable_item.h"
#include "ai/stalker/ai_stalker.h"
#include "memory_manager.h"
#include "visual_memory_manager.h"
#include "ai_space.h"
#include "level_graph.h"
#include "../SkeletonCustom.h"
#include "../XR_IOConsole.h"
#include "xrMessages.h"
#include "Inventory.h"
#include "xr_level_controller.h"
#include <algorithm>
#include <map>
#include <string>
#include <vector>

// "lua times 1" starts, "lua times 0" logs: the time in each script function and each engine function scripts call,
// without the functions called from there. The clock itself slows short functions down, so compare only roughly.
namespace {
struct Entry { u64 own = 0, all = 0; u32 count = 0; };
struct Open { Entry* e; u64 start, inside; Entry* root; struct Spent* node; };
struct Spent { Entry e; std::map<const std::string*, Spent> in; };   // "lua times 2": who called what
Spent tree;
std::map<std::string, Entry> fields, roots;   // "lua times 2": which fields of objects are read, and the time by what the engine called
bool detail;
std::map<std::pair<const void*, int>, Entry> entries;
std::map<std::pair<const void*, int>, std::string> names;
std::vector<Open> stack;
lua_State* watched;
u64 began;

void hook(lua_State* l, lua_Debug* ar) {
    if (l != watched) return;   // coroutines have a stack of their own
    const u64 now = CPU::QPC();
    if (ar->event == LUA_HOOKCALL) {
        lua_getinfo(l, "S", ar);
        std::pair<const void*, int> key(ar->source, ar->linedefined);
        if (*ar->what == 'C') { lua_getinfo(l, "n", ar); key.first = ar->name ? (const void*)ar->name : "?"; }
        Entry& e = entries[key];
        if (!e.count) names[key] = *ar->what == 'C' ? std::string("engine: ") + (ar->name ? ar->name : "?") : std::string(ar->short_src) + ":" + std::to_string(ar->linedefined);
        e.count++;
        if (stack.size() > 180) stack.clear();   // an error skipped some returns
        Entry* root = 0;
        if (detail && *ar->what == 'C' && !ar->name) {
            const char* field = lua_getlocal(l, ar, 2) ? (lua_type(l, -1) == LUA_TSTRING ? lua_tostring(l, -1) : lua_typename(l, lua_type(l, -1))) : 0;
            char s[160]; lua_Debug by; const bool known = lua_getstack(l, 1, &by) && lua_getinfo(l, "S", &by);
            const char* file = known ? strrchr(by.short_src, '\\') : 0;
            snprintf(s, sizeof(s), "%.50s in %.60s:%d", field ? field : "(nothing)", file ? file + 1 : known ? by.short_src : "?", known ? by.linedefined : 0);
            if (field) lua_pop(l, 1);
            root = &fields[s]; root->count++;
        } else if (detail && stack.empty()) { root = &roots[names[key]]; root->count++; }
        Spent* node = 0;
        if (detail) { Spent* up = stack.empty() ? &tree : stack.back().node; if (up && stack.size() < 12) { node = &up->in[&names[key]]; node->e.count++; } }
        stack.push_back({&e, CPU::QPC(), 0, root, node});
    } else if (!stack.empty()) {
        Open o = stack.back(); stack.pop_back();
        const u64 all = now - o.start;
        o.e->all += all; o.e->own += all - std::min(all, o.inside);
        if (o.node) o.node->e.all += all;
        if (o.root) { o.root->all += all; o.root->own += all - std::min(all, o.inside); }
        if (!stack.empty()) stack.back().inside += all;
    }
}
}

static void show_tree(const Spent& n, int depth, u64 least, float ms, float seconds) {
    std::vector<std::pair<const std::string*, const Spent*>> v;
    for (auto& i : n.in) if (i.second.e.all >= least) v.push_back({i.first, &i.second});
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second->e.all > b.second->e.all; });
    for (auto& i : v) {
        const size_t cut = i.first->find_last_of("\\/");
        Msg("* [tree] %*s%.2f ms a second, %.0f calls: %s", depth * 2, "", i.second->e.all * ms / seconds, i.second->e.count / seconds, i.first->c_str() + (cut == std::string::npos ? 0 : cut + 1));
        show_tree(*i.second, depth + 1, least, ms, seconds);
    }
}
static void show(const char* what, std::map<std::string, Entry>& m, float ms, float seconds) {
    std::vector<std::pair<Entry, std::string>> v; u64 sum = 0; u32 calls = 0;
    for (auto& e : m) { v.push_back({e.second, e.first}); sum += e.second.all; calls += e.second.count; }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first.all > b.first.all; });
    Msg("* [lua] %s: %.1f ms a second, %.0f calls a second", what, sum * ms / seconds, calls / seconds);
    for (u32 i = 0; i < v.size() && i < 40; i++) {
        const size_t cut = v[i].second.find_last_of("\\/");
        Msg("* [lua]   %6.2f ms a second, %.1f calls, %.3f ms each: %s", v[i].first.all * ms / seconds, v[i].first.count / seconds, v[i].first.all * ms / v[i].first.count, v[i].second.c_str() + (cut == std::string::npos ? 0 : cut + 1));
    }
}

void game_lua_times(bool on, bool details) {
    lua_State* l = ai().script_engine().lua();
    if (on) { detail = details; tree = Spent(); fields.clear(); roots.clear(); entries.clear(); names.clear(); stack.clear(); watched = l; began = CPU::QPC(); lua_sethook(l, hook, LUA_MASKCALL | LUA_MASKRET, 0); return; }
    lua_sethook(l, 0, 0, 0);
    std::vector<std::pair<Entry, std::string>> v; u64 sum = 0;
    for (auto& e : entries) { v.push_back({e.second, names[e.first]}); sum += e.second.own; }
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first.own > b.first.own; });
    const float ms = 1000.f / CPU::qpc_freq, seconds = float(CPU::QPC() - began) / CPU::qpc_freq;
    Msg("* [lua] %.1f ms a second in scripts, over %.0f s", sum * ms / seconds, seconds);
    for (u32 i = 0; i < v.size() && i < 45; i++) {
        const std::string& n = v[i].second; size_t cut = n.find_last_of("\\/");
        Msg("* [lua] %6.2f ms a second (%.2f with inner), %.0f calls: %s", v[i].first.own * ms / seconds, v[i].first.all * ms / seconds, v[i].first.count / seconds, cut == std::string::npos ? n.c_str() : n.c_str() + cut + 1);
    }
    if (detail) { show_tree(tree, 0, sum / 80, ms, seconds); show("by what the engine called", roots, ms, seconds); show("unnamed engine functions, by field", fields, ms, seconds); }
}

#ifndef __vita__
// "lua samples 1", later "lua samples 0" (PC): where this thread is, 4000 times a second, as addresses in samples.txt
#include <execinfo.h>
#include <signal.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
extern "C" {
#include "lstate.h"
#include "lobject.h"
}
static const int most = 220000, deep = 48, calls = 12;
static char way[most];
static Proto* scripts[most][calls];   // the script functions under way, innermost first
static lua_State* sampled;
static void* (*taken)[deep];
static int depth[most], takes;
extern ENGINE_API volatile bool xr_second_runs;   // then the script state is the other thread's: not to be looked at
static void take(int) { const int e = errno; if (takes < most) { 
    depth[takes] = backtrace(taken[takes], deep); int n = 0;
    if (!xr_second_runs) for (CallInfo* c = sampled->ci; c > sampled->base_ci && n < calls; c--)
        if (c->func && ttype(c->func) == LUA_TFUNCTION && !clvalue(c->func)->c.isC) scripts[takes][n++] = clvalue(c->func)->l.p;
    if (n < calls) scripts[takes][n] = 0;
    way[takes] = char(xr_fast_check);
    takes++; } errno = e; }
static void game_lua_samples(bool on) {
    static timer_t timer; static bool running;
    if (on && !running) {
        if (!taken) taken = (void* (*)[deep])calloc(most, sizeof(*taken));
        takes = 0; sampled = ai().script_engine().lua(); void* warm[4]; backtrace(warm, 4);
        struct sigaction a = {}; a.sa_handler = take; a.sa_flags = SA_RESTART; sigaction(SIGRTMIN + 3, &a, 0);
        sigevent e = {}; e.sigev_notify = SIGEV_THREAD_ID; e.sigev_signo = SIGRTMIN + 3; e._sigev_un._tid = syscall(SYS_gettid);
        timer_create(CLOCK_MONOTONIC, &e, &timer);
        itimerspec s = {{0, 100000}, {0, 100000}}; timer_settime(timer, 0, &s, 0); running = true;
    } else if (!on && running) {
        timer_delete(timer); running = false;
        if (FILE* f = fopen("samples.txt", "w")) { for (int i = 0; i < takes; i++) { for (int k = 0; k < depth[i]; k++) fprintf(f, "%p ", taken[i][k]); 
            for (int k = 0; k < calls && scripts[i][k]; k++) { const char* n = getstr(scripts[i][k]->source), *c = strrchr(n, '\\'); fprintf(f, "@%s:%d ", c ? c + 1 : n, scripts[i][k]->linedefined); }
            fprintf(f, "#%d\n", way[i]); } fclose(f); }
        Msg("lua: %d samples", takes);
    }
}
#endif

#ifndef __vita__
void game_passes(bool models) {   // logs the passes of all shaders, if wanted with those of every model there is
    if (models) {
        Device.Resources->DeferredLoad(TRUE);
        xr_vector<LPSTR>* const files = FS.file_list_open("$game_meshes$", FS_ListFiles);
        unsigned n = 0;
        for (size_t i = 0; files && i < files->size(); ++i)
            if (strstr((*files)[i], ".ogf") && !(getenv("XR_NOT") && strstr(getenv("XR_NOT"), (*files)[i]))) {   // XR_NOT: names of those with too few textures
                Msg("[model] %s", (*files)[i]);
                ::Render->model_Create((*files)[i]);   // kept, so that its shaders are
                ++n;
            }
        if (files) FS.file_list_close(*const_cast<xr_vector<LPSTR>**>(&files));
        Msg("[models] %u", n);
    }
    Device.Resources->xr_dump_passes();
}
#endif
void game_look(float yaw, float pitch) {   // turns the present camera
    if (Actor() && Actor()->cam_Active()) Actor()->cam_Active()->Set(yaw, pitch, 0);
}
// "crowd 1" in now.txt: the camera follows the direction in which most people who fight the player stand, and what each number of people that were
// drawn costs is counted. "crowd 0" logs that. "crowd ab r_x r_y", after "crowd 1": each of these switches is set to 0 or 1 at random every second, and
// "crowd 0" logs what 0 and 1 of each cost in this same fight, with the error (one sigma, from the seconds' means); then they are as before. "crowd spot" first puts the player where most of them can be seen at once.
extern ENGINE_API u64 xr_thread_run();   // device.cpp
extern u32 xr_shots[3]; extern int xr_shots_counted;   // ai_stalker.cpp, Level_Bullet_Manager.cpp
namespace {
struct crowd_row { u32 frames = 0, slow = 0; double ms = 0, worst = 0; } crowd_rows[64];
bool crowd_on;
float crowd_yaw, crowd_pitch;
u32 crowd_next;
u64 crowd_last;
struct crowd_side { u32 frames = 0, slow = 0, seconds = 0; double ms = 0, sum = 0, squares = 0, run = 0, run_sum = 0, run_squares = 0; };
double crowd_run, crowd_turn_run; u64 crowd_run_last;   // ms the main thread worked, not waited
struct crowd_switch { std::string name, before; crowd_side side[2]; std::string value[2] = {"0", "1"}; };
std::vector<crowd_switch> crowd_switches;
u32 crowd_set, crowd_turn, crowd_settle;      // which of them are on, when the next turn comes, frames not counted after a change
u32 crowd_turn_frames, crowd_turn_slow; double crowd_turn_ms;
void crowd_new_turn() {
    if (crowd_turn_frames > 5) for (size_t k = 0; k < crowd_switches.size(); ++k) {
        crowd_side& S = crowd_switches[k].side[crowd_set >> k & 1];
        const double mean = crowd_turn_ms / crowd_turn_frames;
        ++S.seconds; S.sum += mean; S.squares += mean * mean;
        const double run = crowd_turn_run / crowd_turn_frames; S.run_sum += run; S.run_squares += run * run;
    }
    if (crowd_turn_frames > 5) Msg("#turn %u %u %u %.3f %.3f %u %u %u", crowd_set, crowd_turn_frames, crowd_turn_slow, crowd_turn_ms / crowd_turn_frames, crowd_turn_run / crowd_turn_frames, xr_shots[0], xr_shots[1], xr_shots[2]);   // scripts/out/turns.py
    xr_shots[0] = xr_shots[1] = xr_shots[2] = 0; xr_shots_counted = !crowd_switches.empty();
    crowd_turn_frames = crowd_turn_slow = 0; crowd_turn_ms = crowd_turn_run = 0; crowd_settle = 3;
    crowd_turn = Device.dwTimeGlobal + 1000;
    // Two turns belong together: the second has all switches the other way, so that what the fight itself does falls out. By the clock, not the game's
    // random numbers, which are the same in each repeated fight
    static bool second; static u32 mix;
    if (second) crowd_set ^= (1u << crowd_switches.size()) - 1;
    else { mix = (mix + u32(CPU::QPC())) * 2654435761u; crowd_set = (mix >> 16) & ((1u << crowd_switches.size()) - 1); }
    second = !second;
    for (size_t k = 0; k < crowd_switches.size(); ++k) Console->Execute((crowd_switches[k].name + " " + crowd_switches[k].value[crowd_set >> k & 1]).c_str());
}
std::vector<CAI_Stalker*> crowd_people(const Fvector& at, float within) {
    std::vector<CAI_Stalker*> out;
    for (u32 i = 0; i < Level().Objects.o_count(); ++i)
        if (CAI_Stalker* s = smart_cast<CAI_Stalker*>(Level().Objects.o_get_by_iterator(i)))
            if (s->g_Alive() && s->Position().distance_to(at) < within) out.push_back(s);
    return out;
}
float angle_between(float a, float b) { return angle_difference(angle_normalize(a), angle_normalize(b)); }
// Of these directions, the middle of the 90 degrees (a little less than the picture's width) with the largest sum
float crowd_best(const std::vector<std::pair<float, float>>& yaws, float* center) {
    float best = 0;
    for (auto& a : yaws) {
        const float from = a.first;
        float sum = 0, middle = 0;
        for (auto& b : yaws) {
            const float d = angle_normalize(b.first - from);
            if (d <= deg2rad(90.f)) sum += b.second, middle += d * b.second;
        }
        if (sum > best) best = sum, *center = angle_normalize(from + middle / sum);
    }
    return best;
}
}
// "crowd record NAME", with "-fixed": from now on each frame's real time and a number made of where everybody and everything on the level is, and how healthy.
// "crowd record" writes them to NAME (one line a frame: number of the frame since the start of the record, ms, that number, how many things). Two runs that
// played the same have the same numbers. "crowd who FROM TO" logs all things in these frames of the record, to see what differs first.
extern int xr_rand_log;
extern int xr_who_frame;     // xrSheduler.cpp
extern u32 xr_step_seen[4];  // xrSheduler.cpp
extern u8 xr_why_crow[65536];  // xr_object.cpp
namespace {
struct fixed_row { float ms; u32 state; u16 things, people; };
std::vector<fixed_row> fixed_rows;
std::string fixed_name;
u64 fixed_last;
u32 who_from = 1, who_to;
void fixed_frame() {
    static bool first = true;  // the first frame that has a level with things in it
    if (xr_fixed && first && g_pGameLevel && Level().Objects.o_count()) {
        first = false;
        if (fixed_name.empty()) fixed_name = "fixed_first.txt", fixed_rows.reserve(20000);  // from here on, until "crowd record" says otherwise
        if (const char* who = strstr(Core.Params, "-who ")) sscanf(who, "-who %u %u", &who_from, &who_to);
        Msg("#crowd first things in frame %u, %u ms, step %.6f, %u things, rand %d", Device.dwFrame, Device.dwTimeGlobal, Device.fTimeDelta, Level().Objects.o_count(), rand()); }
    if (fixed_name.empty() || !g_pGameLevel) return;
    const u64 now = CPU::QPC();
    fixed_row r = {fixed_last ? float(double(now - fixed_last) * 1000. / double(CPU::qpc_freq)) : 0.f, 0, 0, 0};
    fixed_last = now;
    const u32 n = u32(fixed_rows.size());
    for (u32 i = 0; i < Level().Objects.o_count(); ++i) {
        CObject* o = Level().Objects.o_get_by_iterator(i);
        if (o->H_Parent()) { if (n >= who_from && n <= who_to && xr_why_crow[o->ID()]) Msg("#carried %u %s of %s why %d", n, *o->cName(), *o->H_Parent()->cName(), xr_why_crow[o->ID()]); xr_why_crow[o->ID()] = 0; }
        if (o->H_Parent()) continue;  // what somebody carries: where it is follows his drawn skeleton, when that happens to be worked out
        CEntityAlive* e = smart_cast<CEntityAlive*>(o);
        const Fvector at = o->Position();
        const float f[4] = {at.x, at.y, at.z, e ? e->GetfHealth() : 0.f};
        u32 h = o->ID() * 2654435761u;
        for (float v : f) { u32 b; memcpy(&b, &v, 4); h = (h ^ b) * 16777619u; h ^= h >> 13; }
        r.state += h;  // a sum: the order of the list does not matter
        ++r.things; r.people += e && e->g_Alive();
        if (n >= who_from && n <= who_to) Msg("#who %u %s %.9g %.9g %.9g %.9g ball %.9g %.9g %.9g %.9g why %d", n, *o->cName(), VPUSH(at), f[3], VPUSH(o->spatial.sphere.P), o->spatial.sphere.R, xr_why_crow[o->ID()]);
        xr_why_crow[o->ID()] = 0;
    }
    if (n >= who_from && n <= who_to) {
        Msg("#who %u _camera %.9g %.9g %.9g %.9g", n, VPUSH(Device.vCameraPosition), Device.vCameraDirection.x);
        Msg("#who %u _updates %u waiting %u number %x particles %u", n, xr_step_seen[0], xr_step_seen[1], xr_step_seen[2], xr_step_seen[3]);
        memset(xr_step_seen, 0, sizeof xr_step_seen);
    }
    xr_who_frame = n >= who_from && n <= who_to ? int(n) : -1;
    fixed_rows.push_back(r);
    static u32 rand_from = 1, rand_to = 0;
    if (static bool asked; !asked) { asked = true; if (const char* at = strstr(Core.Params, "-rand ")) sscanf(at, "-rand %u %u", &rand_from, &rand_to); }
    xr_rand_log = n + 1 >= rand_from && n + 1 <= rand_to ? int(n + 1) : 0;
}
}
static std::vector<float> crowd_ms;   // of each frame, for the shares below
void game_crowd(const char* what) {
    if (!strncmp(what, "who ", 4)) { sscanf(what + 4, "%u %u", &who_from, &who_to); return; }
    if (!strncmp(what, "record", 6)) {
        if (what[6] == ' ') { fixed_name = what + 7; fixed_rows.clear(); fixed_rows.reserve(20000); fixed_last = 0; Msg("#crowd record from frame %u, %u ms, step %.6f", Device.dwFrame, Device.dwTimeGlobal, Device.fTimeDelta); return; }
        if (FILE* f = fixed_name.empty() ? 0 : fopen(fixed_name.c_str(), "w")) {
            for (size_t i = 0; i < fixed_rows.size(); ++i) fprintf(f, "%u %.2f %08x %u %u\n", unsigned(i), fixed_rows[i].ms, fixed_rows[i].state, fixed_rows[i].things, fixed_rows[i].people);
            fclose(f);
            Msg("#crowd record: %u frames in %s", unsigned(fixed_rows.size()), fixed_name.c_str());
        }
        fixed_name.clear();
        return;
    }
    if (!g_pGameLevel || !Actor()) return;
    if (!strcmp(what, "spot")) {
        const Fvector here = Actor()->Position();
        std::vector<CAI_Stalker*> people = crowd_people(here, 100);
        const CLevelGraph& graph = ai().level_graph();
        const u32 count = graph.header().vertex_count();
        float best = 0, yaw = 0;
        Fvector place = here;
        for (u32 n = 0; n < 700; ++n) {
            const Fvector at = graph.vertex_position(::Random.randI(count));
            float nearest = 1000;
            for (CAI_Stalker* s : people) nearest = _min(nearest, s->Position().distance_to(at));
            if (nearest < 4 || nearest > 30) continue;
            Fvector eye = at; eye.y += 1.6f;
            std::vector<std::pair<float, float>> yaws;
            for (CAI_Stalker* s : people) {
                Fvector to = s->Position(); to.y += 1.4f;
                Fvector dir; dir.sub(to, eye);
                const float far_away = dir.magnitude();
                if (far_away > 60) continue;
                dir.normalize();
                if (!Level().ObjectSpace.RayTest(eye, dir, far_away - .5f, collide::rqtStatic, 0, 0)) yaws.push_back({dir.getH(), 1.f});
            }
            float center = 0;
            const float sum = crowd_best(yaws, &center);
            if (sum > best) best = sum, place = at, yaw = center;
        }
        Fmatrix to = Actor()->XFORM(); to.c = place; to.c.y += .1f;
        Actor()->ForceTransform(to);
        crowd_yaw = yaw; crowd_pitch = 0;
        game_look(-yaw, 0);
        return Msg("#crowd spot: %.0f of %d people in view from %.1f,%.1f,%.1f", best, int(people.size()), VPUSH(place));
    }
    if (!strncmp(what, "ab ", 3)) {
        crowd_switches.clear();
        std::istringstream names(what + 3);
        for (std::string name; names >> name && crowd_switches.size() < 6;) {
            std::string low = "0", high = "1";                     // "r__bone_pixels=64/128": these two values
            if (const size_t is = name.find('='), or_ = name.find('/'); is != std::string::npos && or_ != std::string::npos) low = name.substr(is + 1, or_ - is - 1), high = name.substr(or_ + 1), name.resize(is);
            crowd_switches.push_back({name, Console->GetString(name.c_str()), {}, {low, high}});
        }
        crowd_turn_frames = 0;
        return crowd_new_turn();
    }
    for (const crowd_switch& w : crowd_switches) {
        const crowd_side &a = w.side[0], &b = w.side[1];
        if (a.seconds > 1 && b.seconds > 1) {
            auto error = [](const crowd_side& S) { const double m = S.sum / S.seconds; return std::max(0., S.squares / S.seconds - m * m) / (S.seconds - 1); };
            Msg("#crowd ab %s: 0: %.2f ms, over 33.4 ms %.2f%% (%u s); 1: %.2f ms, %.2f%% (%u s); 1 saves %.2f +- %.2f ms", w.name.c_str(), a.ms / a.frames, 100. * a.slow / a.frames,
                a.seconds, b.ms / b.frames, 100. * b.slow / b.frames, b.seconds, a.sum / a.seconds - b.sum / b.seconds, sqrt(error(a) + error(b)));
            auto run_error = [](const crowd_side& S) { const double m = S.run_sum / S.seconds; return std::max(0., S.run_squares / S.seconds - m * m) / (S.seconds - 1); };
            Msg("#crowd ab %s: the main thread worked 0: %.2f ms a frame, 1: %.2f; 1 saves %.2f +- %.2f ms", w.name.c_str(), a.run_sum / a.seconds, b.run_sum / b.seconds,
                a.run_sum / a.seconds - b.run_sum / b.seconds, sqrt(run_error(a) + run_error(b)));
        }
        Console->Execute((w.name + " " + w.before).c_str());
    }
    crowd_switches.clear();
    crowd_on = what[0] == '1';
    if (crowd_on) { for (crowd_row& r : crowd_rows) r = crowd_row(); crowd_last = 0; crowd_next = 0; crowd_ms.clear(); crowd_ms.reserve(8000); crowd_run = 0; return; }
    u32 frames = 0, slow = 0; double drawn = 0, ms = 0;
    for (int n = 0; n < 64; ++n) frames += crowd_rows[n].frames, slow += crowd_rows[n].slow, drawn += double(n) * crowd_rows[n].frames, ms += crowd_rows[n].ms;
    { extern void xr_ray_report(); xr_ray_report(); }   // xrCDB_ray.cpp, "cdb_quick 2"
    { extern u32 xr_near_asked[2]; if (xr_near_asked[0]) Msg("* [near] who is near a line, both ways: %u, different %u", xr_near_asked[0], xr_near_asked[1]); }
    if (!frames) return;
    Msg("#crowd %s: %u frames, mean %.2f ms, over 33.4 ms %.2f%%, people drawn %.1f, main thread worked %.2f ms", *Level().name(), frames, ms / frames, 100. * slow / frames, drawn / frames, crowd_run / frames);
    if (!crowd_ms.empty()) {
        std::sort(crowd_ms.begin(), crowd_ms.end());
        const auto at = [&](float part) { return crowd_ms[size_t(part * (crowd_ms.size() - 1))]; };
        Msg("#crowd shares: 10%% of the frames below %.1f ms, 50%% %.1f, 90%% %.1f, 95%% %.1f, 99%% %.1f, longest %.1f", at(.1f), at(.5f), at(.9f), at(.95f), at(.99f), at(1.f));
    }
    { extern u32 xr_schedule_waits[2][3]; for (int k = 0; k < 2; ++k) if (u32* w = xr_schedule_waits[k]; w[0]) { Msg("#crowd updates, schedule_room %d: %u, on average %.1f ms late, %.2f%% more than 100 ms", k, w[0], float(w[1]) / w[0], 100.f * w[2] / w[0]); w[0] = w[1] = w[2] = 0; } }   // xrSheduler.cpp
    for (int n = 0; n < 64; ++n)
        if (const crowd_row& r = crowd_rows[n]; r.frames) Msg("#crowd   %d drawn: %u frames, mean %.2f ms, over 33.4 ms %.2f%%, longest %.0f", n, r.frames, r.ms / r.frames, 100. * r.slow / r.frames, r.worst);
}
void game_crowd_frame() {
    fixed_frame();
    if (!crowd_on || !g_pGameLevel || !Actor() || !Actor()->cam_Active() || Device.Paused()) { crowd_last = 0; return; }
    // who is there is looked up twice a second: going through all objects of the level in each frame took time that was then counted as the game's
    static std::vector<std::pair<u16, CObject*>> known; static u32 known_next;
    if (!crowd_last || Device.dwTimeGlobal >= known_next || Device.dwTimeGlobal + 1000 < known_next) {
        known_next = Device.dwTimeGlobal + 500; known.clear();
        for (CAI_Stalker* s : crowd_people(Device.vCameraPosition, 1000)) known.push_back({s->ID(), s});
    }
    static std::vector<CAI_Stalker*> people; people.clear();
    for (const auto& k : known)
        if (Level().Objects.net_Find(k.first) == k.second)
            if (CAI_Stalker* s = static_cast<CAI_Stalker*>(k.second); s->g_Alive() && s->Position().distance_to(Device.vCameraPosition) < 150) people.push_back(s);
    const u64 now = CPU::QPC(), run_now = xr_thread_run();
    const double run = double(run_now - crowd_run_last) / 1000.;
    crowd_run_last = run_now;
    if (crowd_last) {
        crowd_run += run;
        int drawn = 0;
        for (CAI_Stalker* s : people)
            if (CKinematics* k = s->Visual() ? smart_cast<CKinematics*>(s->Visual()) : 0) drawn += k->xr_drawn && k->xr_drawn + 2 >= Device.dwFrame;
        crowd_row& r = crowd_rows[_min(drawn, 63)];
        const double ms = double(now - crowd_last) * 1000. / double(CPU::qpc_freq);
        if (crowd_ms.size() < crowd_ms.capacity()) crowd_ms.push_back(float(ms));
        ++r.frames; r.ms += ms; r.slow += ms > 33.4; r.worst = std::max(r.worst, ms);
        if (crowd_settle) --crowd_settle;
        else if (!crowd_switches.empty()) {
            ++crowd_turn_frames; crowd_turn_slow += ms > 33.4; crowd_turn_ms += ms; crowd_turn_run += run;
            for (size_t k = 0; k < crowd_switches.size(); ++k) { crowd_side& S = crowd_switches[k].side[crowd_set >> k & 1]; ++S.frames; S.ms += ms; S.slow += ms > 33.4; }
        }
    }
    crowd_last = now;
    if (!crowd_switches.empty() && Device.dwTimeGlobal >= crowd_turn) crowd_new_turn();
    if (Device.dwTimeGlobal >= crowd_next) {   // twice a second
        crowd_next = Device.dwTimeGlobal + 500;
        std::vector<std::pair<float, float>> yaws;
        float kept = 0;
        for (CAI_Stalker* s : people) {
            Fvector dir; dir.sub(s->Position(), Device.vCameraPosition);
            const float far_away = dir.magnitude();
            if (far_away > 70) continue;
            const float weight = s->memory().visual().visible_now(Actor()) ? 10.f : 1.f;   // who sees the player can be seen
            yaws.push_back({dir.getH(), weight});
            if (angle_between(dir.getH(), crowd_yaw) < deg2rad(45.f)) kept += weight;
        }
        float center = crowd_yaw;
        if (crowd_best(yaws, &center) > kept + 9) crowd_yaw = center;   // not to and fro
        float height = 0; int n = 0;
        for (CAI_Stalker* s : people) {
            Fvector dir; dir.sub(s->Position(), Device.vCameraPosition); dir.y += 1.f;
            if (dir.magnitude() < 70 && dir.magnitude() > 1 && angle_between(dir.getH(), crowd_yaw) < deg2rad(45.f)) height += dir.getP(), ++n;
        }
        crowd_pitch = n ? height / n : 0;
        clamp(crowd_pitch, -.6f, .6f);
    }
    // as a player turns, at most 240 degrees a second
    float yaw = Device.vCameraDirection.getH(), pitch = Device.vCameraDirection.getP();
    const float step = deg2rad(240.f) * Device.fTimeDelta;
    yaw += std::max(-step, std::min(step, angle_normalize_signed(crowd_yaw - yaw)));
    pitch += std::max(-step, std::min(step, crowd_pitch - pitch));
    game_look(-yaw, -pitch);
}
void game_lua(const char* code) {
    if (!g_pGameLevel) return Msg("lua: no level yet");
    if (!strncmp(code, "times ", 6)) return game_lua_times(code[6] != '0', code[6] == '2');   // "lua times 1"
#ifndef __vita__
    if (!strncmp(code, "samples ", 8)) return game_lua_samples(code[8] == '1');
#endif
    if (!strncmp(code, "check ", 6)) {   // "lua check 1", later "lua check 0": luabind's shortcuts against the long way
        static const char* const what[] = {"field reads", "field writes", "object tests", "type lookups", "weak references", "pose conditions"};
        xr_fast_check = code[6] - '0';   // 2: only the long way, to time it
        Msg("lua: shortcuts %s", xr_fast_check == 2 ? "off" : xr_fast_check ? "compared" : "on");
        extern void xr_pose_report();   // xr_pose.cpp
        xr_pose_report();
        for (int i = 0; i < 6; i++) { if (!xr_fast_check && xr_fast_asked[i]) Msg("lua: %s compared %u, different %u", what[i], xr_fast_asked[i], xr_fast_wrong[i]); xr_fast_asked[i] = xr_fast_wrong[i] = 0; }
        return;
    }
    lua_State* l = ai().script_engine().lua();
    const int top = lua_gettop(l);
    Msg("lua: %s", code);
    if (luaL_loadbuffer(l, code, strlen(code), "test") || lua_pcall(l, 0, 1, 0)) Msg("lua ERROR: %s", lua_tostring(l, -1));
    else if (!lua_isnil(l, -1)) Msg("lua result: %s", lua_tostring(l, -1) ? lua_tostring(l, -1) : lua_typename(l, lua_type(l, -1)));
    lua_settop(l, top);
}

// For tests, two things that stopped the original: "eat" something that is not in the player's bag, "reject" what is gone
void game_look(float yaw, float pitch);
void game_event(const char* what) {
    CActor* a = Actor();
    if (!a) return;
    // Crates and the knife, as a player does it: "crate" goes to the nearest one not yet tried, "knife 1" takes the knife and strikes until "knife 0"
    static u16 crate = 0xffff;
    const bool piece = !strcmp(what, "piece");  // of a broken one
    if (piece || !strcmp(what, "crate")) {
        static std::vector<u16> tried;
        CObject* best = 0;
        for (u32 i = 0; i < Level().Objects.o_count(); i++) {
            CObject* o = Level().Objects.o_get_by_iterator(i);
            if (!o->Visual() || o->H_Parent() || !o->cNameVisual().size() || !strstr(*o->cNameVisual(), "\\box_wood") || (strstr(*o->cNameVisual(), "\\prt\\") != 0) != piece || std::find(tried.begin(), tried.end(), o->ID()) != tried.end()) continue;
            if (!best || o->Position().distance_to_sqr(a->Position()) < best->Position().distance_to_sqr(a->Position())) best = o;
        }
        if (!best) return Msg("event: no crate left");
        tried.push_back(crate = best->ID());
        Fvector c; best->Center(c);
        for (int k = 0; k < 8; ++k) {  // from a side where nothing stands between and there is a floor
            const float t = k * PI_DIV_4, r = (piece ? 0 : best->Radius() * .7f) + .4f;
            Fvector at = {c.x + sinf(t) * r, c.y + .4f, c.z + cosf(t) * r}, down = {0, -1, 0}, d;
            collide::rq_result hit;
            d.sub(c, at); const float far_ = d.magnitude(); d.div(far_);
            if (Level().ObjectSpace.RayTest(at, d, far_, collide::rqtStatic, NULL, NULL)) continue;
            if (!Level().ObjectSpace.RayPick(at, down, 3.f, collide::rqtStatic, hit, NULL)) continue;
            at.y += .05f - hit.range;
            Fmatrix m = a->XFORM(); m.c = at; a->ForceTransform(m);
            d.sub(c, Fvector().set(at.x, at.y + 1.5f, at.z));
            game_look(-atan2f(d.x, d.z), -atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z)));
            return Msg("event: at crate %s, %s, %.1f m", *best->cName(), *best->cNameVisual(), far_);
        }
        return Msg("event: no way to crate %s", *best->cName());
    }
    if (!strcmp(what, "knife 1") && Level().Objects.net_Find(crate)) {  // at its middle, from where the eyes are now
        Fvector c, d; Level().Objects.net_Find(crate)->Center(c);
        d.sub(c, a->cam_Active()->vPosition);
        game_look(-atan2f(d.x, d.z), -atan2f(d.y, sqrtf(d.x * d.x + d.z * d.z)));
        Msg("event: striking at %.2f m", d.magnitude());
    }
    if (!strcmp(what, "knife 1")) { a->inventory().Activate(KNIFE_SLOT); a->IR_OnKeyboardPress(kWPN_FIRE); return; }
    if (!strncmp(what, "material ", 9)) {  // the texts in a model's file: textures and shaders
        string_path f; FS.update_path(f, "$game_meshes$", what + 9);
        IReader* r = FS.r_open(f);
        if (!r) return Msg("event: no model %s", f);
        std::string t; const char* d = (const char*)r->pointer();
        for (int i = 0; i < r->length(); i++) {
            if (d[i] >= 32 && d[i] < 127) { t += d[i]; continue; }
            if (t.size() > 5 && (strchr(t.c_str(), 92) || t.find("def") == 0)) Msg("event: in %s: %s", what + 9, t.c_str());
            t.clear();
        }
        FS.r_close(r);
        return;
    }
    if (!strcmp(what, "near")) {  // what lies around
        for (u32 i = 0; i < Level().Objects.o_count(); i++) {
            CObject* o = Level().Objects.o_get_by_iterator(i);
            if (o->H_Parent() || !o->Visual() || o->Position().distance_to(a->Position()) > 8.f) continue;
            Msg("event: near %s, %s, %.2f %.2f %.2f, radius %.2f", *o->cName(), *o->cNameVisual(), VPUSH(o->Position()), o->Radius());
        }
        return;
    }
    if (!strcmp(what, "crouch")) { a->IR_OnKeyboardHold(kCROUCH); return; }  // for one frame
    if (!strcmp(what, "knife 0")) { a->IR_OnKeyboardRelease(kWPN_FIRE); return; }
    if (!strcmp(what, "crates")) {
        u32 n = 0;
        for (u32 i = 0; i < Level().Objects.o_count(); i++) { CObject* o = Level().Objects.o_get_by_iterator(i); n += o->cNameVisual().size() && strstr(*o->cNameVisual(), "\\box_wood") && !strstr(*o->cNameVisual(), "\\prt\\"); }
        return Msg("event: %u wooden crates are whole", n);
    }
    NET_Packet p;
    if (!strcmp(what, "reject")) {
        CGameObject::u_EventGen(p, GE_OWNERSHIP_REJECT, a->ID());
        p.w_u16(65000);
        CGameObject::u_EventSend(p);
        Msg("event: asked to drop what does not exist");
        return;
    }
    for (u32 i = 0; i < Level().Objects.o_count(); i++) {
        CObject* o = Level().Objects.o_get_by_iterator(i);
        if (!smart_cast<CEatableItem*>(o) || o->H_Parent() == a) continue;
        CGameObject::u_EventGen(p, GEG_PLAYER_ITEM_EAT, a->ID());
        p.w_u16(u16(o->ID()));
        CGameObject::u_EventSend(p);
        Msg("event: asked to eat %s, which %s has", *o->cName(), o->H_Parent() ? *o->H_Parent()->cName() : "nobody");
        return;
    }
    Msg("event: nothing to eat");
}
