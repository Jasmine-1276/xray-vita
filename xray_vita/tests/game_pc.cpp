#include <time.h>
// Runs the whole game on a PC, without a picture, to test its logic:
//   game_pc FOLDER_WITH_fsgame.ltx "command line" [script]
// A script line is "SECONDS key NAME" (press), "SECONDS hold NAME SECONDS", "SECONDS run CONSOLE COMMAND", "SECONDS lua CODE", "SECONDS quit", with XR_GL=1 "SECONDS shot FILE.ppm",
// or with XR_TRACK=1 "SECONDS mark" and "SECONDS memory FILE" (who holds memory, and what was added since the mark).
#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <string>
#include <algorithm>
#include <vector>

#include "../platform/include/xr_pad.h"
#include "../platform/include/xr_aim.h"

// The engine keeps pointers in 32-bit numbers. This program is 64-bit, so everything
// must sit below 4 GB: it is linked at a low address and the heap only grows from there.
__attribute__((constructor(101))) static void low_heap() {
    mallopt(M_MMAP_MAX, 0);
    mallopt(M_ARENA_MAX, 1);
    mallopt(M_TRIM_THRESHOLD, 1 << 30);
}

int xr_main(const char* command_line, const char* fsgame);
extern void (*xr_log_echo)(const char*);
void xr_script_run(const char* console_command);  // app side, see game_glue.cpp
double xr_script_time();
void alloc_track_start();          // alloc_track.cpp
void alloc_track_mark();
void alloc_track_write(const char* path);
void shoot(const char* path);         // gl_pc.cpp
extern bool xr_gl_count, xr_profile;
extern int xr_draw_mode, xr_draw_times, xr_pieces_wanted, xr_see_off, xr_see_moving, xr_still;
void xr_gl_save(unsigned name, unsigned w, unsigned h, const char* path);
double game_world_time();             // game_report.cpp
bool game_paused();
void game_lua(const char* code);      // game_report.cpp
void game_event(const char* what);
void game_look(float yaw, float pitch);
void game_crowd(const char* what);
void game_crowd_frame();
void game_passes(bool models);
void game_report();  // game_report.cpp
int game_target();
int game_menu();

namespace {
struct action {
    double at, until;
    int key;
    std::string command;
    bool done;
    float touch[4];  // "SECONDS touch X Y [SECONDS]", "SECONDS drag X Y X2 Y2 SECONDS": a finger, on 960 x 544
};
std::vector<action> actions;
std::string command_line;
bool from_world;  // times count from the end of loading

const int pad = 0x100000, stick = 0x200000, rstick = 0x400000, back = 0x800000, finger = 0x1000000;
const struct { const char* name; int code; } key_names[] = {
    {"w", 0x11}, {"a", 0x1e}, {"s", 0x1f}, {"d", 0x20}, {"esc", 1}, {"enter", 0x1c}, {"space", 0x39}, {"f", 0x21}, {"i", 0x17},
    {"1", 2}, {"2", 3}, {"3", 4}, {"4", 5}, {"5", 6}, {"6", 7}, {"r", 0x13}, {"shift", 0x2a}, {"ctrl", 0x1d}, {"tab", 0xf}, {"p", 0x19}, {"f1", 0x3b}, {"f2", 0x3c}, {"f3", 0x3d},
    {"pad_up", pad | PAD_UP}, {"pad_start", pad | PAD_START}, {"pad_triangle", pad | PAD_TRIANGLE}, {"pad_r", pad | PAD_R}, {"pad_l", pad | PAD_L}, {"pad_select", pad | PAD_SELECT}, {"pad_square", pad | PAD_SQUARE},  // the Vita's buttons
    {"pad_cross", pad | PAD_CROSS}, {"pad_circle", pad | PAD_CIRCLE}, {"pad_down", pad | PAD_DOWN}, {"pad_left", pad | PAD_LEFT}, {"pad_right", pad | PAD_RIGHT}, {"back_left", back | 1}, {"back_right", back | 2},
    {"rstick_right", rstick | 1}, {"rstick_up", rstick | 2}, {"rstick_down", rstick | 4}, {"rstick_left", rstick | 8}, {"stick_up", stick | 4}, {"stick_right", stick | 1}, {"stick_down", stick | 2}};  // and its left stick, held all the way

action make_action(double at, const char* what, const char* rest) {
    action a = {at, at + 0.15, 0, "", false};
    if (!strcmp(what, "run")) a.command = rest;
    else if (!strcmp(what, "quit")) a.command = "quit";
    else if (!strcmp(what, "lua")) a.command = std::string("@lua ") + rest;
    else if (!strcmp(what, "streams")) a.command = "@streams";
    else if (!strcmp(what, "shot")) a.command = std::string("@shot ") + rest;
    else if (!strcmp(what, "texture")) a.command = std::string("@texture ") + rest;
    else if (!strcmp(what, "draw_mode") || !strcmp(what, "draw_times")) a.command = std::string("@") + what + " " + rest;
    else if (!strcmp(what, "see_off") || !strcmp(what, "see_moving")) a.command = std::string("@") + what + " " + rest;
    else if (!strcmp(what, "hidden")) a.command = std::string("@hidden ") + rest;
    else if (!strcmp(what, "still")) a.command = std::string("@still ") + rest;
    else if (!strcmp(what, "look")) a.command = std::string("@look ") + rest;
    else if (!strcmp(what, "crowd")) a.command = std::string("@crowd ") + rest;
    else if (!strcmp(what, "count")) a.command = "@count";
    else if (!strcmp(what, "passes")) a.command = std::string("@passes ") + rest;
    else if (!strcmp(what, "event")) a.command = std::string("@event ") + rest;
    else if (!strcmp(what, "gyro")) a.command = std::string("@gyro ") + rest;
    else if (!strcmp(what, "profile")) a.command = "@profile";
    else if (!strcmp(what, "mark")) a.command = "@mark";
    else if (!strcmp(what, "memory")) a.command = std::string("@memory ") + rest;
    else if (!strcmp(what, "touch") || !strcmp(what, "drag")) {
        double length = 0.1; float* t = a.touch;
        if (what[0] == 't') { sscanf(rest, "%f %f %lf", t, t + 1, &length); t[2] = t[0]; t[3] = t[1]; }
        else sscanf(rest, "%f %f %f %f %lf", t, t + 1, t + 2, t + 3, &length);
        a.until = at + length; a.key = finger;
    } else {
        char name[32]; double length = 0.15;
        sscanf(rest, "%31s %lf", name, &length);
        a.until = at + length;
        for (auto& k : key_names) if (!strcmp(k.name, name)) a.key = k.code;
    }
    return a;
}

void read_script(const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) { perror(path); exit(2); }
    char line[1024], what[32], rest[1000];
    while (fgets(line, sizeof line, f)) {
        double at;
        rest[0] = 0;
        if (!strncmp(line, "from world", 10)) from_world = true;
        if (line[0] == '#' || sscanf(line, "%lf %31s %999[^\n]", &at, what, rest) < 2) continue;
        actions.push_back(make_action(at, what, rest));
    }
    fclose(f);
}

