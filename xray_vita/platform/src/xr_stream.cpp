// Texture streaming, see xr_stream.h.
#include "windows.h"
#include "d3d9.h"
#include "xr_stream.h"
#include "xr_stream_file.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <algorithm>
#include <atomic>
#include <vector>
#ifdef __vita__
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <vitaGL.h>
extern "C" int vglTextureLevels(GLuint name, const void* data, GLsizei w, GLsizei h, GLsizei levels);  // third_party/vitaGL-again.c
extern "C" const void* vglTextureOwn(GLuint name);
#else
#include <semaphore.h>
#include <time.h>
void xr_stream_upload(unsigned gl_name, const BYTE* data, unsigned w, unsigned h, unsigned block, unsigned levels, bool dxt3);  // d3d9_gl.cpp
#endif
void Msg(const char* format, ...);

int xr_stream_on = 1;
int xr_stream_most = 64;  // "r_stream_pool", MB: at most that much for the larger versions
bool xr_stream_look, xr_stream_not_now;  // the game's thread alone changes them

namespace {
typedef unsigned char u8;
typedef unsigned u32;
const u32 chunk_size = (1 << 20) + 4096;
const u32 piece = 64 << 10;        // read at once: others can use the card in between
const u32 frames_behind = 4;       // the GPU may still read what the last frames used
const u32 most_seen = 6144;

struct place { int chunk; u32 at, size; };                       // of the pool; chunk -1: none
struct entry {
    IDirect3DBaseTexture9* texture;
    place room;                    // of the version in use, if have > 0
    int have, most;                // 0: 128 texels, 1: 256, 2: 512
    int next;                      // on its way or waiting for the switch: that version; -1: none
    place next_room;
    bool arrived, known, reserved; // known: some surface has it
    int base_levels;               // vitaGL's count for the 128 texel version
    float want;                    // texels that the longer side should have, as last seen
    float cover;                   // of the screen its surfaces cover, about: large walls and floors go first
    int wanted;                    // the version for that
    u32 wanted_at;                 // when the version in use was last needed, ms
};
struct surface { float box[6]; float area, density; int texture[3]; float times[3]; };  // models: box[0] is the radius
struct sight { u32 surface; float distance_sqr; };
struct late { place room; u32 frame; };

pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
struct guard { guard() { pthread_mutex_lock(&lock); } ~guard() { pthread_mutex_unlock(&lock); } };

std::vector<xr_stream_row> rows;
std::vector<entry> entries;
std::vector<surface> level, models;
std::vector<u8*> chunks;
std::vector<place> holes;          // free, by chunk and place
int closing = -1;                  // the chunk that is being emptied, to be given back to GL
size_t asked_chunks;               // as many as xr_stream_open got: never more
std::vector<late> leaving;
std::vector<int> ready;            // entries for the next switch
HANDLE file = INVALID_HANDLE_VALUE;
char file_name[260];
std::atomic<bool> run, ask;        // ask: the thread would like the next whole frame
std::atomic<u32> frames;           // shown
u32 level_number;                  // counts level ends

sight seen[2][most_seen];
u32 seen_count, handed_count, handed_level;
int seen_in;                       // the game's thread writes here
float handed_camera[3], handed_pixels;
bool handed;

// for the log
u32 loads, load_kb, no_room, drops, longest_ms, longest_wait;

#ifdef __vita__
SceUID thread = -1, wake = -1;
u32 now_ms() { return u32(sceKernelGetProcessTimeWide() / 1000); }
void doze() { SceUInt t = 200000; sceKernelWaitSema(wake, 1, &t); }
void rouse() { sceKernelSignalSema(wake, 1); }
#else
pthread_t thread;
sem_t wake;
u32 now_ms() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return u32(t.tv_sec * 1000ull + t.tv_nsec / 1000000); }
void doze() {
    timespec t; clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += 200000000; if (t.tv_nsec >= 1000000000) t.tv_nsec -= 1000000000, ++t.tv_sec;
    sem_timedwait(&wake, &t);
}
void rouse() { sem_post(&wake); }
#endif

