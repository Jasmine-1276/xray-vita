// The drawing thread and the ring of orders it reads. One thread writes, one reads. Places count bytes and never start again, so
// "written - done" is what is waiting. An order lies in one piece: where it does not fit before the ring's end, a "skip" fills that.
#include "windows.h"
#include "xr_draw_core.h"
#include <atomic>
#include <malloc.h>
#ifdef __vita__
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <semaphore.h>
#endif
void __cdecl Msg(const char* format, ...);
unsigned long long xr_slow_now();  // engine/xrCore/xr_slow.h
void xr_slow_since(const char* what, const char* name, unsigned long long began);

int xr_draw_core = 2;
bool xr_draw_queued;

namespace {
#ifdef __vita__
const unsigned RING = 512 << 10;
#else
const unsigned RING = 8 << 20;
#endif
unsigned char* ring;
unsigned made;                                  // the game's thread: end of what it has added
alignas(64) std::atomic<unsigned> written;      // end of what may be read
alignas(64) std::atomic<unsigned> done;         // all before it is carried out
alignas(64) std::atomic<bool> asleep;           // the drawing thread
std::atomic<bool> waiting;                      // the game's thread, for "wanted"
std::atomic<unsigned> wanted;
bool started;
// The express lane: making buffers and textures that no order in the ring knows yet need not wait for the ring. Between two orders the drawing thread looks here
struct quick { void (*work)(void*); void* arg; };
std::atomic<quick*> express;
std::atomic<bool> presenting;                   // it hands a picture over, which may wait for the screen
// In microseconds since the last report. "busy" belongs to the drawing thread, the others to the game's
std::atomic<unsigned> busy;
unsigned waited[3], times[3], full_us, full_times, bytes, most;

#ifdef __vita__
SceUID more, ready;                             // signals to the drawing thread, to the game's
typedef SceUID thread_id;
thread_id me() { return sceKernelGetThreadId(); }
void sleep_on(SceUID s) { sceKernelWaitSema(s, 1, 0); }
void signal(SceUID s) { sceKernelSignalSema(s, 1); }
unsigned long long now_us() { return sceKernelGetSystemTimeWide(); }
void spin() { __asm__ volatile("yield"); }
#else
sem_t more, ready;
typedef pthread_t thread_id;
thread_id me() { return pthread_self(); }
void sleep_on(sem_t& s) { while (sem_wait(&s)) {} }
void signal(sem_t& s) { sem_post(&s); }
unsigned long long now_us() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
void spin() { __builtin_ia32_pause(); }
#endif
std::atomic<thread_id> drawer;
thread_id game;

void finished(unsigned place) {
    done.store(place);
    if (waiting.load() && int(place - wanted.load()) >= 0 && waiting.exchange(false)) signal(ready);
}
inline void serve_express() {
    if (quick* const q = express.load()) q->work(q->arg), express.store(0);
}
void draw_thread() {
    unsigned at = done.load(), told = at;
    unsigned long long since = now_us(), slow = 0;  // slow: when this frame's first order came, for "r_slow"
    for (;;) {
        const unsigned end = written.load();
        if (at != end) {
            if (!slow) slow = xr_slow_now();
            while (at != end) {
                const unsigned char* const order = ring + (at & (RING - 1));
                const bool frame = *order == XR_DRAW_FRAME;  // gone when it is done: its place may be written again
                if (frame) presenting = true;
                at += xr_draw_run(order);
                if (frame) presenting = false;
                serve_express();
                if (frame) {
                    xr_slow_since("drawing core", "a frame's orders", slow);
                    slow = 0;
                }
                if (at == end || frame || at - told > 4096) finished(told = at);
            }
            continue;
        }
        serve_express();
        const unsigned long long t = now_us();
        busy.fetch_add(unsigned(t - since), std::memory_order_relaxed);
        // The game is about to add more, or has nothing for a while: then this core is for others
        bool found = false;
        while (!found && now_us() - t < 60) {
            for (int i = 0; i < 16; ++i) spin();
            found = written.load() != at || express.load();
        }
        if (!found) {
            asleep = true;
            if ((written.load() == at && !express.load()) || !asleep.exchange(false)) sleep_on(more);  // or its signal is on the way
        }
        since = now_us();
    }
}
#ifdef __vita__
const unsigned STACK = 128 << 10;               // for a shader that has to be compiled while playing: Vita3K measured 16 KB
unsigned char* stack;
int entry(SceSize, void*) {
    drawer = me();
    SceKernelThreadInfo info;                   // the free part is marked, to see later how much was used
    info.size = sizeof info;
    if (sceKernelGetThreadInfo(me(), &info) >= 0) {
        stack = (unsigned char*)info.stack;
        for (unsigned char* p = stack; p < (unsigned char*)&info - 4096; ++p) *(volatile unsigned char*)p = 0xa5;
    }
    draw_thread();
    return 0;
}
unsigned stack_used() {
    unsigned n = 0;
    while (stack && n < STACK && stack[n] == 0xa5) ++n;
    return stack ? STACK - n : 0;
}
bool start() {
    more = sceKernelCreateSema("draw more", 0, 0, 1 << 20, 0);
    ready = sceKernelCreateSema("draw ready", 0, 0, 1 << 20, 0);
    // As important as the game's own thread
    const SceUID t = sceKernelCreateThread("drawing", entry, 0x10000100, STACK, 0, SCE_KERNEL_CPU_MASK_USER_ALL, 0);
    if (more < 0 || ready < 0 || t < 0) {
        Msg("! [draw core] cannot be made: %08x %08x %08x", more, ready, t);
        return false;
    }
    return sceKernelStartThread(t, 0, 0) >= 0;
}
#else
void entry(void*) { drawer = me(); draw_thread(); }
bool start() {
    sem_init(&more, 0, 0), sem_init(&ready, 0, 0);
    _beginthread(entry, 8 << 20, 0);
    return true;
}
#endif

struct call { unsigned char kind, pad[7]; void (*work)(void*); void* arg; };
const unsigned CALL = (sizeof(call) + 7) & ~7u;

void wait_for(unsigned place) {
    xr_draw_go();
    for (int i = 0; i < 400; ++i) {
        if (int(done.load() - place) >= 0) return;
        spin();
    }
    wanted = place;
    // The signal can be for the wait before this one: finished() saw that one, lost its core, and wakes whoever waits when it goes on. Going on then
    // meant that the work was not done yet: no buffer where one was asked for, and the work wrote into a stack that was gone (2027-01-01)
    for (;;) {
        waiting = true;
        if (int(done.load() - place) >= 0 && waiting.exchange(false)) return;
        sleep_on(ready);
        if (int(done.load() - place) >= 0) return;
    }
}
}

