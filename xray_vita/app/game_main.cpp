// The game on the Vita. Data: ux0:data/xray/ or ux0:data/xray_game/ (see README.md), called DATA below. Log: DATA/userdata/logs/.
// If DATA/command.txt exists, its first line replaces the command line below.
// DATA/test.txt is played once and deleted, see test_file.h.
// DATA/script.txt, if there is one, is played as in tests/game_pc.cpp: "SECONDS run CONSOLE COMMAND".
#include <malloc.h>
#include <math.h>
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/message_dialog.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "xr_stream.h"
#include "../platform/include/gl_port.h"
#include "../platform/include/xr_draw_core.h"
#include "../platform/include/xr_pad.h"
#include "test_file.h"

// The game may use 365 MiB of main memory (ATTRIBUTE2=12 in param.sfo) and 112 MiB of video memory.
const unsigned MiB = 1024 * 1024;
extern "C" {
unsigned int _newlib_heap_size_user = 264 * MiB;
unsigned int sceUserMainThreadStackSize = 2 * MiB;
}
// 2 MiB of video memory stay free, and some 2 of main memory: with none of it left a render target could not be made in the Cordon and the game crashed (2026-12-23)
unsigned kGlMain = 68 * MiB, kGlVideo = 94 * MiB;
const unsigned kParameterBuffer = 16 * MiB;

void xr_gameos_need(int answer, bool films);  // gameos.cpp

// More memory, if the console offers it. This runs just before the heap is made (--wrap, see CMakeLists.txt).
// - GameOS (github.com/shoui520/PSP2-GameOS) has 482 MiB of main and 128 MiB of video memory, but only 1 MiB that is
//   physically contiguous, so GL gets more of the other two. For movies it is started with 457 and 26 (gameos.cpp): what the
//   decoder leaves of those goes to GL too, which then gets less of the main memory. There is no USB: the log also goes to gameos.txt.
// - The DMR plugin (github.com/GrapheneCt/DMR) lets an app ask for 16 MiB more. They go to the heap.
static bool game_os;
static int grown = -1;
static unsigned at_start;
extern "C" int sceAppMgrGrowMemory(SceSize size, int close_small_apps);
extern "C" void __real__init_vita_heap(void);
extern "C" void __wrap__init_vita_heap(void) {
    SceKernelFreeMemorySizeInfo free;
    free.size = sizeof free;
    sceKernelGetFreeMemorySize(&free);
    at_start = free.size_user;
    game_os = at_start > 384 * MiB;  // the ordinary system gives 365 at most
    if (game_os) {
        // With 90 MiB for GL and 48 kept back, 40 were never used, while GL had 1 left in the Cordon (2026-12-25)
        kGlMain = 122 * MiB;
        kGlVideo = 112 * MiB;  // all there is beside the parameter buffer
        if (free.size_phycont >= 24 * MiB) kGlMain -= 20 * MiB;
        _newlib_heap_size_user = (at_start - kGlMain - 16 * MiB) / MiB * MiB;
    } else {
        grown = sceAppMgrGrowMemory(16 * MiB, 0);
        if (grown >= 0) _newlib_heap_size_user += 16 * MiB;
    }
    __real__init_vita_heap();
}

int xr_main(const char* command_line, const char* fsgame);
void xr_film_reserve(const char* archive);  // platform/src/film_decoder.cpp
extern const char* xr_shader_folder;
extern const char* xr_folder_list;
void xr_script_run(const char* console_command);
double xr_script_time();
void game_lua(const char* code);  // game_lua.cpp
void game_look(float yaw, float pitch);
void game_crowd(const char* what);
void game_crowd_frame();
void game_event(const char* what);
void __cdecl Msg(const char* format, ...);
void FlushLog();
extern void (*xr_log_echo)(const char* line);

// The folder with the game's files, which the player brings. What comes with the port (its shaders, the list of folders) is in the VPK.
static std::string data_folder = "ux0:data/xray/";
static std::string data(const char* name) { return data_folder + name; }
static bool find_data() {
    static const char* const folders[] = {"ux0:data/xray/", "ux0:data/xray_game/"};
    SceIoStat s;
    for (const char* f : folders)
        if (sceIoGetstat((std::string(f) + "gamedata.db0").c_str(), &s) >= 0) { data_folder = f; return true; }
    return false;
}

