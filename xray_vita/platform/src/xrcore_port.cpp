// Replaces the parts of xrCore that are x86 assembly or Windows-only:
// cpuid.cpp, memory_usage.cpp, xrDebug*.cpp and the start of _math.cpp.
#include "stdafx.h"

#include <malloc.h>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#endif

// As in the original, every new and delete of the program goes to the engine's memory
// manager: the game frees with one style what it made with the other.
#include <new>
#include <pthread.h>
void* operator new(size_t size) { return Memory.mem_alloc(size ? size : 1); }
void* operator new[](size_t size) { return Memory.mem_alloc(size ? size : 1); }
void operator delete(void* p) noexcept { if (p) Memory.mem_free(p); }
void operator delete[](void* p) noexcept { if (p) Memory.mem_free(p); }
void operator delete(void* p, size_t) noexcept { if (p) Memory.mem_free(p); }
void operator delete[](void* p, size_t) noexcept { if (p) Memory.mem_free(p); }
// Also the nothrow ones (std::stable_sort's buffer): the standard library would send them here anyway, a sanitizer would not
void* operator new(size_t size, const std::nothrow_t&) noexcept { return Memory.mem_alloc(size ? size : 1); }
void* operator new[](size_t size, const std::nothrow_t&) noexcept { return Memory.mem_alloc(size ? size : 1); }
void operator delete(void* p, const std::nothrow_t&) noexcept { if (p) Memory.mem_free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { if (p) Memory.mem_free(p); }

int _cpuid(_processor_info* p) {
    memset(p, 0, sizeof *p);
#ifdef __vita__
    strcpy_s(p->v_name, "ARM");
    strcpy_s(p->model_name, "Cortex-A9 MPCore");
    p->family = 7;
    p->model = 9;
#else
    strcpy_s(p->v_name, "host");
    strcpy_s(p->model_name, "generic");
#endif
    return 1;  // no MMX/SSE/3DNow! bits, so the engine takes its plain C++ paths
}

// Particle systems on several cores, see _random.h
XRCORE_API __thread CRandom* xr_random_local;
XRCORE_API volatile bool xr_particles_parallel;
static pthread_mutex_t* xr_particles_mutex() {
    static pthread_mutex_t* m = [] {
        static pthread_mutex_t mutex;
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&mutex, &attr);
        pthread_mutexattr_destroy(&attr);
        return &mutex;
    }();
    return m;
}
XRCORE_API void xr_particles_lock() { pthread_mutex_lock(xr_particles_mutex()); }
XRCORE_API void xr_particles_unlock() { pthread_mutex_unlock(xr_particles_mutex()); }
// x87 precision modes have no meaning here: VFP arithmetic is always IEEE single or double.
namespace FPU {
XRCORE_API void m24() {}
XRCORE_API void m24r() {}
XRCORE_API void m53() {}
XRCORE_API void m53r() {}
XRCORE_API void m64() {}
XRCORE_API void m64r() {}
void initialize() { ::Random.seed(u32(CPU::QPC())); }
}
XRCORE_API int xr_fixed, xr_fixed_all, xr_fixed_zero;  // FTimer.h
XRCORE_API volatile u64 xr_fixed_clock;
XRCORE_API __thread s32 xr_fixed_rand;
XRCORE_API int xr_rand_log;  // set for the frames asked for (app/game_lua.cpp)
XRCORE_API __thread int xr_rand_n;
void CRandom::xr_fixed_drawn(void* by) { if (xr_rand_log) Msg("#rand %d %lx %d %p", xr_rand_log, (unsigned long)pthread_self() & 0xffffff, ++xr_rand_n, by); }
static unsigned fill_byte;
static unsigned long fill_from, fill_to;
XRCORE_API void xr_fixed_clear(void* p, size_t size, void* by) {
    if (p) memset(p, (unsigned long)by >= fill_from && (unsigned long)by < fill_to ? fill_byte : 0, size);
}
XRCORE_API void xr_fixed_start(const char* command_line) {
    const char* at = strstr(command_line, "-fixed ");
    if (!at || sscanf(at, "-fixed %d", &xr_fixed) != 1 || xr_fixed < 1 || xr_fixed > 100) { xr_fixed = 0; return; }
    xr_fixed_all = strstr(command_line, "-serial") != 0;
    xr_fixed_zero = xr_fixed_all || strstr(command_line, "-clear");
    xr_fixed_clock = CPU::qpc_freq * 10;
    srand(1);
    xr_fixed_seed(0, 0);
    if (const char* fill = strstr(command_line, "-fill ")) sscanf(fill, "-fill %u %lx %lx", &fill_byte, &fill_from, &fill_to);
}

namespace CPU {
XRCORE_API u64 clk_per_second, clk_per_milisec, clk_per_microsec, clk_overhead;
XRCORE_API float clk_to_seconds, clk_to_milisec, clk_to_microsec;
XRCORE_API u64 qpc_freq, qpc_overhead;
XRCORE_API u32 qpc_counter;
XRCORE_API _processor_info ID;

XRCORE_API u64 QPC() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    ++qpc_counter;
    return u64(t.QuadPart);
}

