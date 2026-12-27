// A second place for large blocks. After some play the heap's free memory is in small pieces, and loading a save needs
// two blocks of 4 MB at once. Linked around malloc, free and realloc (--wrap, see CMakeLists.txt): what the heap has no
// piece for goes to memory that the system still has, or at last to GL's.
#include <vitasdk.h>
#include <vitaGL.h>
#include <malloc.h>
#include <reent.h>
#include <unistd.h>
#include <string.h>
#include <atomic>
#include "../platform/include/xr_draw_core.h"

extern bool tight_memory;  // game_main.cpp, "-tight"
extern unsigned xr_sectors_used, xr_sectors_blocks;  // xrMemory_POOL.cpp
extern "C" {
void xr_heap_pieces(const char* when);
void xr_heap_watch(bool on);
extern unsigned int _newlib_heap_size_user;
void* __real_malloc(size_t size);
void __real_free(void* at);
void* __real_realloc(void* at, size_t size);
}

namespace {
const size_t LEAST = 256 * 1024;
struct spare { std::atomic<void*> at; SceUID block; size_t size; };  // block -1: GL's
spare spares[8];
std::atomic<int> used;
SceKernelLwMutexWork lock;
SceUID main_thread;

// The area: a piece of the heap, taken at the start, for what is large and goes with the level. Its collision data (Pripyat: 32, 40 and 12.5 MB)
// and its AI map (up to 12 MB) lie at its beginning. All of that goes with the level, so there is always room for the next one's, while
// the rest of the heap is in small pieces by then. What they leave is for geometry the GPU's memory has no room for, from its end,
// and for what the heap has no piece for.
// Blocks of 64 KB and more go there too, from its end: beside the small ones that stay for hours (scripts, objects) they left the heap in pieces
// of 1 MB after a few levels. The heap keeps 160 MB: the pools' 58 (xrMemory_POOL.cpp), 17 that is large and stays, the small blocks and what they
// need to grow. What one of the two has no room for goes to the other.
// The first FLOOR of it is kept for the collision data of the next level: what is asked for while playing, and while a level loads before that data is
// there, goes above it, then to the heap, and only then below. On 2026-12-23, after 12 minutes of play with a long fight, nine blocks of the pools (1 MB,
// never given back) and the files being read lay there, and leaving for Pripyat ended for want of 40 MB in one piece. Only a level's geometry, which
// goes with it, may use that room (area_guests), from when the collision data is there to the level's first frame.
const size_t HUGE_ONE = 6 << 20, LARGE = 64 << 10, HEAD = 16, FLOOR = 85 << 20;
size_t AREA;  // 120 MB of 280, 104 of 264, at most 140
struct piece { char* at; size_t size; };  // sorted; with the head
piece pieces[512];
int piece_count;
char* area;
size_t area_used;
std::atomic<bool> area_guests;
std::atomic<SceUID> lasting{0};  // the thread that asks for what never comes back: a pool's block (under the pools' lock, so one at a time)
size_t area_floor = FLOOR;  // "floor 0" in now.txt: as before, to compare
size_t floor_now() { return area_guests && lasting != sceKernelGetThreadId() ? 0 : area_floor; }
std::atomic<bool> area_open;  // from the first level on: before it there are large blocks that stay

void area_list() {
    for (int i = 0; i < piece_count; ++i)
        sceClibPrintf("*   area: %u KB at %u KB, for %p\n", pieces[i].size / 1024, (pieces[i].at - area) / 1024, ((void**)pieces[i].at)[0]);
}
void* area_take(size_t want, void* who, bool any = false, size_t floor = 0) {
    const size_t size = (want + HEAD + 15) & ~size_t(15);
    char* at = 0;
    sceKernelLockLwMutex(&lock, 1, 0);
    if (area && area_open && (want >= HUGE_ONE || any) && piece_count < int(sizeof pieces / sizeof *pieces)) {
        int k = 0;
        if (want >= HUGE_ONE) {
            for (char* from = area; !at && k <= piece_count; ++k) {
                char* to = k < piece_count ? pieces[k].at : area + AREA;
                if (size_t(to - from) >= size) { at = from; break; }
                if (k < piece_count) from = to + pieces[k].size;
            }
        } else
            for (k = piece_count; !at && k >= 0; --k) {
                char* from = k ? pieces[k - 1].at + pieces[k - 1].size : area;
                char* to = k < piece_count ? pieces[k].at : area + AREA;
                if (to <= area + floor) break;
                if (from < area + floor) from = area + floor;
                if (size_t(to - from) >= size) { at = to - size; break; }
            }
        if (!at && want >= HUGE_ONE) sceClibPrintf("* the area has no room for %u KB: %u KB in %d pieces\n", want / 1024, area_used / 1024, piece_count), area_list();
        if (at) {
            memmove(&pieces[k + 1], &pieces[k], (piece_count - k) * sizeof(piece));
            pieces[k].at = at;
            pieces[k].size = size;
            ++piece_count;
            area_used += size;
            ((void**)at)[0] = who;
            ((unsigned*)(at + HEAD))[-1] = unsigned(size - HEAD + 4) | 3;  // as the heap's own, for malloc_usable_size
        }
    }
    sceKernelUnlockLwMutex(&lock, 1);
    return at ? at + HEAD : 0;
}
bool in_area(void* at) { return area && (char*)at >= area && (char*)at < area + AREA; }
size_t area_size(void* at) {  // of a block's contents
    size_t size = 0;
    sceKernelLockLwMutex(&lock, 1, 0);
    for (int i = 0; i < piece_count; ++i) if (pieces[i].at + HEAD == at) size = pieces[i].size - HEAD;
    sceKernelUnlockLwMutex(&lock, 1);
    return size;
}
void area_free(void* at) {
    sceKernelLockLwMutex(&lock, 1, 0);
    int i = 0;
    while (i < piece_count && pieces[i].at + HEAD != at) ++i;
    if (i < piece_count) {
        area_used -= pieces[i].size;
        --piece_count;
        memmove(&pieces[i], &pieces[i + 1], (piece_count - i) * sizeof(piece));
    } else
        sceClibPrintf("! free: %p is not a block of the area\n", at);
    sceKernelUnlockLwMutex(&lock, 1);
}

struct start {
    start() {
        sceKernelCreateLwMutex(&lock, "spare memory", 0, 0, 0);
        main_thread = sceKernelGetThreadId();
        const size_t heap = _newlib_heap_size_user;
        AREA = heap > (297u << 20) ? 140 << 20 : heap > (258u << 20) ? heap - (160 << 20) : 91 << 20;
        area = (char*)(((size_t)__real_malloc(AREA + 16) + 15) & ~size_t(15));
        if (area == (char*)16 || !area) area = 0;
    }
} start_now;

void* from_system(SceKernelMemBlockType type, size_t size, SceUID* block) {
    *block = sceKernelAllocMemBlock("large block", type, size, 0);
    void* at = 0;
    if (*block >= 0 && sceKernelGetMemBlockBase(*block, &at) < 0) at = 0;
    return at;
}

// From the system, or "gl", a block that GL gave
void* take(size_t size, void* gl) {
    void* at = 0;
    const char* from = "video memory";
    sceKernelLockLwMutex(&lock, 1, 0);
    for (spare& s : spares) {
        if (s.at) continue;
        const size_t quarter = 256 * 1024, page = 4096;
        if (!gl) at = from_system(SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, (size + quarter - 1) & ~(quarter - 1), &s.block);
        if (!at && !gl) at = from_system(SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, (size + page - 1) & ~(page - 1), &s.block), from = "main memory";
        if (!at && gl) at = gl, gl = 0, s.block = -1, from = "GL";
        if (!at) break;
        s.size = size;
        s.at = at;
        ++used;
        break;
    }
    sceKernelUnlockLwMutex(&lock, 1);
    if (at) sceClibPrintf("* %u KB from %s\n", size / 1024, from);
    return at;
}

// While vitaGL asks: only what lies in the heap (the area does). The GPU cannot read the system's other blocks, and vitaGL would not know how to free
// one. A texture that was moved to such a block ended the game on 2026-12-23
std::atomic<SceUID> vitagl{0};
struct vitagl_asks {
    const SceUID before = vitagl;
    vitagl_asks() { vitagl = sceKernelGetThreadId(); }
    ~vitagl_asks() { vitagl = before; }
};
void* elsewhere(size_t size, void* who) {
    if (!main_thread) return 0;
    if (vitagl == sceKernelGetThreadId()) return area_take(size, who, true, floor_now());
    if (void* at = area_take(size, who, true)) return at;
    if (size < LEAST) {
        sceClibPrintf("! No memory for %u bytes, for %p\n", size, who);
        static int said;
        if (tight_memory && !said++) xr_heap_watch(false), xr_heap_pieces("with nothing left"), area_list();
        return 0;
    }
    void* at = take(size, 0);
    // GL's memory is only for the threads that may ask for it: the game's, whose request the drawing thread carries out, and that one
    if (!at && (xr_draw_queued ? !xr_draw_foreign() : sceKernelGetThreadId() == main_thread)) {
        void* gl = 0;
        // The two large pools only for what is as large as a texture's file (4 MB): it is there while the file is read. On 2026-12-23 the Army Warehouses,
        // after seven other levels, ended here with 13 MB of the heap free and no piece of 4, while the pool for contiguous memory was full of geometry
        const vglMemType pools[] = {VGL_MEM_PHYCONT, VGL_MEM_RAM, VGL_MEM_VRAM};
        xr_on_gl([&] { for (vglMemType pool : pools) if (!gl && (pool == VGL_MEM_PHYCONT || size <= HUGE_ONE)) gl = vglAlloc(size, pool); });
        if (gl && !(at = take(size, gl))) xr_on_gl([&] { vglFree(gl); });
    }
    sceClibPrintf("* The heap has no piece of %u KB for %p: %s\n", size / 1024, who, at ? "taken from elsewhere" : "nothing left elsewhere");
    return at;
}
spare* find(void* at) {
    if (at && used)
        for (spare& s : spares) if (s.at == at) return &s;
    return 0;
}

void give_back(spare* s) {
    if (s->block < 0) xr_on_gl([&] { vglFree(s->at); });
    sceKernelLockLwMutex(&lock, 1, 0);
    if (s->block >= 0) sceKernelFreeMemBlock(s->block);
    s->at = 0;
    --used;
    sceKernelUnlockLwMutex(&lock, 1);
}
}