static SceUID log_file = -1;  // in GameOS, where no computer sees the messages
static std::string log_lines;  // not yet in the file. Forcing them onto the memory card held a frame up for 225 ms, every two seconds (2026-12-24)
static std::mutex& log_lock() { static std::mutex m; return m; }
static void write_log(bool last) {  // with log_lock() held. last: also from the system's memory onto the card
    if (log_file < 0) log_file = sceIoOpen(data("gameos.txt").c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    sceIoWrite(log_file, log_lines.data(), log_lines.size());
    log_lines.clear();
    if (last) sceIoSyncByFd(log_file, 0);
}
static void keep_log(bool last) {  // the lines are taken first, so that no other thread waits for the card
    if (!game_os) return;
    if (last) {
        const std::unique_lock<std::mutex> own(log_lock(), std::try_to_lock);  // a program that ends in the middle of a line must still end
        if (own) write_log(true);
        return;
    }
    std::string mine;
    { const std::lock_guard<std::mutex> own(log_lock()); mine.swap(log_lines); }
    if (log_file >= 0 && !mine.empty()) sceIoWrite(log_file, mine.data(), mine.size());
}
static std::atomic<bool> log_waits{false};  // "quiet N": a test measures, the lines stay in memory until its end
static double level_at = -1;  // when the level had its first frame
static void echo(const char* line) {
    if (!strncmp(line, "* [load] the level's objects", 28)) level_at = xr_script_time();
    if (game_os) {
        const std::lock_guard<std::mutex> own(log_lock());
        log_lines.append(line), log_lines += '\n';
        if (level_at < 0 && log_lines.size() > 4096) write_log(false);  // while loading a crash should leave a trace, and nobody waits for a frame
    }
    sceClibPrintf("%s\n", line);  // seen over USB
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);  // loading takes minutes: the console must not lock meanwhile
}

extern "C" unsigned xr_area_unused();  // spare_memory.cpp
bool tight_memory;  // "-tight": Vita3K has more memory to spare than the console. This takes it away (numbers: README, "Memory")
extern int xr_gl_refuse;  // d3d9_gl.cpp
extern bool xr_try_nothing;  // xrMemory_subst_msvc.cpp
bool wide_colors;  // "-float32": the pixel shaders of before 2026-12-23, to compare (d3d9_gl.cpp, half_numbers)
extern "C" void xr_heap_pieces(const char* when);
extern "C" void xr_area_grow(int blocks);
extern "C" void xr_area_floor(int mb);
void xr_gl_unused(unsigned& main, unsigned& video) { main = vglMemFree(VGL_MEM_RAM), video = vglMemFree(VGL_MEM_VRAM); }  // Level_network_start_client.cpp
static void report(const char* when) {
    if (tight_memory) xr_heap_pieces(when);
    SceKernelFreeMemorySizeInfo free;
    free.size = sizeof free;
    sceKernelGetFreeMemorySize(&free);
    const struct mallinfo heap = mallinfo();
    Msg("* Memory %s: heap %.1f of %u MB (largest so far %.1f), GL main %.1f of %.1f MB left, GL video %.1f of %.1f MB left, GL contiguous %.1f of %.1f MB left, system main %.1f MB, video %.1f MB left",
        when, (heap.uordblks - xr_area_unused()) / float(MiB), _newlib_heap_size_user / MiB, heap.arena / float(MiB), vglMemFree(VGL_MEM_RAM) / float(MiB),
        vglMemTotal(VGL_MEM_RAM) / float(MiB), vglMemFree(VGL_MEM_VRAM) / float(MiB), vglMemTotal(VGL_MEM_VRAM) / float(MiB),
        vglMemFree(VGL_MEM_PHYCONT) / float(MiB), vglMemTotal(VGL_MEM_PHYCONT) / float(MiB),
        free.size_user / float(MiB), free.size_cdram / float(MiB));
}

// The C library's abort() ends a program without a word. Here it crashes, which leaves a report that shows why.
extern "C" void __real_sceKernelExitProcess(int result);
extern "C" int __wrap_sceKernelExitProcess(int result) {
    sceClibPrintf("* The program ends with %d, from %p\n", result, __builtin_return_address(0));
    keep_log(true);
    __real_sceKernelExitProcess(result);
    return 0;
}
extern "C" void __wrap_abort() {
    sceClibPrintf("! abort() from %p\n", __builtin_return_address(0));
    keep_log(true);
    __builtin_trap();
}

extern void (*xr_out_of_memory)(size_t size);
static void out_of_memory(size_t size) {
    const struct mallinfo heap = mallinfo();
    sceClibPrintf("! Out of memory for %u bytes: %u KB in use, %u KB free in pieces, heap of %u KB\n", size, heap.uordblks / 1024,
                  heap.fordblks / 1024, _newlib_heap_size_user / 1024);
}

