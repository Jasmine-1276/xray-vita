// See xr_aim.h. The thread sleeps while neither the gyro is on nor a question waits.
#include "xr_aim.h"
#include <math.h>
#include <string.h>
#include <algorithm>
#include <atomic>
#ifdef __vita__
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/motion.h>
#else
#include <pthread.h>
#include <semaphore.h>
#include <time.h>
#endif
void Msg(const char* format, ...);

namespace {
std::atomic<bool> gyro{false}, asked{false};
std::atomic<int> turned_left{0}, turned_up{0};  // millionths of a radian: added here, taken by the game
std::atomic<float> answer{0.f};
std::atomic<int> readings{0}, failed{0};           // of the sensor, for the log
xr_aim_view question;                           // the game's while "asked" is false, the thread's while it is true
const int step_us = 4000;

float look(const xr_aim_view& v) {
    float best = 0;
    for (int i = 0; i < v.count; ++i) {
        const xr_aim_target& t = v.who[i];
        // the closest points of the line of sight (from the eye, length 1) and the capsule's upright middle line
        const float wx = v.eye[0] - t.x, wy = v.eye[1] - t.y, wz = v.eye[2] - t.z;
        const float along = v.dir[0] * wx + v.dir[1] * wy + v.dir[2] * wz, flat = 1 - v.dir[1] * v.dir[1];
        float h = flat > 1e-4f ? (wy - v.dir[1] * along) / flat : 0;
        h = std::min(std::max(h, 0.f), t.height);
        const float s = v.dir[1] * h - along;
        if (s < 0.5f) continue;  // behind the player, or on top of them
        const float dx = wx + v.dir[0] * s, dy = wy + v.dir[1] * s - h, dz = wz + v.dir[2] * s;
        const float beside = (sqrtf(dx * dx + dy * dy + dz * dz) - t.radius) / s;
        const float k = std::min(std::max(1 - beside / v.range, 0.f), 1.f);
        best = std::max(best, k * k * (3 - 2 * k));
    }
    return best;
}
void add(float left, float up, float seconds) {
    turned_left.fetch_add(int(left * seconds * 1e6f), std::memory_order_relaxed);
    turned_up.fetch_add(int(up * seconds * 1e6f), std::memory_order_relaxed);
}

#ifdef __vita__
SceUID wake = -1;
int work(SceSize, void*) {
    bool on = false;
    SceUInt64 last = 0;
    for (;;) {
        SceUInt wait = step_us;
        sceKernelWaitSema(wake, 1, on ? &wait : 0);
        const bool want = gyro.load();
        if (want != on) {
            if (want) sceMotionStartSampling(); else sceMotionStopSampling();
            on = want, last = 0;
        }
        if (on) {
            SceMotionState m;
            const int error = sceMotionGetState(&m);
            const SceUInt64 now = sceKernelGetProcessTimeWide();
            ++(error < 0 ? failed : readings);
            if (error < 0) sceMotionStartSampling();  // after the console has slept
            // Radians a second. y goes up the screen, x to its right. After a pause what was missed is left out
            else if (last && now - last < 100000) add(m.angularVelocity.y, m.angularVelocity.x, (now - last) * 1e-6f);
            last = now;
        }
        if (asked.load(std::memory_order_acquire)) { answer = look(question); asked.store(false, std::memory_order_release); }
    }
}
void rouse() { sceKernelSignalSema(wake, 1); }
void start() {
    if (wake >= 0) return;
    wake = sceKernelCreateSema("aim", 0, 0, 100, 0);
    const SceUID thread = sceKernelCreateThread("aim", work, 0x10000100 + 10, 16 << 10, 0, SCE_KERNEL_CPU_MASK_USER_2, 0);
    // The fourth core, as in xr_stream.cpp
    const char* core = sceKernelChangeThreadCpuAffinityMask(thread, SCE_KERNEL_CPU_MASK_SYSTEM) >= 0 ? "fourth" : "third";
    const int error = sceKernelStartThread(thread, 0, 0);
    Msg("* [aim] gyro and aim assist on the %s core%s", core, error < 0 ? ": NOT STARTED" : "");
}
#else
std::atomic<float> test_left{0.f}, test_up{0.f};
sem_t wake;
void* work(void*) {
    double last = 0;
    for (;;) {
        timespec t;
        clock_gettime(CLOCK_REALTIME, &t);
        t.tv_nsec += step_us * 1000;
        if (t.tv_nsec >= 1000000000) t.tv_nsec -= 1000000000, ++t.tv_sec;
        if (gyro) sem_timedwait(&wake, &t); else sem_wait(&wake);
        clock_gettime(CLOCK_MONOTONIC, &t);
        const double now = t.tv_sec + t.tv_nsec * 1e-9;
        if (gyro && last > 0 && now - last < 0.1) add(test_left, test_up, float(now - last));
        last = gyro ? now : 0;
        if (asked.load(std::memory_order_acquire)) { answer = look(question); asked.store(false, std::memory_order_release); }
    }
    return 0;
}
void rouse() { sem_post(&wake); }
void start() {
    static bool started;
    if (started) return;
    started = true;
    sem_init(&wake, 0, 0);
    pthread_t thread;
    pthread_create(&thread, 0, work, 0);
}
#endif
}  // namespace

void xr_gyro_run(bool on) {
    if (gyro.load() == on) return;
    start();
    turned_left = 0, turned_up = 0;
    gyro = on;
    rouse();
    static bool told;
    if (!on && !told && readings + failed > 100) told = true, Msg("* [aim] the gyro answered %d times, failed %d times", readings.load(), failed.load());
}
void xr_gyro_take(float& left, float& up) {
    left = turned_left.exchange(0) * 1e-6f;
    up = turned_up.exchange(0) * 1e-6f;
}
void xr_gyro_test(float left, float up) {
#ifndef __vita__
    test_left = left, test_up = up;
#endif
}
bool xr_aim_ask(const xr_aim_view& view) {
    if (asked.load(std::memory_order_acquire)) return false;
    start();
    question = view;
    asked.store(true, std::memory_order_release);
    rouse();
    return true;
}
float xr_aim_near() { return answer.load(); }