// GetCLK() is the same microsecond timer as QPC() here, so there is nothing to
// calibrate and start-up does not need the original's one-second busy loop.
void Detect() {
    _cpuid(&ID);
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    qpc_freq = clk_per_second = u64(f.QuadPart);
    clk_per_milisec = clk_per_second / 1000;
    clk_per_microsec = clk_per_milisec / 1000;
    clk_to_seconds = 1.f / clk_per_second;
    clk_to_milisec = 1000.f / clk_per_second;
    clk_to_microsec = 1000000.f / clk_per_second;
    qpc_overhead = clk_overhead = 0;
}
}

void _initialize_cpu() {
    Msg("* Detected CPU: %s %s", CPU::ID.v_name, CPU::ID.model_name);
    Fidentity.identity();
    Didentity.identity();
    pvInitializeStatics();
    FPU::initialize();
    _initialize_cpu_thread();
}

void _initialize_cpu_thread() {
#ifdef __arm__
    // Flush denormals to zero, as the original does with SSE.
    u32 fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr | 1u << 24));
#endif
}

void thread_name(const char*) {}

struct THREAD_STARTUP {
    thread_t* entry;
    void* args;
};
static void thread_entry(void* params) {
    THREAD_STARTUP start = *(THREAD_STARTUP*)params;
    xr_free(params);
    _initialize_cpu_thread();
    start.entry(start.args);
}
void thread_spawn(thread_t* entry, const char*, unsigned stack, void* arglist) {
    THREAD_STARTUP* s = xr_alloc<THREAD_STARTUP>(1);
    s->entry = entry;
    s->args = arglist;
    R_ASSERT(_beginthread(thread_entry, stack, s) != uintptr_t(-1));
}

// Memory statistics
XRCORE_API void vminfo(size_t* _free, size_t* reserved, size_t* committed) {
    *_free = *reserved = *committed = 0;
#ifdef __vita__
    SceKernelFreeMemorySizeInfo info;
    info.size = sizeof info;
    if (sceKernelGetFreeMemorySize(&info) >= 0) *_free = info.size_user;
#endif
    *committed = mem_usage_impl(0, 0, 0);
}
XRCORE_API void log_vminfo() {
    size_t w_free, w_reserved, w_committed;
    vminfo(&w_free, &w_reserved, &w_committed);
    Msg("* memory: free[%u K], used[%u K]", u32(w_free / 1024), u32(w_committed / 1024));
}
XRCORE_API u32 mem_usage_impl(HANDLE, u32* used, u32* free) {
    const struct mallinfo info = mallinfo();
    if (used) *used = 0;
    if (free) *free = info.ordblks;
    return info.uordblks;
}
u32 xrMemory::mem_usage(u32* used, u32* free) { return mem_usage_impl(0, used, free); }

// Errors: write them to the log, then stop. There is no dialog to choose "ignore" in.
char g_application_path[256];  // set by xrCore::_initialize, for error reports
XRCORE_API xrDebug Debug;
void xrDebug::_initialize(const bool&) { handler = 0; m_on_dialog = 0; }
void xrDebug::_destroy() {}
LPCSTR xrDebug::error2string(long code) { return strerror(code); }
void xrDebug::do_exit(const std::string& message) {
    OutputDebugString(message.c_str());
    OutputDebugString("\n");
    if (mem_initialized && LogFile && xr_FS) {
        Log(message.c_str());
        FlushLog();
    }
#ifdef __vita__
    sceKernelExitProcess(1);
#endif
    exit(1);
}
void xrDebug::backend(const char* expression, const char* description, const char* arg0, const char* arg1,
                      const char* file, int line, const char* function, bool&) {
    char text[2048];
    snprintf(text, sizeof text, "FATAL ERROR\nExpression: %s\nFunction: %s\nFile: %s:%d\nDescription: %s\n%s%s%s",
             expression, function, file, line, description ? description : "", arg0 ? arg0 : "",
             arg1 ? "\n" : "", arg1 ? arg1 : "");
    if (handler) handler();
    do_exit(text);
}
void xrDebug::error(long code, const char* e1, const char* file, int line, const char* f, bool& i) {
    backend(error2string(code), e1, 0, 0, file, line, f, i);
}
void xrDebug::error(long code, const char* e1, const char* e2, const char* file, int line, const char* f, bool& i) {
    backend(error2string(code), e1, e2, 0, file, line, f, i);
}
void xrDebug::fail(const char* e1, const char* file, int line, const char* f, bool& i) {
    backend("assertion failed", e1, 0, 0, file, line, f, i);
}
void xrDebug::fail(const char* e1, const std::string& e2, const char* file, int line, const char* f, bool& i) {
    backend(e1, e2.c_str(), 0, 0, file, line, f, i);
}
void xrDebug::fail(const char* e1, const char* e2, const char* file, int line, const char* f, bool& i) {
    backend(e1, e2, 0, 0, file, line, f, i);
}
void xrDebug::fail(const char* e1, const char* e2, const char* e3, const char* file, int line, const char* f, bool& i) {
    backend(e1, e2, e3, 0, file, line, f, i);
}
void xrDebug::fail(const char* e1, const char* e2, const char* e3, const char* e4, const char* file, int line,
                   const char* f, bool& i) {
    backend(e1, e2, e3, e4, file, line, f, i);
}
void xrDebug::fatal(const char* file, int line, const char* function, const char* F, ...) {
    char text[1024];
    va_list args;
    va_start(args, F);
    vsnprintf(text, sizeof text, F, args);
    va_end(args);
    bool ignore = false;
    backend("fatal error", text, 0, 0, file, line, function, ignore);
}
XRCORE_API void LogStackTrace(LPCSTR header) { Log(header); }