// --- The pool
u32 size_of(const xr_stream_row& r, int version, int most) {     // that version and all smaller ones
    u32 size = 0;
    for (u32 l = most - version; l < r.levels; ++l) size += xr_stream_level(std::max(r.w >> l, 1), std::max(r.h >> l, 1), r.block);
    return size;
}
u32 room_of(u32 size) { return (size + 15) & ~15u; }
void give_back(std::vector<place>& list, place p) {
    if (p.chunk < 0 || !p.size) return;
    auto i = std::lower_bound(list.begin(), list.end(), p, [](const place& a, const place& b) { return a.chunk != b.chunk ? a.chunk < b.chunk : a.at < b.at; });
    i = list.insert(i, p);
    if (i + 1 != list.end() && i[1].chunk == p.chunk && i->at + i->size == i[1].at) { i->size += i[1].size; list.erase(i + 1); }
    if (i != list.begin() && i[-1].chunk == p.chunk && i[-1].at + i[-1].size == i->at) { i[-1].size += i->size; list.erase(i); }
}
int best_hole(const std::vector<place>& list, u32 size) {
    int best = -1;
    for (size_t i = 0; i < list.size(); ++i) if (list[i].chunk != closing && list[i].size >= size && (best < 0 || list[i].size < list[best].size)) best = int(i);
    return best;
}
place take(u32 size) {
    const int i = best_hole(holes, size);
    if (i < 0) return {-1, 0, 0};
    const place p = {holes[i].chunk, holes[i].at, size};
    holes[i].at += size, holes[i].size -= size;
    if (!holes[i].size) holes.erase(holes.begin() + i);
    return p;
}
void leave(place p) { if (p.chunk >= 0 && p.size) leaving.push_back({p, frames.load()}); }
void clear_late() {
    const u32 f = frames.load();
    size_t kept = 0;
    for (const late& l : leaving) if (f - l.frame >= frames_behind) give_back(holes, l.room); else leaving[kept++] = l;
    leaving.resize(kept);
}

// --- The pool's size: smaller when GL has little memory left, for the models and pictures that a level needs in any case
const u32 fewest_chunks = 4;
const u32 little_free = 4 << 20, ample_free = 11 << 20, loading_free = 7 << 20;
u32 live_chunks() { u32 n = 0; for (const u8* c : chunks) n += c != 0; return n; }
u8* new_chunk() {
#ifdef __vita__
    u8* c = (u8*)vglAlloc(chunk_size, VGL_MEM_VRAM);
    return c ? c : (u8*)vglAlloc(chunk_size, VGL_MEM_RAM);
#else
    return (u8*)malloc(chunk_size);
#endif
}
u32 gl_free() {
#ifdef __vita__
    return vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM);
#else
    return ample_free;
#endif
}
// GL's thread, with the lock: gives that chunk back if nothing is in it
bool drop_chunk(int c) {
    for (size_t i = 0; i < holes.size(); ++i) if (holes[i].chunk == c && holes[i].size == chunk_size) {
#ifdef __vita__
        vglFree(chunks[c]);
#else
        free(chunks[c]);
#endif
        chunks[c] = 0;
        holes.erase(holes.begin() + i);
        return true;
    }
    return false;
}
// GL's thread, with the lock, after each frame
void fit_pool() {
    if (closing >= 0) {
        if (!drop_chunk(closing)) return;
        closing = -1;
        Msg("* [stream] %u MB for the larger versions of textures now, %u KB free", live_chunks(), gl_free() >> 10);
        return;
    }
    static u32 looked;                                            // once a second
    if (now_ms() - looked < 1000) return;
    looked = now_ms();
    const u32 have = live_chunks(), most = std::max(std::min(u32(asked_chunks), u32(std::max(xr_stream_most, 0))), std::min(fewest_chunks, u32(asked_chunks))), room = gl_free();
    if (have > fewest_chunks && (have > most || room < little_free)) {
        std::vector<u32> empty(chunks.size(), 0);                 // the one with the least in it
        for (const place& p : holes) empty[p.chunk] += p.size;
        for (size_t c = 0; c < chunks.size(); ++c) if (chunks[c] && (closing < 0 || empty[c] > empty[closing])) closing = int(c);
    } else if (have < most && room >= ample_free)
        for (size_t c = 0; c < chunks.size(); ++c) if (!chunks[c]) {
            if (!(chunks[c] = new_chunk())) break;
            give_back(holes, {int(c), 0, chunk_size});
            Msg("* [stream] %u MB for the larger versions of textures again, %u KB free", live_chunks(), gl_free() >> 10);
            break;
        }
}
// Streaming thread, with the lock: one texture out of the closing chunk, into another one if there is room, otherwise back to 128 texels
void empty_chunk() {
    if (closing < 0) return;
    for (size_t i = 0; i < entries.size(); ++i) {
        entry& e = entries[i];
        if (!e.texture || !e.have || e.next >= 0 || e.room.chunk != closing) continue;
        const u32 size = size_of(rows[i], e.have, e.most);
        const place to = take(room_of(size));
        e.next = to.chunk >= 0 ? e.have : 0, e.next_room = to, e.arrived = true;
        if (to.chunk >= 0) memcpy(chunks[to.chunk] + to.at, chunks[e.room.chunk] + e.room.at, size); else ++drops;
        ready.push_back(int(i));
        return;
    }
}