unsigned char* xr_draw_add(unsigned n) {
    const unsigned at = made & (RING - 1), skip = at + n > RING ? RING - at : 0;
    if (made + skip + n - done.load(std::memory_order_acquire) > RING) {
        const unsigned long long t = now_us();
        wait_for(made + skip + n - RING / 2);  // at least half of it is free then
        full_us += unsigned(now_us() - t);
        ++full_times;
    }
    if (skip) {
        ring[at] = XR_DRAW_SKIP;
        *(unsigned*)(ring + at + 4) = skip;
        made += skip;
    }
    unsigned char* const p = ring + (made & (RING - 1));
    made += n;
    bytes += n;
    return p;
}
void xr_draw_go() {
    if (written.load(std::memory_order_relaxed) == made) return;
    written.store(made);
    const unsigned n = made - done.load(std::memory_order_relaxed);
    if (n > most) most = n;
    if (asleep.load() && asleep.exchange(false)) signal(more);
}
unsigned xr_draw_place() { return made; }
bool xr_draw_passed(unsigned place) { return !xr_draw_queued || int(done.load() - place) >= 0; }
void xr_draw_wait(unsigned place, int why) {
    if (!xr_draw_queued) return;
    const unsigned long long t = now_us();
    wait_for(place);
    waited[why] += unsigned(now_us() - t);
    ++times[why];
}
void xr_draw_drain() { xr_draw_wait(made, 2); }