// What the code of XR_TICK answers: lines "DO ..." (carried out) and "STATE ..." (handed to it the next time in place of STATE)
std::string tick_state = "";
std::vector<std::string> tick_wants;
void echo(const char* line) {
    puts(line);
    if (!strncmp(line, "lua result: ", 12)) line += 12;   // the log hands over one line at a time
    if (!strncmp(line, "DO ", 3)) tick_wants.push_back(line + 3);
    else if (!strncmp(line, "STATE ", 6)) tick_state = line + 6;
}

void* game(void*) {
    xr_log_echo = echo;
    xr_main(command_line.c_str(), "fsgame.ltx");
    return nullptr;
}
}

void xr_pad_read(xr_pad* out) {
    memset(out, 0, sizeof *out);
    if (getenv("XR_REPORT")) game_report();
    game_crowd_frame();
    static bool was_still; static double stood, before;   // the world's clock stands still with "still 1", this one goes on
    const double real = xr_script_time();
    timespec t; clock_gettime(CLOCK_MONOTONIC, &t); const double clock_now = t.tv_sec + t.tv_nsec * 1e-9;
    if (xr_still || (from_world && game_paused())) stood += clock_now - before;  // menus stop the world too
    else if (!from_world || was_still) stood = 0;  // the world catches up at once
    was_still = xr_still;
    before = clock_now;
    const double script_now = from_world ? game_world_time() + stood : real;
    // XR_TICK="LUA CODE": runs it four times a second, whatever the game does, with the seconds in place of CLOCK. It can answer with lines
    // "DO ..." that are carried out at once, as in a script without the time ("DO key f 0.3", "DO look YAW PITCH"). scripts/te uses it
    static const char* const tick = getenv("XR_TICK");
    static double next_tick;
    static std::vector<action> done_now;
    std::vector<action>& list = tick ? done_now : actions;
    const double now = tick ? clock_now : script_now;
    if (tick && clock_now >= next_tick) {
        next_tick = clock_now + 0.25;
        done_now.erase(std::remove_if(done_now.begin(), done_now.end(), [&](const action& a) { return a.done || a.until < clock_now; }), done_now.end());
        std::string code = tick; const size_t clock = code.find("CLOCK");  // Lua has no clock of its own here
        if (clock != code.npos) code.replace(clock, 5, std::to_string(int(clock_now)));
        const size_t target = code.find("TARGET");  // what the player looks at, and whether a menu is open
        if (target != code.npos) code.replace(target, 6, std::to_string(game_target()));
        const size_t menu = code.find("MENU");
        if (menu != code.npos) code.replace(menu, 4, std::to_string(game_menu()));
        const size_t state = code.find("STATE");
        if (state != code.npos) code.replace(state, 5, tick_state);
        game_lua(code.c_str());
        for (const std::string& line : tick_wants) {
            char what[32], rest[1000];
            rest[0] = 0;
            if (sscanf(line.c_str(), "%31s %999[^\n]", what, rest) >= 1) done_now.push_back(make_action(clock_now, what, rest));
        }
        tick_wants.clear();
    }
    for (action& a : list) {
        if (now < a.at) continue;
        if (!a.command.empty()) {
            if (a.done) continue;
            a.done = true;
            if (a.command == "@mark") alloc_track_mark();
            else if (a.command == "@streams") { extern void xr_stream_verify(); xr_stream_verify(); }
            else if (a.command == "@profile") xr_profile = !xr_profile;
            else if (sscanf(a.command.c_str(), "@draw_mode %d", &xr_draw_mode) == 1 || sscanf(a.command.c_str(), "@draw_times %d", &xr_draw_times) == 1) {}
            else if (sscanf(a.command.c_str(), "@see_off %d", &xr_see_off) == 1 || sscanf(a.command.c_str(), "@see_moving %d", &xr_see_moving) == 1) {}
            else if (sscanf(a.command.c_str(), "@still %d", &xr_still) == 1) {}
            else if (sscanf(a.command.c_str(), "@hidden %d", &xr_pieces_wanted) == 1) {}  // -1: check the method
            else if (!a.command.compare(0, 6, "@look ")) { float y = 0, p = 0; sscanf(a.command.c_str() + 6, "%f %f", &y, &p); game_look(y, p); }
            else if (a.command == "@count") xr_gl_count = true;  // what each kind of object costs in this frame
            else if (!a.command.compare(0, 8, "@passes ")) game_passes(a.command == "@passes models");  // of all shaders that are loaded
            else if (!a.command.compare(0, 6, "@shot ")) shoot(a.command.c_str() + 6);
            else if (!a.command.compare(0, 9, "@texture ")) {
                unsigned name, w, h;
                if (sscanf(a.command.c_str() + 9, "%u %u %u", &name, &w, &h) == 3) xr_gl_save(name, w, h, ("texture" + std::to_string(name) + ".ppm").c_str());
            }
            else if (!a.command.compare(0, 6, "@gyro ")) { float l = 0, u = 0; sscanf(a.command.c_str() + 6, "%f %f", &l, &u); xr_gyro_test(l, u); }  // radians a second to the left and up
            else if (!a.command.compare(0, 7, "@event ")) game_event(a.command.c_str() + 7);
            else if (!a.command.compare(0, 5, "@lua ")) game_lua(a.command.c_str() + 5);
            else if (!a.command.compare(0, 7, "@crowd ")) game_crowd(a.command.c_str() + 7);
            else if (!a.command.compare(0, 8, "@memory ")) alloc_track_write(a.command.c_str() + 8);
            else xr_script_run(a.command.c_str());
        } else if (a.key & finger) {
            if (now < a.until) {
                const float part = float((now - a.at) / (a.until - a.at)), go = part < 0.3f ? 0 : part > 0.8f ? 1 : (part - 0.3f) * 2;  // rests at both ends
                out->buttons |= PAD_TOUCH; out->touch_x = a.touch[0] + (a.touch[2] - a.touch[0]) * go; out->touch_y = a.touch[1] + (a.touch[3] - a.touch[1]) * go;
            }
        } else if (a.key & stick) {
            if (now < a.until) (a.key & 1 ? out->lx : out->ly) = a.key & 4 ? -1 : 1;
        } else if (a.key & rstick) {
            if (now < a.until) (a.key & 9 ? out->rx : out->ry) = a.key & 10 ? -1 : 1;
        } else if (a.key & back) {
            if (now < a.until) (a.key & 1 ? out->back_left : out->back_right) = true;
        } else if (a.key & pad) {
            if (now < a.until) out->buttons |= a.key & ~pad;
        } else if (a.key && now < a.until && out->key_count < 16)
            out->keys[out->key_count++] = (unsigned char)a.key;
    }
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 4096);
    if (argc < 3) { puts("game_pc FOLDER COMMAND_LINE [SCRIPT]"); return 2; }
    if (getenv("XR_TRACK")) alloc_track_start();
    if (argc > 3) read_script(argv[3]);
    if (chdir(argv[1])) { perror(argv[1]); return 2; }
    command_line = argv[2];
    // the main thread's stack is high up, so the game gets one of its own
    const size_t size = 8 << 20;
    void* stack = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstack(&attr, stack, size);
    pthread_t t;
    if (pthread_create(&t, &attr, game, nullptr)) { perror("thread"); return 2; }
    pthread_join(t, nullptr);
    return 0;
}