// --- What the last frame had on the screen (streaming thread)
std::vector<float> texels, covers; // by entry
void look_at(const sight* s, u32 count, const float* eye, float pixels) {
    std::fill(texels.begin(), texels.end(), 0.f);
    std::fill(covers.begin(), covers.end(), 0.f);
    const float screen = pixels * pixels / (960.f * 544.f);
    for (u32 i = 0; i < count; ++i) {
        const bool model = s[i].surface >> 31;
        const u32 n = (s[i].surface & 0x7fffffff) - 1;
        const std::vector<surface>& all = model ? models : level;
        if (n >= all.size()) continue;
        const surface& f = all[n];
        float d;
        if (!model) {
            float sum = 0;
            for (int k = 0; k < 3; ++k) { const float o = std::max(std::max(f.box[k] - eye[k], eye[k] - f.box[k + 3]), 0.f); sum += o * o; }
            d = std::max(sqrtf(sum), .5f);
        } else if (s[i].distance_sqr < 0) d = .25f;
        else d = std::max(sqrtf(s[i].distance_sqr) - f.box[0] * .7f, .3f);
        const float side = pixels / (d * f.density);
        const float cover = std::min(f.area * screen / (d * d), 1.f);
        for (int k = 0; k < 3; ++k) if (f.texture[k] >= 0) {
            float& t = texels[f.texture[k]];
            t = std::max(t, side / f.times[k]);
            covers[f.texture[k]] += cover;
        }
    }
    const u32 now = now_ms();
    for (size_t i = 0; i < entries.size(); ++i) {
        entry& e = entries[i];
        if (!e.texture) continue;
        const xr_stream_row& r = rows[i];
        e.cover = e.known ? covers[i] : .02f;
        // No surface has it, so nothing tells its size: as large as without streaming
        e.want = e.known ? texels[i] * sqrtf(float(std::max(r.w, r.h)) / std::min(r.w, r.h)) : 200.f;
        e.wanted = std::min(e.want > 256.f ? 2 : e.want > 128.f ? 1 : 0, e.most);
        if (e.wanted >= e.have) e.wanted_at = now;
    }
}

// Makes room, free some frames later. What has not been needed for the longest time goes
// first; then, if that is not enough, the largest versions of what covers less than a quarter as much of the screen.
// False: that would not be enough.
bool make_room(u32 size, float cover) {
    std::vector<place> would = holes;
    for (const late& l : leaving) give_back(would, l.room);
    for (const entry& e : entries) if (e.arrived && e.next >= 0 && e.next < e.have) {
        place p = e.room; p.size -= e.next_room.chunk >= 0 ? e.next_room.size : 0; give_back(would, p);
    }
    if (best_hole(would, size) >= 0) return true;
    const u32 now = now_ms();
    static std::vector<int> old;
    old.clear();
    for (size_t i = 0; i < entries.size(); ++i) {
        const entry& e = entries[i];
        if (e.texture && e.have && e.next < 0 && e.wanted < e.have && now - e.wanted_at > 1500) old.push_back(int(i));
    }
    std::sort(old.begin(), old.end(), [](int a, int b) { return entries[a].wanted_at < entries[b].wanted_at; });
    const size_t unused = old.size(), before = ready.size();
    for (size_t i = 0; i < entries.size(); ++i) {
        const entry& e = entries[i];
        if (e.texture && e.have && e.next < 0 && e.wanted >= e.have && e.cover < cover * .25f) old.push_back(int(i));
    }
    std::sort(old.begin() + unused, old.end(), [](int a, int b) { return entries[a].cover < entries[b].cover; });
    for (size_t k = 0; k < old.size(); ++k) {
        const int i = old[k];
        entry& e = entries[i];
        e.next = k < unused ? e.wanted : e.have - 1;
        e.next_room = {-1, 0, 0};
        place gone = e.room;
        if (e.next) {                                            // the smaller version is the end of the larger one
            const u32 keep = room_of(size_of(rows[i], e.next, e.most));
            e.next_room = {e.room.chunk, e.room.at + (size_of(rows[i], e.have, e.most) - size_of(rows[i], e.next, e.most)), keep};
            gone.size = e.next_room.at - gone.at;
        }
        e.arrived = true;
        ready.push_back(i);
        ++drops;
        give_back(would, gone);
        if (best_hole(would, size) >= 0) return true;
    }
    // Not enough for it: leave the others as they are
    for (size_t k = before; k < ready.size(); ++k) { entries[ready[k]].next = -1; entries[ready[k]].arrived = false; --drops; }
    ready.resize(before);
    return false;
}