static void tighten() {
    SceKernelFreeMemorySizeInfo free;
    free.size = sizeof free;
    sceKernelGetFreeMemorySize(&free);
    const int video = (free.size_cdram - 4 * MiB) & ~(256 * 1024 - 1), main = (free.size_user - 1 * MiB) & ~4095, contiguous = int(vglMemTotal(VGL_MEM_PHYCONT)) - 18 * MiB;
    if (video > 0) sceKernelAllocMemBlock("tight", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, video, 0);
    if (main > 0) sceKernelAllocMemBlock("tight", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, main, 0);
    if (contiguous > 0) vglAlloc(contiguous, VGL_MEM_PHYCONT);
    sceClibPrintf("* tight: %d KB of video, %d of main, %d of contiguous memory taken away\n", video / 1024, main / 1024, contiguous / 1024);
}
static SceGxmMultisampleMode samples = SCE_GXM_MULTISAMPLE_NONE;  // the screen's, see read_samples()
namespace { extern std::string command; }  // below
bool xr_gl_start(int width, int height) {
    vglSetParamBufferSize(kParameterBuffer);
    vglSetVDMBufferSize(512 * 1024);
    vglSetCircularPoolSize(6 * MiB);  // vitaGL's copies of constants and loose vertices
    vglUseTripleBuffering(GL_TRUE);
    vglUseExtraMem(GL_FALSE);
    static const std::string cache = data("shader_cache");
    vglSetShaderCachePath(cache.c_str());
    if (SceIoStat films; command.find("-nofilms") == std::string::npos && sceIoGetstat(data("gamedata.dbm").c_str(), &films) >= 0) xr_film_reserve(data("gamedata.dbm").c_str());
    // Physically contiguous memory is counted apart from the rest, and only the GPU has a use for it here.
    SceKernelFreeMemorySizeInfo free;
    free.size = sizeof free;
    sceKernelGetFreeMemorySize(&free);
    const unsigned contiguous = free.size_phycont / MiB * MiB;
    if (free.size_cdram < kGlVideo + kParameterBuffer) kGlVideo = (free.size_cdram - kParameterBuffer) / MiB * MiB;
    vglInitWithCustomSizes(0, width, height, kGlMain, kGlVideo, contiguous, 0, samples);
    Msg("* MSAA: %s", samples == SCE_GXM_MULTISAMPLE_4X ? "4x" : samples == SCE_GXM_MULTISAMPLE_2X ? "2x" : "off");
    vglWaitVblankStart(GL_FALSE);
    if (game_os) Msg("* GameOS: %u MB of main memory at the start", at_start / MiB);
    else if (grown >= 0) Msg("* DMR plugin: 16 MB more memory");
    else Msg("* No extra memory: %08x (the DMR plugin would allow it)", grown);
    if (tight_memory) tighten();
    report("after starting the GPU");
    return true;
}
unsigned long long xr_slow_now();  // engine/xrCore/xr_slow.h
void xr_slow_since(const char* what, const char* name, unsigned long long began);
static bool draws_wanted;
extern bool xr_profile;  // Stats.cpp: logs where the time goes
extern bool xr_gl_log;
extern unsigned long long xr_gl_skip;
extern int xr_buffers_in;
extern int xr_draw_mode;   // d3d9_gl.cpp: 0 sets only what has changed, 1 everything, 2 checks
extern int xr_see_off;     // r__see.cpp: 1 draws hidden pieces too
extern bool xr_wide;       // counts the vertices of large buffers with 32 bits
extern int xr_draw_times;  // d3d9_gl.cpp: logs the steps of a draw call, with "profile"
extern bool xr_gl_small;   // draws only a small corner, which leaves the GPU the corners of the triangles

// "gpu_times 1": waits for the GPU after each frame, so it works alone and can be timed. It gets a scene when the scene is complete.
static bool gpu_times;
static unsigned scene_count;
static unsigned long long gpu_corners, gpu_all, gpu_frames, gpu_scenes;
extern "C" int __real_sceGxmEndScene(SceGxmContext*, const SceGxmNotification*, const SceGxmNotification*);
// For the overlay (r_overlay, engine/xr_3da/Stats.cpp)
bool xr_perf_cores(float use[4]) {
    static SceKernelSystemInfo last;
    static unsigned long long t0;
    SceKernelSystemInfo now;
    now.size = sizeof now;
    if (sceKernelGetSystemInfo(&now) < 0) return false;
    const unsigned long long t = sceKernelGetProcessTimeWide();
    const bool ok = t0 && t > t0;
    for (int k = 0; ok && k < 4; k++) {
        const float idle = float(now.cpuInfo[k].idleClock - last.cpuInfo[k].idleClock) / float(t - t0);
        use[k] = idle >= 1 ? 0 : 100 * (1 - idle);
    }
    last = now, t0 = t;
    return ok;
}
void xr_perf_memory(char* text, unsigned size) {
    if (!xr_draw_here()) return xr_on_gl([&] { xr_perf_memory(text, size); });  // the drawing thread may be changing GL's pools
    const struct mallinfo heap = mallinfo();
    const auto used = [](vglMemType m) { return (vglMemTotal(m) - vglMemFree(m)) / float(MiB); };
    snprintf(text, size, "RAM %.0f/%u MB  GL RAM %.0f/%.0f  VRAM %.0f/%.0f  contiguous %.0f/%.0f MB", (heap.uordblks - xr_area_unused()) / float(MiB),
             _newlib_heap_size_user / MiB, used(VGL_MEM_RAM), vglMemTotal(VGL_MEM_RAM) / float(MiB), used(VGL_MEM_VRAM),
             vglMemTotal(VGL_MEM_VRAM) / float(MiB), used(VGL_MEM_PHYCONT), vglMemTotal(VGL_MEM_PHYCONT) / float(MiB));
}

