#include "memory.h"

#include <malloc.h>
#ifdef __vita__
#include <psp2/kernel/sysmem.h>
#include <vitaGL.h>
#endif

namespace mem {

struct Entry {
    Pool pool;
    LPCSTR name;
    u32 size;
};
static Entry entries[64];
static u32 entry_count;
static u32 pool_used[PoolCount];
static LPCSTR const pool_name[PoolCount] = {"main", "video"};

static void charge(Pool pool, LPCSTR name, u32 size) {
    R_ASSERT(entry_count < sizeof entries / sizeof *entries);
    entries[entry_count++] = Entry{pool, name, size};
    pool_used[pool] += size;
    if (pool_used[pool] > kBudget[pool])
        Debug.fatal(DEBUG_INFO, "Out of %s memory budget: '%s' needs %u KB, %u of %u KB already used", pool_name[pool],
                    name, size / 1024, (pool_used[pool] - size) / 1024, kBudget[pool] / 1024);
}

void init() {
    charge(Main, "C heap", kHeapSize);
    charge(Main, "program", kProgramReserve);
    charge(Main, "GPU driver", kDriverReserve);
    charge(Video, "GPU parameter buffer", kParameterBuffer);
}

#ifdef __vita__
static const vglMemType gl_pool[PoolCount] = {VGL_MEM_RAM, VGL_MEM_VRAM};
#endif

void pools_created() {
#ifdef __vita__
    for (int p = 0; p < PoolCount; ++p) {
        const u32 total = vglMemTotal(gl_pool[p]), left = vglMemFree(gl_pool[p]);
        if (total < kPool[p]) Debug.fatal(DEBUG_INFO, "vitaGL got %u of %u KB of %s memory", total / 1024, kPool[p] / 1024, pool_name[p]);
        charge(Pool(p), "vitaGL", total - left);
    }
#endif
}

void* alloc(Pool pool, LPCSTR name, u32 size) {
    size = (size + 255) & ~255;
    charge(pool, name, size);
#ifdef __vita__
    void* data = vglAlloc(size, gl_pool[pool]);
    if (!data) Debug.fatal(DEBUG_INFO, "Cannot allocate %u KB of %s memory for '%s': %u KB left", size / 1024, pool_name[pool], name, u32(vglMemFree(gl_pool[pool]) / 1024));
#else
    void* data = memalign(256, size);
    R_ASSERT(data);
#endif
    memset(data, 0, size);
    return data;
}

u32 used(Pool pool) { return pool_used[pool]; }
u32 heap_used() { return mallinfo().uordblks; }

void report() {
    for (int p = 0; p < PoolCount; ++p) {
        Msg("* %s memory:", pool_name[p]);
        for (u32 i = 0; i < entry_count; ++i)
            if (entries[i].pool == p) Msg("    %-24s %7.2f MB", entries[i].name, entries[i].size / float(MiB));
        Msg("    %-24s %7.2f MB of %u budgeted, %u available", "total", pool_used[p] / float(MiB), kBudget[p] / MiB,
            kLimit[p] / MiB);
    }
#ifdef __vita__
    Msg("* Left in vitaGL's pools: main %.2f MB, video %.2f MB", vglMemFree(VGL_MEM_RAM) / float(MiB), vglMemFree(VGL_MEM_VRAM) / float(MiB));
#endif
    Msg("* C heap in use: %.2f of %u MB", heap_used() / float(MiB), kHeapSize / MiB);
#ifdef __vita__
    SceKernelFreeMemorySizeInfo info;
    info.size = sizeof info;
    if (sceKernelGetFreeMemorySize(&info) >= 0)
        Msg("* Free, as reported by the system: main %.2f MB, video %.2f MB, contiguous %.2f MB", info.size_user / float(MiB),
            info.size_cdram / float(MiB), info.size_phycont / float(MiB));
#endif
}

}
