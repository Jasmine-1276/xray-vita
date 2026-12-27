// Walks around a converted level on the Vita.
//   left stick: move      right stick: look      R: run      cross: jump
//   select: fly / walk    square / L: up / down while flying
//   triangle: screenshot  start: quit
// Data: ux0:data/xray/ (see README.md). Log: ux0:data/xray/logs/.
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>

#include "memory.h"
#include "player.h"
#include "renderer.h"

extern "C" {
unsigned int _newlib_heap_size_user = mem::kHeapSize;
unsigned int sceUserMainThreadStackSize = 1024 * 1024;
}
void FlushLog();

static float axis(u8 v) {
    const float f = (v - 127.5f) / 127.5f, dead = .2f;
    return _abs(f) < dead ? 0 : (f - (f > 0 ? dead : -dead)) / (1 - dead);
}

// A fixed route for measuring: tour.txt has lines of "x y z yaw pitch seconds". The app
// stays that long at each stop, logs its speed and saves a screenshot, then hands over
// the controls. A negative time means as long without the 30 fps limit, to see how much
// time is left.
struct Stop {
    Fvector eye;
    float yaw, pitch, seconds;
};
static xr_vector<Stop> load_tour() {
    xr_vector<Stop> stops;
    string_path fn;
    if (!FS.exist(fn, "$app_data_root$", "tour.txt")) return stops;
    IReader* r = FS.r_open(fn);
    string256 line;
    while (!r->eof()) {
        r->r_string(line, sizeof line);
        Stop s;
        if (6 == sscanf(line, "%f %f %f %f %f %f", &s.eye.x, &s.eye.y, &s.eye.z, &s.yaw, &s.pitch, &s.seconds)) stops.push_back(s);
    }
    FS.r_close(r);
    return stops;
}

int main() {
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);

    xr_base_path = "ux0:data/xray/";
    xr_module_path = "ux0:data/xray/eboot.bin";
    Debug._initialize(false);
    Core._initialize("xray_vita", 0, TRUE, "fsgame.ltx");
    mem::init();
    Msg("* Before loading:");
    mem::report();
    FlushLog();

    static Renderer renderer;
    static Level level;
    CTimer loading;
    loading.Start();
    renderer.init();
    Msg("* Renderer ready after %u ms", loading.GetElapsed_ms());
    FlushLog();
    level.load("l01_escape");
    renderer.upload(level);
    Msg("* Level ready after %u ms", loading.GetElapsed_ms());
    mem::report();
    FlushLog();

    Player player;
    player.place(level, kStartX, kStartY, kStartZ, kStartYaw);
    const Environment env = afternoon();
    const xr_vector<Stop> tour = load_tour();
    u32 stop = 0, shots = 0;
    float stop_time = 0;

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    DrawList list;
    CTimer clock, part;
    clock.Start();
    float last = 0, log_time = 0, sum_cull = 0, sum_cpu = 0, sum_wait = 0, worst = 0;
    u32 frames = 0, buttons_before = 0;
    for (;;) {
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        const float now = clock.GetElapsed_sec(), dt = now - last;
        last = now;

        SceCtrlData pad;
        memset(&pad, 0, sizeof pad);
        pad.lx = pad.ly = pad.rx = pad.ry = 128;
        sceCtrlPeekBufferPositive(0, &pad, 1);
        const u32 pressed = pad.buttons & ~buttons_before;
        buttons_before = pad.buttons;
        if (pressed & SCE_CTRL_START) break;

        View view;
        view.width = Renderer::kWidth, view.height = Renderer::kHeight;
        view.fov = 55, view.near_plane = .2f, view.far_plane = 900;
        const bool touring = stop < tour.size();
        renderer.limit_rate(!touring || tour[stop].seconds >= 0);
        if (touring) {
            const Stop& s = tour[stop];
            view.position = s.eye;
            view.direction.set(_sin(s.yaw) * _cos(s.pitch), _sin(s.pitch), _cos(s.yaw) * _cos(s.pitch));
        } else {
            Input input;
            input.move_x = axis(pad.lx), input.move_y = axis(pad.ly);
            input.look_x = axis(pad.rx), input.look_y = axis(pad.ry);
            input.climb = float(!!(pad.buttons & SCE_CTRL_SQUARE)) - float(!!(pad.buttons & SCE_CTRL_LTRIGGER));
            input.fast = !!(pad.buttons & SCE_CTRL_RTRIGGER);
            input.toggle_fly = !!(pressed & SCE_CTRL_SELECT);
            input.jump = !!(pressed & SCE_CTRL_CROSS);
            player.update(level, input, dt);
            view.position = player.eye();
            view.direction = player.direction();
        }
        view.build();

        part.Start();
        level.collect(view, list);
        sum_cull += part.GetElapsed_sec() * 1000;
        FrameStats stats;
        renderer.draw(level, view, env, list, stats);

        ++frames;
        worst = _max(worst, dt);
        stop_time += dt;
        log_time += dt;
        const bool leave_stop = touring && stop_time >= _abs(tour[stop].seconds);
        const bool take_shot = (leave_stop && tour[stop].seconds >= 0) || (pressed & SCE_CTRL_TRIANGLE);
        if (take_shot) {
            string_path name, file;
            sprintf_s(name, "shot%u.ppm", shots++);
            renderer.screenshot(FS.update_path(file, "$logs$", name));
        }
        renderer.present(stats);
        sum_cpu += stats.cpu_ms, sum_wait += stats.wait_ms;

        if (leave_stop || (!touring && log_time >= 5)) {
            Msg("* %5.1f fps (worst frame %.1f ms): culling %.1f ms, drawing %.1f ms, waiting %.1f ms | %u draws, %u state changes, %u billboards, %u triangles, %u visited | eye %.1f %.1f %.1f direction %.2f %.2f %.2f",
                frames / log_time, worst * 1000, sum_cull / frames, sum_cpu / frames, sum_wait / frames, stats.draws,
                stats.state_changes, stats.billboards, list.triangles, list.visited, VPUSH(view.position), VPUSH(view.direction));
            frames = 0, log_time = sum_cull = sum_cpu = sum_wait = worst = 0;
            if (leave_stop) {
                ++stop, stop_time = 0;
                if (stop == tour.size()) {
                    Msg("* Tour finished");
                    mem::report();
                }
            }
            FlushLog();
        }
        if (take_shot) last = clock.GetElapsed_sec();  // do not count writing the picture
    }
    renderer.finish();
    mem::report();
    FlushLog();
    sceKernelExitProcess(0);
    return 0;
}