extern "C" int __wrap_sceGxmEndScene(SceGxmContext* c, const SceGxmNotification* corners, const SceGxmNotification* pixels) {
    if (!gpu_times || corners) return __real_sceGxmEndScene(c, corners, pixels);
    const SceGxmNotification mine = {sceGxmGetNotificationRegion() + 512 - 1, ++scene_count};
    ++gpu_scenes;
    return __real_sceGxmEndScene(c, &mine, pixels);
}
static void time_gpu() {
    const unsigned long long t = sceKernelGetProcessTimeWide();
    const volatile unsigned* done = sceGxmGetNotificationRegion() + 512 - 1;
    while (*done != scene_count && sceKernelGetProcessTimeWide() - t < 200000) sceKernelDelayThread(50);
    gpu_corners += sceKernelGetProcessTimeWide() - t;
    glFinish();
    gpu_all += sceKernelGetProcessTimeWide() - t;
    if (++gpu_frames < 60) return;
    Msg("* [gpu] %.1f ms a frame after the last scene was complete, %.1f until all corners were done, %.1f scenes", gpu_all / 1000.f / gpu_frames,
        gpu_corners / 1000.f / gpu_frames, gpu_scenes / float(gpu_frames));
    gpu_corners = gpu_all = gpu_frames = gpu_scenes = 0;
}
void xr_gl_save(unsigned name, unsigned w, unsigned h, const char* path);
// A watchdog: when no frame has been shown for 5 seconds it says, straight to the USB log, what the main thread was doing (the steps of
// xr_lap in engine/xr_3da/Stats.cpp; none between the picture and the drawing: the updates), and again every 15 seconds while it lasts.
extern const char* volatile xr_lap_last;
static volatile unsigned shown_frames;
static volatile int gl_step;  // 1: handing the picture to vitaGL
static void start_watchdog() {
    const SceUID dog = sceKernelCreateThread("watchdog", [](SceSize, void*) -> int {
        unsigned seen = shown_frames, still = 0;
        for (;;) {
            sceKernelDelayThread(1000 * 1000);
            if (shown_frames != seen) {
                if (still >= 5) sceClibPrintf("* [watchdog] frames again after %u s\n", still);
                seen = shown_frames, still = 0;
                continue;
            }
            ++still;
            if (still == 5 || (still > 5 && still % 15 == 5)) {
                const char* step = xr_lap_last;
                sceClibPrintf("! [watchdog] no frame for %u s after frame %u: main thread in \"%s\"%s\n", still, seen, step ? step : "updates",
                              gl_step ? ", in vglSwapBuffers" : "");
            }
        }
        return 0;
    }, 64, 16 * 1024, 0, 0, 0);
    if (dog >= 0) sceKernelStartThread(dog, 0, 0);
}
// "frames N" in now.txt: the next N pictures in a row (at most 30), the middle 640x272 of each kept in memory, then saved to
// host0:/frameNN.ppm, in GameOS to the data folder as frame0.ppm and so on. Each frame logs its time.
static unsigned rec_want, rec_done;
static unsigned char* rec_pixels;
static const int rec_w = 640, rec_h = 272;
static void record_frame() {
    static unsigned last;
    const unsigned now = unsigned(sceKernelGetProcessTimeWide() / 1000);
    if (rec_want && !rec_pixels) {
        rec_pixels = (unsigned char*)malloc(size_t(rec_w) * rec_h * 3 * rec_want + rec_w * rec_h * 4);
        rec_done = 0;
        if (!rec_pixels) Msg("! frames: no memory"), rec_want = 0;
    }
    if (rec_pixels && rec_done < rec_want) {
        unsigned char* rgba = rec_pixels + size_t(rec_w) * rec_h * 3 * rec_want;
        unsigned char* out = rec_pixels + size_t(rec_w) * rec_h * 3 * rec_done;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glReadPixels((960 - rec_w) / 2, (544 - rec_h) / 2, rec_w, rec_h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        for (int i = 0; i < rec_w * rec_h; ++i) out[i * 3] = rgba[i * 4], out[i * 3 + 1] = rgba[i * 4 + 1], out[i * 3 + 2] = rgba[i * 4 + 2];
        Msg("* frames: %02u is frame %u, %u ms after the last", rec_done, shown_frames, now - last);
        if (++rec_done == rec_want) {
            for (unsigned f = 0; f < rec_want; ++f) {
                char name[64];
                static unsigned files;
                if (game_os) snprintf(name, sizeof name, "%s", (data("frame") + std::to_string(files++) + ".ppm").c_str());
                else snprintf(name, sizeof name, "host0:/frame%02u.ppm", f);
                if (FILE* o = fopen(name, "wb")) {
                    fprintf(o, "P6\n%d %d\n255\n", rec_w, rec_h);
                    const unsigned char* p = rec_pixels + size_t(rec_w) * rec_h * 3 * f;
                    for (int y = rec_h - 1; y >= 0; --y) fwrite(p + size_t(y) * rec_w * 3, 1, rec_w * 3, o);  // GL's rows go up
                    fclose(o);
                }
            }
            Msg("* frames: %u saved", rec_want);
            free(rec_pixels), rec_pixels = 0, rec_want = 0;
        }
    }
    last = now;
}
void xr_gl_hand(bool) {}  // GXM has no thread of its own: one after another may use it
extern unsigned xr_frame_rate;  // engine/xr_3da/x_ray.cpp, the options menu's "Frame rate"
void xr_gl_present() {
    // vitaGL keeps a picture for that many refreshes before the next: 2 of 60 a second. 0: it still changes between two refreshes, without waiting
    static int kept = -1;
    if (const int keep = xr_frame_rate == 30 ? 2 : 0; keep != kept) eglSwapInterval(0, kept = keep), Msg("* Frame rate: %s", keep ? "30, v-sync" : "uncapped");
    static bool dog = (start_watchdog(), true);
    (void)dog;
    record_frame();
    gl_step = 1;
    const unsigned long long handing = xr_slow_now();
    vglSwapBuffers(GL_FALSE);
    xr_slow_since("drawing core", "handing the picture over", handing);
    gl_step = 0;
    ++shown_frames;
    if (gpu_times) time_gpu();
    xr_gl_log = draws_wanted;
    draws_wanted = false;
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    static unsigned frames;
    static double since;
    ++frames;
    const double now = xr_script_time();
    if (now < since + 10) return;
    const unsigned long long slow = xr_slow_now();
    Msg("* %.1f fps at %.0f s", frames / (now - since), now);
    char stream[300];
    xr_stream_show(stream, sizeof stream, true);
    if (stream[0]) Msg("%s", stream);
    report("now");
    xr_slow_since("message", "fps and memory, every 10 s", slow);
    // The memory card is slow: the log is written beside the game, when nothing else wants a core.
    static const SceUID wanted = sceKernelCreateSema("log", 0, 0, 1, 0);
    static const SceUID writer = sceKernelCreateThread("log", [](SceSize, void* arg) -> int {
        for (;;) {
            sceKernelWaitSema(*(const SceUID*)arg, 1, 0);
            FlushLog();
            if (!log_waits) keep_log(false);
        }
        return 0;
    }, 191 /* the lowest */, 64 * 1024, 0, 0, 0);
    static bool started = writer >= 0 && sceKernelStartThread(writer, sizeof wanted, &wanted) >= 0;
    if (started) sceKernelSignalSema(wanted, 1);
    else FlushLog();
    frames = 0;
    since = now;
}

namespace {
struct line { double at; std::string command; };
std::vector<line> script;
std::string command = "-nointro -noprefetch";  // the main menu; "-start server(NAME/single/alife/load) client(localhost)" for a save at once

std::string first_line(const char* path) {
    char text[512] = "";
    if (FILE* f = fopen(path, "r")) {
        if (!fgets(text, sizeof text, f)) text[0] = 0;
        fclose(f);
    }
    text[strcspn(text, "\r\n")] = 0;
    return text;
}
void read_script() {
    FILE* f = fopen(data("script.txt").c_str(), "r");
    if (!f) return;
    char text[512], what[256];
    double at;
    while (fgets(text, sizeof text, f))
        if (sscanf(text, "%lf run %255[^\r\n]", &at, what) == 2) { const line l = {at, what}; script.push_back(l); }
    fclose(f);
}
xr_test_file test;
void read_test() {
    const std::string file = data("test.txt");
    const char* const path = file.c_str();
    FILE* f = fopen(path, "r");
    if (!f) return;
    char text[1024];
    int wrong = 0;
    while (fgets(text, sizeof text, f)) wrong += !xr_test_parse(text, test);
    fclose(f);
    if (!game_os && !test.anywhere) {  // for GameOS, and this is not it yet: the game may be on its way there
        test = xr_test_file();
        sceClibPrintf("* Test file: for GameOS only, stays\n");
        return;
    }
    // Never twice: a file that stays must not play the next time the game is started
    const bool gone = sceIoRemove(path) >= 0;
    sceIoSync("ux0:", 0);
    if (!gone) test = xr_test_file();
    sceClibPrintf("* Test file: %u commands, %d lines not understood%s\n", unsigned(test.lines.size()), wrong, gone ? "" : ", cannot be deleted, so not played");
}
void run_command(const std::string& c);
float axis(unsigned char v) { return (v - 127.5f) / 127.5f; }
}

namespace {
// A line of now.txt or test.txt
static std::atomic<unsigned> quiet_for{0};  // seconds without looking for now.txt
void run_command(const std::string& c) {
    unsigned name, w, h;
    float yaw, pitch;
    if (c == "exit") {
        Msg("* The test is over");
        FlushLog();
        keep_log(true);
        sceIoSync("ux0:", 0);
        sceKernelExitProcess(0);  // GameOS restarts into the ordinary system then
    } else if (c == "streams") xr_stream_verify();
    else if (c == "draws") draws_wanted = true;
    else if (c == "profile") xr_profile = !xr_profile;
    else if (c.compare(0, 6, "quiet ") == 0) quiet_for = unsigned(atoi(c.c_str() + 6)), log_waits = true;
    else if (c.compare(0, 5, "grow ") == 0) xr_area_grow(atoi(c.c_str() + 5));
    else if (c.compare(0, 8, "norooms ") == 0) xr_gl_refuse = atoi(c.c_str() + 8);
    else if (c.compare(0, 7, "noroom ") == 0) xr_try_nothing = c[7] == '1';  // as if no memory were left for a save
    else if (c.compare(0, 5, "wide ") == 0) wide_colors = c[5] == '1', Msg("* pixel shaders with %d bits", wide_colors ? 32 : 16);
    else if (c.compare(0, 6, "floor ") == 0) xr_area_floor(atoi(c.c_str() + 6));
    else if (!c.compare(0, 10, "gpu_times ")) gpu_times = c[10] == '1', gpu_corners = gpu_all = gpu_frames = gpu_scenes = 0;
    else if (!c.compare(0, 10, "gpu_small ")) xr_gl_small = c[10] == '1', Msg("* only a small corner: %d", xr_gl_small);
    else if (!c.compare(0, 8, "see_off ")) xr_see_off = c[8] - '0', Msg("* draw mode %d", xr_see_off);
    else if (!c.compare(0, 10, "draw_wide ")) xr_wide = c[10] == '1', Msg("* draw mode %d", xr_wide);
    else if (!c.compare(0, 10, "draw_mode ")) xr_draw_core_stop(), xr_draw_mode = c[10] - '0', Msg("* draw mode %d", xr_draw_mode);
    else if (!c.compare(0, 11, "draw_times ")) xr_draw_times = c[11] == '1';
    else if (sscanf(c.c_str(), "texture %u %u %u", &name, &w, &h) == 3) xr_gl_save(name, w, h, "host0:/texture.ppm");
    else if (sscanf(c.c_str(), "skip %llx", &xr_gl_skip) == 1) Msg("* leaving out what %llx draws", xr_gl_skip);
    else if (sscanf(c.c_str(), "look %f %f", &yaw, &pitch) == 2) game_look(yaw, pitch);
    else if (!c.compare(0, 4, "lua ")) game_lua(c.c_str() + 4);
    else if (!c.compare(0, 6, "event ")) game_event(c.c_str() + 6);
    else if (!c.compare(0, 6, "crowd ")) game_crowd(c.c_str() + 6);
    else if (sscanf(c.c_str(), "frames %u", &w) == 1) rec_want = w > 30 ? 30 : w, Msg("* frames: recording %u", rec_want);
    else xr_script_run(c.c_str());
}
}

// Leaning with the back panel. The fingers that hold the console rest near its edges, and in the middle left and right are hard to tell apart: a finger
// counts only in between, and only if it came down there ("g_back_deadzone": hundredths of the panel's width and height at each edge; half as much in the middle).
extern int xr_back_deadzone;  // xrGame/xr_wheels.cpp
static void xr_back_touch(const SceTouchData& touch, xr_pad* out) {
    static unsigned char ignored[SCE_TOUCH_MAX_REPORT], known[SCE_TOUCH_MAX_REPORT];  // the fingers of the last look, and those that came down beside
    static unsigned n_ignored, n_known;
    unsigned char now[SCE_TOUCH_MAX_REPORT], beside[SCE_TOUCH_MAX_REPORT];
    unsigned n = 0, nb = 0;
    const int zone = xr_back_deadzone, left = 1920 * zone / 100, top = 782 * zone / 100, middle = 1920 * zone / 400;
    for (unsigned k = 0; k < touch.reportNum && k < SCE_TOUCH_MAX_REPORT; ++k) {
        const SceTouchReport& r = touch.report[k];
        const int x = r.x, y = r.y - 108;  // the panel's rows are 108 to 889
        const bool dead = zone && (x < left || x >= 1920 - left || y < top || y >= 782 - top || abs(x - 960) < middle);
        const bool old = memchr(known, r.id, n_known), was_beside = memchr(ignored, r.id, n_ignored);
        now[n++] = r.id;
        if (was_beside || (!old && dead)) beside[nb++] = r.id;
        else if (!dead) (x < 960 ? out->back_left : out->back_right) = true;
    }
    memcpy(known, now, n_known = n);
    memcpy(ignored, beside, n_ignored = nb);
}


void xr_pad_read(xr_pad* out) {
    memset(out, 0, sizeof *out);
    SceCtrlData pad;
    memset(&pad, 0, sizeof pad);
    pad.lx = pad.ly = pad.rx = pad.ry = 128;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    out->buttons = pad.buttons & 0xf3f9;  // the same bits as in xr_pad.h
    out->lx = axis(pad.lx);
    out->ly = axis(pad.ly);
    out->rx = axis(pad.rx);
    out->ry = axis(pad.ry);
    SceTouchData touch;
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) > 0 && touch.reportNum > 0) {
        out->buttons |= PAD_TOUCH;
        out->touch_x = touch.report[0].x / 2.f;
        out->touch_y = touch.report[0].y / 2.f;
    }
    if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &touch, 1) > 0) xr_back_touch(touch, out);
    // "gpu_times 1" times the GPU alone, "gpu_small 1" draws only a small corner, "draw_times 1" adds the steps of a draw call to "profile".
    // For tests: what is written to this file while the game runs is done at once, a console command in each line.
    // "profile" starts or stops a log of where the time goes, "draws" logs everything the next frame draws, "texture NAME WIDTH HEIGHT" saves one as
    // texture.ppm on the computer, "skip HEX" leaves out what a pixel shader or first texture draws, "look YAW PITCH" turns the camera, "lua CODE" runs a line of script.
    // Only looking for the file takes 5 to 30 ms on the memory card, and the other cores wait 12 ms for it even when a thread of its own does it. So only
    // tests look ("-tester"), twice a second, and "quiet N" stops that for N seconds, to measure.
    static std::vector<std::string> lines;
    static std::atomic<bool> read{false};  // true: "lines" is the game's, false: the thread's
    static const SceUID reader = sceKernelCreateThread("commands", [](SceSize, void*) -> int {
        const std::string now = data("now.txt");
        for (;; sceKernelDelayThread(500000)) {
            if (read.load(std::memory_order_acquire)) continue;
            if (const unsigned s = quiet_for.exchange(0)) sceKernelDelayThread(s * 1000000);
            FILE* f = fopen(now.c_str(), "r");
            if (!f) continue;
            char text[512];
            while (fgets(text, sizeof text, f)) {
                text[strcspn(text, "\r\n")] = 0;
                if (text[0]) lines.push_back(text);
            }
            fclose(f);
            sceIoRemove(now.c_str());
            read.store(true, std::memory_order_release);
        }
        return 0;
    }, 180 /* below the game's own */, 32 * 1024, 0, 0, 0);
    static const bool reads = command.find("-tester") != std::string::npos && reader >= 0 && sceKernelStartThread(reader, 0, 0) >= 0;
    (void)reads;
    const unsigned long long slow = xr_slow_now();
    if (read.load(std::memory_order_acquire)) {
        std::vector<std::string> now_lines;
        now_lines.swap(lines);
        read.store(false, std::memory_order_release);
        for (const std::string& c : now_lines) run_command(c);
    }
    xr_slow_since("commands", "now.txt", slow);
    game_crowd_frame();
    const double now = xr_script_time();
    for (xr_test_line& l : test.lines)
        if (!l.command.empty() && (l.in_level ? level_at >= 0 && now >= level_at + l.at : now >= l.at)) {
            std::string c;
            c.swap(l.command);
            run_command(c);
        }
    for (line& l : script)
        if (!l.command.empty() && now >= l.at) {
            const std::string c = l.command;
            l.command.clear();
            xr_script_run(c.c_str());
        }
}