unsigned xr_heap_unused() { return unsigned(_newlib_heap_size_user - mallinfo().uordblks); }  // beside the area

extern "C" {
bool xr_not_heap(void* at) { return find(at) != 0; }
// Test aid: the heap block by block, how broken up it is (newlib's: size and flags 4 bytes before each block; bit 0: the one before it is in use)
extern char* __malloc_sbrk_base;
void __malloc_lock(struct _reent*);
void __malloc_unlock(struct _reent*);
void xr_heap_pieces(const char* when) {
    static const unsigned limits[] = {1 << 10, 4 << 10, 16 << 10, 64 << 10, 256 << 10, 1 << 20, 4 << 20, 0xffffffff};
    unsigned used_bytes[8] = {}, used_count[8] = {}, free_bytes[8] = {}, free_count[8] = {}, largest[6] = {};
    auto is_free = [&](unsigned size) {
        for (unsigned& l : largest) if (size > l) { const unsigned smaller = l; l = size; size = smaller; }
    };
    __malloc_lock(_REENT);
    char* at = (char*)((size_t(__malloc_sbrk_base) + 7) & ~size_t(7));
    char* const end = (char*)sbrk(0);
    const unsigned never = _newlib_heap_size_user - mallinfo().arena;  // not asked for yet; goes on after the last block
    unsigned last = never;
    while (at + 16 < end) {
        const unsigned size = ((unsigned*)at)[1] & ~7u;
        if (size < 16 || size > size_t(end - at)) break;
        if (at + size + 16 >= end) { last += size; break; }  // the top: free
        const bool in_use = ((unsigned*)(at + size))[1] & 1;
        int i = 0;
        while (size > limits[i]) ++i;
        (in_use ? used_bytes : free_bytes)[i] += size;
        ++(in_use ? used_count : free_count)[i];
        if (!in_use) is_free(size);
        at += size;
    }
    __malloc_unlock(_REENT);
    is_free(last);
    sceClibPrintf("* pools: %u KB in %u blocks\n", xr_sectors_used / 1024, xr_sectors_blocks);
    const struct mallinfo heap = mallinfo();
    sceClibPrintf("* heap %s: %u KB used beside the area, %u KB free, largest pieces %u %u %u %u %u %u KB; area %u KB in %d pieces\n", when, (heap.uordblks - (area ? AREA : 0)) / 1024,
                  (_newlib_heap_size_user - heap.uordblks) / 1024, largest[0] / 1024, largest[1] / 1024, largest[2] / 1024, largest[3] / 1024, largest[4] / 1024, largest[5] / 1024, area_used / 1024, piece_count);
    for (int i = 0; i < 8; ++i)
        sceClibPrintf("* walk: up to %u KB: used %u KB in %u, free %u KB in %u\n", limits[i] / 1024, used_bytes[i] / 1024, used_count[i], free_bytes[i] / 1024, free_count[i]);
}
void xr_area_level_open() { area_open = true; area_guests = false; }
void xr_area_guests(bool may) { area_guests = may; }  // the level's collision data is there / the level plays
void xr_area_level() {
    xr_heap_watch(false);
    if (tight_memory) xr_heap_pieces("when a level goes");
    if (tight_memory) area_list();  // the next level's spawns are there already
}
void* xr_area_buffer(size_t size) {
    void* at = area_take(size, __builtin_return_address(0), true, floor_now());
    return at ? at : area_take(size, __builtin_return_address(0), true);
}
void xr_area_lasting(bool on) { lasting = on ? sceKernelGetThreadId() : 0; }
void xr_area_floor(int mb) { area_floor = size_t(mb) << 20; }
// Test aid ("grow N" in now.txt): N blocks as the pools take them, for good, as after a long time of play
void xr_area_grow(int blocks) {
    static void* volatile kept;  // or the compiler leaves the calls out
    void* volatile busy[12];  // the area's end was in use when the pools grew, and free again when the level went
    for (void* volatile& at : busy) at = malloc(1 << 20);
    xr_area_lasting(true);
    for (int i = 0; i < blocks; ++i) kept = malloc((1 << 20) - 64);
    xr_area_lasting(false);
    for (void* at : busy) free(at);
    area_list();
}
unsigned xr_area_unused() { return area ? unsigned(AREA - area_used) : 0; }  // counts as used in the heap's own numbers
// Test aid: who takes small blocks while a level goes. xr_heap_watch(true) starts, (false) lists
static struct { void* who; unsigned bytes, count; } takers[256];
static bool watching;
static void taken(void* who, size_t size) {
    unsigned i = (size_t(who) >> 1) % 256;
    for (int n = 0; n < 256 && takers[i].who && takers[i].who != who; ++n) i = (i + 1) % 256;
    takers[i].who = who, takers[i].bytes += size, ++takers[i].count;
}
void xr_heap_watch(bool on) {
    if (!tight_memory) return;
    if (!on)
        for (auto& t : takers) if (t.bytes > 200000) sceClibPrintf("* taken: %u KB in %u for %p\n", t.bytes / 1024, t.count, t.who);
    memset(takers, 0, sizeof takers);
    watching = on;
}
void* __wrap_malloc(size_t size) {
    if (watching) taken(__builtin_return_address(0), size);
    if (size >= LARGE)
        if (void* at = area_take(size, __builtin_return_address(0), true, floor_now())) {
            if (tight_memory && size >= (2 << 20)) sceClibPrintf("* big: %u KB in the area for %p\n", size / 1024, __builtin_return_address(0));
            return at;
        }
    void* at = __real_malloc(size);
    if (tight_memory && size >= (2 << 20)) sceClibPrintf("* big: %u KB for %p\n", size / 1024, __builtin_return_address(0));
    return at ? at : elsewhere(size, __builtin_return_address(0));
}
void __wrap_free(void* at) {
    if (in_area(at)) area_free(at);
    else if (spare* s = find(at)) give_back(s);
    else __real_free(at);
}
void* __real_vgl_malloc(size_t size, vglMemType type);
void* __real_vgl_realloc(void* at, size_t size);
void* __real_memalign(size_t alignment, size_t size);
void* __wrap_vgl_malloc(size_t size, vglMemType type) {
    if (type != VGL_MEM_EXTERNAL) return __real_vgl_malloc(size, type);
    vitagl_asks now;
    return __real_vgl_malloc(size, type);
}
void* __wrap_vgl_realloc(void* at, size_t size) {
    vitagl_asks now;
    return __real_vgl_realloc(at, size);
}
void* __wrap_memalign(size_t alignment, size_t size) {  // vitaGL's textures in the heap
    if (void* at = __real_memalign(alignment, size)) return at;
    return alignment <= 16 && size >= LARGE ? area_take(size, __builtin_return_address(0), true, floor_now()) : 0;
}
void* __wrap_realloc(void* at, size_t size) {
    if (watching && size > malloc_usable_size(at)) taken(__builtin_return_address(0), size);
    const bool ours = in_area(at);
    spare* s = ours ? 0 : find(at);
    if (ours && !size) return area_free(at), (void*)0;
    if (ours && size <= area_size(at) && size >= area_size(at) / 2) return at;  // stays
    if (!s && !ours) {
        if (void* moved = __real_realloc(at, size)) return moved;
        if (!size) return 0;
    }
    void* moved = __wrap_malloc(size);
    if (!moved) return 0;
    const size_t old = ours ? area_size(at) : s ? s->size : at ? malloc_usable_size(at) : 0;
    memcpy(moved, at, old < size ? old : size);
    __wrap_free(at);
    return moved;
}
}