bool load_one() {
    static u8* const buffer = (u8*)malloc(piece);
    int best = -1, version = 0;
    place room = {-1, 0, 0};
    xr_stream_row r;
    u32 size, from;
    {
        guard g;
        clear_late();
        empty_chunk();
        if (!xr_stream_on) {                                      // "r_stream 0" while playing: all back to 128 texels
            for (size_t i = 0; i < entries.size(); ++i) {
                entry& e = entries[i];
                if (!e.texture || !e.have || e.next >= 0) continue;
                e.next = 0, e.next_room = {-1, 0, 0}, e.arrived = true;
                ready.push_back(int(i));
                ++drops;
            }
            return false;
        }
        static std::vector<std::pair<float, int>> list;          // too coarse by how much, on how much of the screen
        list.clear();
        for (size_t i = 0; i < entries.size(); ++i) {
            const entry& e = entries[i];
            if (e.texture && e.next < 0 && e.wanted > e.have) list.push_back({-std::min(e.want / float(xr_stream_base << e.have), 4.f) * (e.cover + .001f), int(i)});
        }
        std::sort(list.begin(), list.end());
        int tries = 0;
        for (const auto& l : list) {
            const int i = l.second;
            const entry& e = entries[i];
            bool coming = false;
            for (version = e.wanted; version > e.have; --version) {
                room = take(room_of(size_of(rows[i], version, e.most)));
                if (room.chunk >= 0) break;
            }
            if (version < e.wanted && tries++ < 4) coming = make_room(room_of(size_of(rows[i], e.wanted, e.most)), e.cover);
            if (room.chunk >= 0) { best = i; break; }
            ++no_room;
            if (coming) return false;                             // the next must not take what is being freed for this one
        }
        if (best < 0) return false;
        entry& e = entries[best];
        e.next = version, e.next_room = room, e.arrived = false;
        r = rows[best];
        size = size_of(r, version, e.most);
        from = r.at + r.size - size;
    }
    const u32 began = now_ms();
    bool good = SetFilePointer(file, from, 0, FILE_BEGIN) == from;
    u8* to = chunks[room.chunk] + room.at;
    for (u32 done = 0; good && done < size;) {
        const u32 n = std::min(piece, size - done);
        DWORD got = 0;
        good = ReadFile(file, buffer, n, &got, 0) && got == n;
        if (good) memcpy(to + done, buffer, n);
        done += n;
    }
    guard g;
    entry& e = entries[best];
    if (!good) Msg("! [stream] cannot read texture %d", best);
    if (!good || !e.texture) {                                    // or deleted meanwhile; xr_stream_gone left the room to this
        give_back(holes, room);
        e.next = -1, e.next_room = {-1, 0, 0};
        if (!good) e.most = e.have;
        return good;
    }
    e.arrived = true;
    ready.push_back(best);
    ++loads, load_kb += size >> 10, longest_ms = std::max(longest_ms, now_ms() - began);
    return true;
}

void work() {
    static sight mine[most_seen];
    while (run) {
        u32 count = 0;
        float eye[3], pixels;
        {
            guard g;
            if (handed) {
                count = handed_level == level_number ? handed_count : 0;
                memcpy(mine, seen[seen_in ^ 1], count * sizeof(sight));
                memcpy(eye, handed_camera, sizeof eye);
                pixels = handed_pixels;
                handed = false;
            }
        }
        if (count) { guard g; if (handed_level == level_number) look_at(mine, count, eye, pixels); }
        ask = true;
        for (int i = 0; i < 3 && run && load_one(); ++i) {}
        if (run) doze();
    }
}
#ifdef __vita__
int entry_point(SceSize, void*) { work(); return 0; }
#else
void* entry_point(void*) { work(); return 0; }
#endif
}

