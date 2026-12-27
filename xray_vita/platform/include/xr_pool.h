// A few helper threads for work that splits into independent parts (physics). See platform/src/xr_pool.cpp.
#pragma once
// Calls work(arg,i) for i = 0..count-1, on this thread and the helpers, and returns when all are done. Parts are handed out
// in order. If another thread is using the helpers, this one does everything itself.
void xr_pool_run(void (*work)(void* arg, int i), void* arg, int count);
extern int xr_pool_helpers;      // how many may help: 0 to 2
extern unsigned xr_pool_stat[2]; // parts done by the calling thread, by helpers

// One piece of work that goes on beside the calling thread. xr_beside_go gives it to a helper, xr_beside_end returns when it
// is done: if no helper has begun it by then, the calling thread does it there. Each object belongs to one thread, which
// always ends what it began; ending something that was not begun does nothing.
struct xr_beside {
    void (*work)(void* arg) = 0;
    void* arg = 0;
    const char* name;            // for "profile"
    unsigned mode = 0;           // of the calling thread's floating point unit
    int place = -1;              // where it waits for a helper
    bool begun = false;
    volatile int done = 0;
    unsigned times = 0, helped = 0, us = 0, waited = 0;   // begun, by helpers, how long it took, how long the end waited
    xr_beside(const char* n) : name(n) {}
};
extern int xr_beside_on;         // 0: all work is done in xr_beside_end
void xr_beside_go(xr_beside& b, void (*work)(void* arg), void* arg);
void xr_beside_end(xr_beside& b);
// For another thread that needs the result, while the one it belongs to goes on: returns when it is done, does it itself if nobody has begun.
// Only if xr_beside_given(b); the owner must not begin b again before this has returned.
void xr_beside_meet(xr_beside& b);
inline bool xr_beside_given(const xr_beside& b) { return b.begun && b.place >= 0; }
// In a loop that waits for a moment for another thread, n counting up: gives way if it takes long.
void xr_pool_pause(unsigned n);
// For long work on a helper, between two pieces of it: does what others are waiting for. On any other thread it does nothing.
void xr_beside_lend();
// For a thread that has nothing to do but wait: does one part or piece that others wait for. False: there was none.
bool xr_pool_help();
