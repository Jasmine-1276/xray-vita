// Helper threads for physics. A helper that has just worked looks out for more for a moment before it goes to sleep,
// because a pile of bodies is solved in many short rounds.
#include "windows.h"
#include "xr_pool.h"
#include <atomic>
#ifdef __vita__
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <semaphore.h>
#endif

// "-fixed" (xrCore/FTimer.h), a test that plays the same each time: every part begins with random numbers of its own and leaves those of the thread that
// happens to do it as they were
extern int xr_fixed;
extern volatile unsigned long long xr_fixed_clock;
extern __thread int xr_fixed_rand;
namespace {
struct own_numbers {
    const int before = xr_fixed_rand;
    explicit own_numbers(int part) { if (xr_fixed) xr_fixed_rand = int(unsigned(xr_fixed_clock / 1000) * 2654435761u + unsigned(part) * 40503u); }
    ~own_numbers() { if (xr_fixed) xr_fixed_rand = before; }
};
}

int xr_pool_helpers = 2;
unsigned xr_pool_stat[2];
int xr_beside_on = 1;

namespace {
const unsigned closed = 0xffff;
const int most = 2;

// The job. 'ticket' is its number (upper half) and the next part to hand out (lower half). Between jobs the lower half is
// 'closed', so a late helper cannot take a part of a job that is being written.
typedef void (*work_fn)(void*, int);
std::atomic<work_fn> job_work;   // a late helper may read these while they change, but then gets no part
std::atomic<void*> job_arg;
std::atomic<int> job_count;
std::atomic<unsigned> ticket{closed};
std::atomic<int> done;
std::atomic<bool> in_use;
std::atomic<int> allowed;    // helpers that may take part in this job
std::atomic<bool> asleep[most];
std::atomic<unsigned> float_mode;         // the calling thread's: results must not depend on who computes them
std::atomic<xr_beside*> beside[8];         // waiting for a helper. Who takes one out does it.
bool started;

#ifdef __vita__
SceUID wake[most];
void doze(int k) { sceKernelWaitSema(wake[k], 1, 0); }
void rouse(int k) { sceKernelSignalSema(wake[k], 1); }
unsigned long long now_us() { return sceKernelGetSystemTimeWide(); }
void spin() { __asm__ volatile("yield"); }
#else
sem_t wake[most];
void doze(int k) { while (sem_wait(&wake[k])) {} }
void rouse(int k) { sem_post(&wake[k]); }
unsigned long long now_us() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
void spin() { __builtin_ia32_pause(); }
#endif

unsigned get_mode() {
    unsigned m = 0;
#ifdef __arm__
    __asm__ volatile("vmrs %0, fpscr" : "=r"(m));
#elif defined(__SSE__)
    m = __builtin_ia32_stmxcsr();
#endif
    return m;
}
void set_mode(unsigned m) {
#ifdef __arm__
    __asm__ volatile("vmsr fpscr, %0" : : "r"(m));
#elif defined(__SSE__)
    __builtin_ia32_ldmxcsr(m);
#endif
}

// Takes one part and does it. False: nothing left.
bool take(bool helper) {
    unsigned t = ticket.load(std::memory_order_acquire);
    for (;;) {
        const int i = int(t & 0xffff);
        if (i == int(closed) || i >= job_count.load(std::memory_order_relaxed)) return false;
        const work_fn work = job_work.load(std::memory_order_relaxed);
        void* arg = job_arg.load(std::memory_order_relaxed);
        const unsigned mode = float_mode.load(std::memory_order_relaxed);
        if (!ticket.compare_exchange_weak(t, t + 1, std::memory_order_acq_rel, std::memory_order_acquire)) continue;
        if (helper) set_mode(mode);
        { own_numbers own(5000 + i); work(arg, i); }
        __atomic_add_fetch(&xr_pool_stat[helper], 1, __ATOMIC_RELAXED);
        done.fetch_add(1, std::memory_order_release);
        return true;
    }
}

void beside_do(xr_beside& b) {
    const unsigned long long t = now_us();
    { own_numbers own(4000); b.work(b.arg); }
    b.us += unsigned(now_us() - t);
}
bool take_beside() {
    for (auto& slot : beside) {
        xr_beside* b = slot.load();
        if (!b || !slot.compare_exchange_strong(b, nullptr)) continue;
        set_mode(b->mode);
        b->helped++;
        beside_do(*b);
        __atomic_store_n(&b->done, 1, __ATOMIC_RELEASE);     // from here on it is the other thread's again
        return true;
    }
    return false;
}

bool open(int k) {
    for (auto& slot : beside) if (slot.load()) return true;
    const unsigned t = ticket.load();
    return k < allowed.load() && int(t & 0xffff) != int(closed) && int(t & 0xffff) < job_count.load();
}

thread_local int helper_number = -1;

void helper(int k) {
    helper_number = k;
    for (;;) {
        unsigned long long until = now_us() + 150;
        do {
            if ((k < allowed.load(std::memory_order_relaxed) && take(true)) || take_beside()) until = now_us() + 150;
            else for (int i = 0; i < 16; i++) spin();
        } while (now_us() < until);
        asleep[k] = true;
        // A job that came just now did not see us asleep: look once more. If the caller has seen it, its signal is on the way.
        if (open(k) && asleep[k].exchange(false)) continue;
        doze(k);
    }
}

#ifdef __vita__
int entry(SceSize, void* p) { helper(*(int*)p); return 0; }
void start() {
    for (int k = 0; k < most; k++) {
        wake[k] = sceKernelCreateSema("pool", 0, 0, 1 << 20, 0);
        // Just below the game's own threads, so that drawing never waits for a helper.
        const SceUID t = sceKernelCreateThread("pool", entry, 0x10000100 + 1, 512 << 10, 0, SCE_KERNEL_CPU_MASK_USER_ALL, 0);
        if (wake[k] < 0 || t < 0) { xr_pool_helpers = k; return; }
        // The second helper is for the fourth core (CapUnlocker). Without it there are no cores to spare for two.
        if (k == 1 && sceKernelChangeThreadCpuAffinityMask(t, SCE_KERNEL_CPU_MASK_SYSTEM) < 0) {
            sceKernelDeleteThread(t);
            xr_pool_helpers = 1;
            return;
        }
        sceKernelStartThread(t, sizeof k, &k);
    }
}
#else
void entry(void* p) { helper(int(size_t(p))); }
void start() {
    for (int k = 0; k < most; k++) { sem_init(&wake[k], 0, 0); _beginthread(entry, 1 << 20, (void*)size_t(k)); }
}
#endif
}