// ---
bool xr_stream_open(const char* name, unsigned pool_mb) {
    if (run) return true;
    file = CreateFile(name, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
    if (file == INVALID_HANDLE_VALUE) { Msg("* [stream] no %s: textures as in the archives", name); return false; }
    snprintf(file_name, sizeof file_name, "%s", name);
    xr_stream_head head;
    DWORD got = 0;
    bool good = ReadFile(file, &head, sizeof head, &got, 0) && got == sizeof head && !memcmp(head.magic, "XTS1", 4) && head.count && head.count < 65536;
    if (good) {
        rows.resize(head.count);
        good = ReadFile(file, &rows[0], head.count * sizeof rows[0], &got, 0) && got == head.count * sizeof rows[0];
    }
    if (good)
        for (int i = 0; i < int(pool_mb); ++i) {
            u8* c = new_chunk();
            if (!c) break;
            holes.push_back({int(chunks.size()), 0, chunk_size});
            chunks.push_back(c);
        }
    if (!good || chunks.empty()) { Msg("! [stream] cannot use %s", name); CloseHandle(file); file = INVALID_HANDLE_VALUE; rows.clear(); return false; }
    asked_chunks = chunks.size();
    entry none = {};
    none.next = -1, none.room.chunk = none.next_room.chunk = -1;
    entries.assign(rows.size(), none);
    texels.assign(rows.size(), 0.f);
    covers = texels;
    for (size_t i = 0; i < rows.size(); ++i) entries[i].most = std::max(rows[i].w, rows[i].h) > 256 ? 2 : 1;
    run = true;
    const char* core = "one";
#ifdef __vita__
    wake = sceKernelCreateSema("textures", 0, 0, 1, 0);
    thread = sceKernelCreateThread("textures", entry_point, 0x10000100 + 20, 32 << 10, 0, SCE_KERNEL_CPU_MASK_USER_2, 0);
    // The fourth core, as in sound_port.cpp
    core = sceKernelChangeThreadCpuAffinityMask(thread, SCE_KERNEL_CPU_MASK_SYSTEM) >= 0 ? "fourth" : "third";
    sceKernelStartThread(thread, 0, 0);
#else
    sem_init(&wake, 0, 0);
    pthread_create(&thread, 0, entry_point, 0);
#endif
    Msg("* [stream] %u textures in %s, %u MB for their larger versions, on the %s core", u32(rows.size()), name, u32(chunks.size()), core);
    return true;
}
void xr_stream_close() {
    if (!run) return;
    run = false;
    rouse();
#ifdef __vita__
    sceKernelWaitThreadEnd(thread, 0, 0);
    sceKernelDeleteThread(thread);
#else
    pthread_join(thread, 0);
#endif
    CloseHandle(file);
}

int xr_stream_number(const char* name) {
    if (rows.empty()) return -1;
    const uint64_t h = xr_stream_name(name);
    const auto i = std::lower_bound(rows.begin(), rows.end(), h, [](const xr_stream_row& r, uint64_t n) { return r.name < n; });
    return i != rows.end() && i->name == h ? int(i - rows.begin()) : -1;
}
int xr_stream_find(const char* name, const void* dds, size_t bytes) {
    if (!xr_stream_on || xr_stream_not_now) return -1;
    const int i = xr_stream_number(name);
    if (i < 0 || xr_stream_check((const uint8_t*)dds, bytes) != rows[i].check) return -1;
    guard g;
    if (entries[i].reserved) return -1;
    entries[i].reserved = true;
    return i;
}
void xr_stream_live(int i, IDirect3DBaseTexture9* t) {
    guard g;
    entry& e = entries[i];
    t->stream = i;
    e.texture = t;
    e.have = e.wanted = 0, e.want = 0, e.base_levels = 0;
}
void xr_stream_gone(IDirect3DBaseTexture9* t) {
    if (t->stream < 0) return;
    guard g;
    entry& e = entries[t->stream];
    if (e.texture != t) return;
    leave(e.room);
    if (e.next >= 0 && e.arrived) {
        if (e.next > e.have || e.next_room.chunk != e.room.chunk) leave(e.next_room);  // otherwise a part of e.room
        ready.erase(std::remove(ready.begin(), ready.end(), t->stream), ready.end());
        e.next = -1;
    }                                                             // still being read: load_one sees that the texture is gone
    if (e.next < 0) e.next_room = {-1, 0, 0};
    e.room = {-1, 0, 0};
    e.texture = 0, e.reserved = false, e.have = 0;
    t->stream = -1;
}

unsigned xr_stream_surface(const float* box, float radius, float density, const int* textures, const float* times, int count) {
    if (rows.empty() || !count || !(density > 0)) return 0;
    surface s = {};
    if (box) memcpy(s.box, box, sizeof s.box); else s.box[0] = exp2f(roundf(log2f(std::max(radius, .01f)) * 4) / 4);
    const float x = box ? box[3] - box[0] : 0, y = box ? box[4] - box[1] : 0, z = box ? box[5] - box[2] : 0;
    s.area = box ? std::max(std::max(x * y, y * z), x * z) : 2 * s.box[0] * s.box[0];
    s.density = box ? density : exp2f(roundf(log2f(density) * 8) / 8);
    for (int k = 0; k < 3; ++k) s.texture[k] = k < count ? textures[k] : -1, s.times[k] = k < count ? times[k] : 1;
    guard g;
    for (int k = 0; k < count && k < 3; ++k) entries[textures[k]].known = true;
    std::vector<surface>& all = box ? level : models;
    if (!box) for (size_t i = 0; i < all.size(); ++i) if (!memcmp(&all[i], &s, sizeof s)) return 0x80000001u + u32(i);
    all.push_back(s);
    return u32(all.size()) | (box ? 0 : 0x80000000u);
}
void xr_stream_level_end() {
    if (rows.empty()) return;
    guard g;
    level.clear();
    level.shrink_to_fit();
    ++level_number;
    handed = false;
    seen_count = 0;
}

void xr_stream_see_(unsigned surface, float distance_sqr) {
    if (seen_count < most_seen) seen[seen_in][seen_count++] = {surface, distance_sqr};
}
void xr_stream_frame(const float* camera, float pixels) {
    if (xr_stream_look && seen_count && !pthread_mutex_trylock(&lock)) {  // never wait: the next frame will do
        seen_in ^= 1;
        handed_count = seen_count, handed_level = level_number;
        memcpy(handed_camera, camera, sizeof handed_camera);
        handed_pixels = pixels;
        handed = true;
        ask = false;
        pthread_mutex_unlock(&lock);
        rouse();
    }
    seen_count = 0;
    xr_stream_look = ask;                                         // from the beginning of a frame, so that nothing is missing
}

void xr_stream_switch() {
    if (rows.empty()) return;
    ++frames;
    if (pthread_mutex_trylock(&lock)) return;                     // the next frame will do
    for (int i : ready) {
        entry& e = entries[i];
        const xr_stream_row& r = rows[i];
        const u32 l = e.most - e.next;
        const u8* data = e.next ? chunks[e.next_room.chunk] + e.next_room.at : 0;
        const u32 w = std::max(r.w >> l, 1), h = std::max(r.h >> l, 1);
#ifdef __vita__
        const int before = vglTextureLevels(e.texture->gl_name, data, w, h, e.next ? r.levels - l : e.base_levels);
        const bool good = before > 0;
        if (good && !e.have) e.base_levels = before;
#else
        const bool good = true;
        if (!data) data = chunks[e.room.chunk] + e.room.at + size_of(r, e.have, e.most) - size_of(r, 0, e.most);  // the end of what it has
        xr_stream_upload(e.texture->gl_name, data, w, h, r.block, r.levels - l, false);
#endif
        if (!good) {                                              // not laid out as expected: it stays as it is
            leave(e.next_room);
            e.most = e.have;
        } else {
            if (e.next > e.have || e.next_room.chunk != e.room.chunk) leave(e.room);
            else { place p = e.room; if (e.next) p.size = e.next_room.at - p.at; leave(p); }
            e.room = e.next_room, e.have = e.next;
        }
        e.next = -1, e.next_room = {-1, 0, 0}, e.arrived = false;
        e.wanted_at = now_ms();
    }
    ready.clear();
    fit_pool();
    pthread_mutex_unlock(&lock);
}
// GL's thread, while a level loads: no frames pass that could empty a chunk, but most of them are empty then
void xr_stream_fit() {
    if (rows.empty()) return;
    guard g;
    const u32 before = live_chunks();
    for (size_t c = 0; c < chunks.size() && live_chunks() > fewest_chunks && gl_free() < loading_free; ++c) if (chunks[c] && int(c) != closing) drop_chunk(int(c));
    if (const u32 now = live_chunks(); now != before) Msg("* [stream] %u instead of %u MB for the larger versions of textures, %u KB free", now, before, gl_free() >> 10);
}

void xr_stream_show(char* text, size_t size, bool news) {
    text[0] = 0;
    if (rows.empty()) return;
    guard g;
    if (news && !loads && !drops && !no_room) return;
    int count[3] = {}, waiting = 0;
    u32 used = 0;
    for (const entry& e : entries) if (e.texture) { ++count[e.have]; used += e.room.chunk >= 0 ? e.room.size : 0; waiting += e.wanted > e.have; }
    snprintf(text, size, "* [stream] textures with 128 texels %d, 256 %d, 512 %d, waiting %d; %.1f of %u MB; loaded %u, %.1f MB, longest %u ms; taken away %u, no room %u",
             count[0], count[1], count[2], waiting, used / 1048576.f, live_chunks(), loads, load_kb / 1024.f, longest_ms, drops, no_room);
    loads = load_kb = longest_ms = drops = no_room = 0;
}
// For tests ("streams"): the larger versions in use, where they are and what is in them, compared with the file.
void xr_stream_verify() {
    if (rows.empty()) return;
    guard g;
    u32 bad = 0, all = 0, small = 0, small_bad = 0;
    std::vector<u8> right;
    const HANDLE own = CreateFile(file_name, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);  // the streaming thread moves its own
    if (own == INVALID_HANDLE_VALUE) return Msg("! [stream] cannot open %s", file_name);
    for (size_t i = 0; i < entries.size(); ++i) {
        const entry& e = entries[i];
        if (!e.texture) continue;
        const xr_stream_row& r = rows[i];
#ifdef __vita__
        // Its own 128 texels
        const u8* mine = (const u8*)vglTextureOwn(e.texture->gl_name);
        const u32 n = xr_stream_level(std::max(r.w >> e.most, 1), std::max(r.h >> e.most, 1), r.block);  // the largest of them
        right.resize(n);
        DWORD read = 0;
        if (SetFilePointer(own, r.at + r.size - size_of(r, 0, e.most), 0, FILE_BEGIN) == INVALID_SET_FILE_POINTER || !ReadFile(own, &right[0], n, &read, 0)) { Msg("! [stream] cannot read"); break; }
        u32 off = 0, none = 0;
        for (u32 k = 0; mine && k < n; ++k) off += mine[k] != right[k], none += !mine[k];
        ++small;
        if (!mine || off) ++small_bad, Msg("! [stream] gl %u, %ux%u, block %u, its 128 texels at %p: %u of %u differ, %u are 0", e.texture->gl_name, r.w, r.h, r.block, mine, off, n, none);
#endif
        if (!e.have) continue;
        const u32 size = size_of(r, e.have, e.most), from = r.at + r.size - size;
        const u8* data = chunks[e.room.chunk] + e.room.at;
        right.resize(size);
        DWORD got = 0;
        if (SetFilePointer(own, from, 0, FILE_BEGIN) != from || !ReadFile(own, &right[0], size, &got, 0)) { Msg("! [stream] cannot read"); break; }
        u32 other = 0, zero = 0, wrong_zero = 0;
        for (u32 k = 0; k < size; ++k) other += data[k] != right[k], zero += !right[k], wrong_zero += !data[k] && right[k];
        ++all, bad += other != 0;
        Msg("%s [stream] gl %u, %ux%u, block %u, version %d of %d, %u levels, chunk %d at %u = %p, %u bytes: %u differ, %u of them 0; %u are 0 in the file", other ? "!" : "*",
            e.texture->gl_name, r.w, r.h, r.block, e.have, e.most, r.levels, e.room.chunk, e.room.at, data, size, other, wrong_zero, zero);
    }
    CloseHandle(own);
    Msg("* [stream] %u of %u larger versions differ from the file, %u of %u small ones", bad, all, small_bad, small);
}
void xr_stream_list(void (*say)(unsigned, int, int)) {
    if (rows.empty()) return;
    guard g;
    for (const entry& e : entries) if (e.texture) say(e.texture->gl_name, e.have, e.most);
}