bool xr_draw_here() { return !xr_draw_queued || me() == drawer.load(); }
bool xr_draw_foreign() { return xr_draw_queued && me() != game && me() != drawer.load(); }
#ifndef __vita__
static struct { void (*work)(void*); unsigned times; } callers[32];  // who makes the game wait, for addr2line
#endif
bool xr_draw_express;
bool xr_draw_presenting() { return xr_draw_queued && presenting.load(); }
void xr_draw_call(void (*work)(void*), void* arg) {
    if (xr_draw_express && xr_draw_queued && me() == game) {
        quick q = {work, arg};
        express.store(&q);
        if (asleep.load() && asleep.exchange(false)) signal(more);
        for (unsigned i = 0; express.load(); ++i)
            if (i < 4000) spin(); else Sleep(0);
        return;
    }
    if (xr_draw_foreign()) Msg("! [draw core] another thread uses GL");  // must not be: only one thread may write into the ring
#ifndef __vita__
    for (auto& k : callers) if (k.work == work || !k.work) { k.work = work; ++k.times; break; }
#endif
    call* c = (call*)xr_draw_add(CALL);
    c->kind = XR_DRAW_CALL;
    c->work = work;
    c->arg = arg;
    xr_draw_wait(made, 1);
}
unsigned xr_draw_run_call(const unsigned char* order) {
    const call& c = *(const call*)order;
    c.work(c.arg);
    return CALL;
}

static unsigned float_mode() {
    unsigned m = 0;
#ifdef __arm__
    __asm__ volatile("vmrs %0, fpscr" : "=r"(m));
#elif defined(__SSE__)
    m = __builtin_ia32_stmxcsr();
#endif
    return m;
}
void xr_draw_core_stop() {
    if (!xr_draw_queued) return;
    xr_on_gl([] { xr_gl_hand(false); });
    xr_draw_queued = false;
    xr_gl_hand(true);
}
void xr_draw_core_allow(bool playing) {
    const bool want = playing && xr_draw_core > 0;
    if (want == xr_draw_queued) return;
    if (!want) return xr_draw_core_stop();
    if (!ring) ring = (unsigned char*)memalign(64, RING);
    if (ring && !started) started = start();
    if (!started) { xr_draw_core = 0; return; }
    static bool said;
    if (!said) Msg("* [draw core] the drawing has a thread of its own");
    said = true;
    game = me();
    xr_gl_hand(false);
    xr_draw_queued = true;
    unsigned mode = float_mode();
    // The first call goes out before the drawing thread has said who it is; the game's thread is never taken for it
    xr_draw_call([](void* m) {
        xr_gl_hand(true);
#ifdef __arm__
        __asm__ volatile("vmsr fpscr, %0" : : "r"(*(unsigned*)m));
#elif defined(__SSE__)
        __builtin_ia32_ldmxcsr(*(unsigned*)m);
#endif
    }, &mode);
}
void xr_draw_core_show(float frames) {
    const unsigned b = busy.exchange(0);
    if (b)
        Msg("* [draw core] drawing thread %.2f ms a frame. The game's thread waited %.2f ms for the last frame, %.2f in %.1f calls, %.2f in %.1f other waits, %.2f in %.1f for room; %.0f KB of orders a frame, at most %u KB waiting",
            b / 1000.f / frames, waited[0] / 1000.f / frames, waited[1] / 1000.f / frames, times[1] / frames, waited[2] / 1000.f / frames, times[2] / frames,
            full_us / 1000.f / frames, full_times / frames, bytes / 1024.f / frames, most / 1024);
#ifdef __vita__
    if (b) Msg("* [draw core] %u KB of its stack used", stack_used() / 1024);
#else
    for (auto& k : callers) if (k.times) { Msg("* [draw core]   %.1f calls of %p", k.times / frames, k.work); k.times = 0; }
#endif
    for (int i = 0; i < 3; ++i) waited[i] = times[i] = 0;
    full_us = full_times = bytes = most = 0;
}