static int setting(const char* name, int otherwise) {  // a number from the player's settings, before the engine has read them
    const std::string form = std::string(name) + " %d";
    if (FILE* const f = fopen(data("userdata/user.ltx").c_str(), "r")) {
        char line[256];
        while (fgets(line, sizeof line, f)) sscanf(line, form.c_str(), &otherwise);
        fclose(f);
    }
    return otherwise;
}

static void need_gameos() {
    if (game_os) return;
    SceIoStat archive;
    const bool films = sceIoGetstat(data("gamedata.dbm").c_str(), &archive) >= 0;
    const size_t told = command.find("-gameos ");  // "-gameos 1": restarts, "-gameos 0": asks. Tests go on without GameOS otherwise
    if (told != std::string::npos) xr_gameos_need(command[told + 8] - '0', films);
    else if (command.find("-tester") == std::string::npos && test.lines.empty()) xr_gameos_need(setting("g_gameos_auto", 0) == 1 ? 1 : 0, films);
}

// Says so on the screen, waits for the button and ends
static void end_with(const char* why) {
    if (game_os) sceKernelExitProcess(0);  // it has no system dialogs
    vglInitExtended(0, 960, 544, 4 * MiB, SCE_GXM_MULTISAMPLE_NONE);
    vglWaitVblankStart(GL_TRUE);
    SceMsgDialogUserMessageParam text;
    memset(&text, 0, sizeof text);
    text.buttonType = SCE_MSG_DIALOG_BUTTON_TYPE_OK;
    text.msg = (const SceChar8*)why;
    SceMsgDialogParam p;
    sceMsgDialogParamInit(&p);
    p.mode = SCE_MSG_DIALOG_MODE_USER_MSG;
    p.userMsgParam = &text;
    if (sceMsgDialogInit(&p) >= 0) {
        while (sceMsgDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) {
            glClear(GL_COLOR_BUFFER_BIT);
            vglSwapBuffers(GL_TRUE);
        }
        sceMsgDialogTerm();
    }
    sceKernelExitProcess(0);
}