void xr_pool_pause(unsigned n) {
    spin();
#ifdef __vita__
    if (n > 4000) sceKernelDelayThread(50);   // it may need this core
#else
    if (n > 2000) sched_yield();
#endif
}

bool xr_pool_help() {
    const unsigned mode = get_mode();
    const bool any = take(true) || take_beside();
    set_mode(mode);
    return any;
}

void xr_beside_lend() {
    if (helper_number < 0) return;
    const unsigned mode = get_mode();
    while (helper_number < allowed.load(std::memory_order_relaxed) && take(true)) {}
    take_beside();
    set_mode(mode);
}

static void begin() {
    static std::atomic<bool> starting;      // two threads may come here first
    if (__atomic_load_n(&started, __ATOMIC_ACQUIRE)) return;
    if (starting.exchange(true)) { while (!__atomic_load_n(&started, __ATOMIC_ACQUIRE)) spin(); return; }
    start();
    __atomic_store_n(&started, true, __ATOMIC_RELEASE);
}

void xr_beside_go(xr_beside& b, void (*work)(void*), void* arg) {
    xr_beside_end(b);
    b.work = work;
    b.arg = arg;
    b.mode = get_mode();
    b.done = 0;
    b.place = -1;
    b.begun = true;
    b.times++;
    if (!xr_beside_on || xr_pool_helpers <= 0) return;
    begin();
    for (int i = 0; i < 8 && b.place < 0; i++) {
        xr_beside* none = nullptr;
        if (beside[i].compare_exchange_strong(none, &b)) b.place = i;
    }
    // The fourth core has the least to do. One that is awake looks by itself, but may be busy: so wake one that sleeps.
    if (b.place >= 0) for (int k = xr_pool_helpers - 1; k >= 0; k--) if (asleep[k].exchange(false)) { rouse(k); break; }
}

void xr_beside_end(xr_beside& b) {
    if (!b.begun) return;
    b.begun = false;
    xr_beside* self = &b;
    if (b.place < 0 || beside[b.place].compare_exchange_strong(self, nullptr)) {
        beside_do(b);
        __atomic_store_n(&b.done, 1, __ATOMIC_RELEASE);      // another thread may wait for it: xr_beside_meet
        return;
    }
    if (__atomic_load_n(&b.done, __ATOMIC_ACQUIRE)) return;
    const unsigned long long t = now_us();
    for (unsigned n = 0; !__atomic_load_n(&b.done, __ATOMIC_ACQUIRE); n++) {
        spin();
#ifdef __vita__
        if (n > 4000) sceKernelDelayThread(50);   // it may need this core
#else
        if (n > 2000) sched_yield();
#endif
    }
    b.waited += unsigned(now_us() - t);
}

void xr_beside_meet(xr_beside& b) {
    if (__atomic_load_n(&b.done, __ATOMIC_ACQUIRE)) return;
    xr_beside* self = &b;
    if (beside[b.place].compare_exchange_strong(self, nullptr)) {
        const unsigned mode = get_mode();
        set_mode(b.mode);
        b.helped++;
        beside_do(b);
        set_mode(mode);
        __atomic_store_n(&b.done, 1, __ATOMIC_RELEASE);
        return;
    }
    for (unsigned n = 0; !__atomic_load_n(&b.done, __ATOMIC_ACQUIRE); n++) xr_pool_pause(n);
}

void xr_pool_run(void (*work)(void*, int), void* arg, int count) {
    if (count > 1 && xr_pool_helpers > 0 && count < int(closed) && !in_use.exchange(true)) {
        begin();
        const int helpers = xr_pool_helpers < count - 1 ? xr_pool_helpers : count - 1;
        job_work = work;
        job_arg = arg;
        job_count = count;
        float_mode = get_mode();
        done = 0;
        allowed = helpers;
        ticket = (ticket.load() & 0xffff0000u) + 0x10000u;
        for (int k = 0; k < helpers; k++) if (asleep[k].exchange(false)) rouse(k);
        while (take(false)) {}
        // A helper may still be at its last part
        for (unsigned n = 0; done.load(std::memory_order_acquire) < count; n++) {
            spin();
#ifdef __vita__
            if (n > 20000) sceKernelDelayThread(50);   // it lost its core: give way
#else
            if (n > 2000) sched_yield();
#endif
        }
        ticket = ticket.load() | closed;
        in_use = false;
        return;
    }
    for (int i = 0; i < count; i++) { own_numbers own(5000 + i); work(arg, i); }
    __atomic_add_fetch(&xr_pool_stat[0], count, __ATOMIC_RELAXED);
}