extern int xr_gl_samples;  // d3d9_gl.cpp
extern int xr_pin_ui;  // engine/xr_3da/ResourceManager.cpp, "r_pin_ui"
extern int xr_npc_most;  // Level_network_start_client.cpp, "g_npc_most"
extern int xr_msaa;  // engine/xr_3da/x_ray.cpp, "r_msaa"
// The GPU needs to know before the engine has read its settings. "-msaa N" for tests: 0 off, 1 2x, 2 4x
static void read_samples() {
    int n = setting("r_msaa", xr_msaa);  // the default, which the settings file does not name
    if (const size_t at = command.find("-msaa "); at != std::string::npos) n = command[at + 6] - '0';
    xr_gl_samples = n == 2 ? 4 : n == 1 ? 2 : 0;
    samples = n == 2 ? SCE_GXM_MULTISAMPLE_4X : n == 1 ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE;
}

int main() {
    if (!game_os) {  // GameOS runs at 494 MHz by itself
        scePowerSetArmClockFrequency(444);
        scePowerSetBusClockFrequency(222);
        scePowerSetGpuClockFrequency(222);
        scePowerSetGpuXbarClockFrequency(166);
    }
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    if (!find_data())
        end_with("The game's files were not found.\n\nMake them from your own copy of S.T.A.L.K.E.R.: Shadow of Chernobyl with the converter for Windows (xray_converter.exe), "
                 "then copy its folder \"xray\" to ux0:data/");
    if (SceIoStat s; sceIoGetstat("app0:shaders.bin", &s) < 0) {  // else a build for tests, which has its own
        if (sceIoGetstat(data("shaders").c_str(), &s) < 0)
            end_with("The game's shaders were not found.\n\nThe converter for Windows (xray_converter.exe) makes them. Copy its whole folder \"xray\" to ux0:data/");
        if (sceIoGetstat("ur0:data/libshacccg.suprx", &s) < 0 && sceIoGetstat("ur0:data/external/libshacccg.suprx", &s) < 0)
            end_with("This game needs the console's shader compiler, libshacccg.suprx in ur0:data/.\n\nIt cannot come with the game. The homebrew ShaRKF00D installs it from the console's own files.");
    }
    xr_log_echo = echo;
    atexit([] { sceClibPrintf("* The game ended by itself\n"); });  // not when it is closed on the console
    xr_out_of_memory = out_of_memory;
    xr_base_path = data_folder.c_str();
    static const std::string module = data("eboot.bin");
    xr_module_path = module.c_str();
    SceIoStat own;  // not there when only the program was exchanged, as the test scripts do: then those in the data are taken
    if (sceIoGetstat("app0:shaders/programs.txt", &own) >= 0) xr_shader_folder = "app0:shaders";
    if (sceIoGetstat("app0:fsgame.ltx", &own) >= 0) xr_folder_list = "app0:fsgame.ltx";  // not that of the PC game, whose saves are in a Windows folder
    const std::string other = first_line(data("command.txt").c_str());
    if (!other.empty()) command = other;
    else if (SceIoStat s; sceIoGetstat(data("gamedata.dbm").c_str(), &s) >= 0) command = "-noprefetch";  // the films are there: the logos before the main menu, the intro of a new game
    read_test();
    if (!test.start.empty()) command = test.start;
    else if (game_os && command.find("-gameos ") != std::string::npos) sceKernelExitProcess(0);  // a test without its file: nothing could end it here
    need_gameos();
    if (command.find("-vita3k") != std::string::npos) xr_draw_mode = 3;  // for tests in the emulator
    tight_memory = command.find("-tight") != std::string::npos;
    if (game_os) xr_pin_ui = 1, xr_npc_most = 400;  // all of a level's people, creatures and things
    read_samples();
    wide_colors = command.find("-float32") != std::string::npos;
    if (command.find("-buffers_in ") != std::string::npos) xr_buffers_in = command[command.find("-buffers_in ") + 12] - '0';  // for tests
    read_script();
    xr_main(command.c_str(), "fsgame.ltx");
    sceClibPrintf("* The game was quit\n");
    sceKernelExitProcess(0);
    return 0;
}
