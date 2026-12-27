// The console's H.264 decoder. On the PC: pictures of one grey each, so that the player can be tried.
#include <cstdlib>
#include <cstring>
#include "xr_draw_core.h"
#include "xr_film_file.h"
void __cdecl Msg(const char* format, ...);

void* xr_film_open(unsigned w, unsigned h, unsigned largest);
bool xr_film_decode(void* d, const void* frame, unsigned size);
const unsigned char* xr_film_picture(void* d);
void xr_film_close(void* d);
bool xr_film_busy();

#ifdef __vita__
#include <malloc.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/sysmodule.h>
#include <psp2/videodec.h>
#include <vitaGL.h>

namespace {
struct film {
    SceAvcdecCtrl control;
    void *memory, *room;            // for the decoder, as vitaGL gave it, and the compressed frame
    // The GPU draws straight from the decoder's pictures: the CPU reads this memory far too slowly to copy them (75 ms for 512x288, 230 for
    // 960x544, 2026-12-26). It may still be drawing the last two, so there are three; two will do if there is no room.
    void* rooms[3];
    unsigned char* pictures[3];
    int count, back, newest;        // the one decoded into, the last one that is whole
    unsigned char* es;              // the compressed frame, where the hardware can read it
    unsigned w, h, largest;
    bool made;
    unsigned frames, most, shown, wait;  // wait: the longest between two pictures handed over
    unsigned long long shown_at;
    unsigned long long us;
};
bool in_use, library;
unsigned most_w, most_h;
void* contiguous(unsigned size) {   // the hardware needs physically contiguous memory
    void* p = 0;
    xr_on_gl([&] { p = vglAlloc(size, VGL_MEM_PHYCONT); if (!p) p = vglAlloc(size, VGL_MEM_VRAM); });
    return p;
}
template <class T> T* aligned(void* p, unsigned to) { return (T*)(((uintptr_t)p + to - 1) & ~uintptr_t(to - 1)); }
}

bool xr_film_busy() { return in_use; }
// The library wants physically contiguous memory of its own, and vitaGL takes all there is: so this comes before vitaGL, and stays
void xr_film_reserve(const char* archive) {
    static char start[4096];  // its first film is in there
    const SceUID f = sceIoOpen(archive, SCE_O_RDONLY, 0);
    const int n = f < 0 ? 0 : sceIoRead(f, start, sizeof start);
    if (f >= 0) sceIoClose(f);
    int at = 0;
    while (at + int(sizeof(xr_film_head)) <= n && memcmp(start + at, "XFM1", 4)) ++at;
    if (at + int(sizeof(xr_film_head)) > n) return;
    xr_film_head head;
    memcpy(&head, start + at, sizeof head);
    const bool large = head.w > XR_FILM_W || head.h > XR_FILM_H;
    most_w = large ? XR_FILM_LARGE_W : XR_FILM_W, most_h = large ? XR_FILM_LARGE_H : XR_FILM_H;
    SceKernelFreeMemorySizeInfo a, b;
    a.size = b.size = sizeof a;
    sceKernelGetFreeMemorySize(&a);
    const int loaded = sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC);
    SceVideodecQueryInitInfoHwAvcdec init = {sizeof init, most_w, most_h, 1, 1};
    const int e = sceVideodecInitLibrary(SCE_VIDEODEC_TYPE_HW_AVCDEC, &init);
    library = e >= 0;
    sceKernelGetFreeMemorySize(&b);
    Msg("* [film] the decoder's library: %08x (module %08x), takes %d KB of the contiguous memory, %d KB of the main and %d KB of the video memory", e, loaded,
        (a.size_phycont - b.size_phycont) / 1024, (a.size_user - b.size_user) / 1024, (a.size_cdram - b.size_cdram) / 1024);
}
void xr_film_close(void* d) {
    film* f = (film*)d;
    if (f->made) sceAvcdecDeleteDecoder(&f->control);
    xr_on_gl([&] { glFinish(); if (f->memory) vglFree(f->memory); if (f->room) vglFree(f->room); for (void* r : f->rooms) if (r) vglFree(r); });
    if (f->frames) Msg("* [film] %u frames decoded, %.1f ms each, %.1f at most; %u shown, at most %.0f ms apart", f->frames, f->us / 1000.f / f->frames, f->most / 1000.f, f->shown, f->wait / 1000.f);
    delete f;
    in_use = false;
}
void* xr_film_open(unsigned w, unsigned h, unsigned largest) {
    if (in_use || !library || w > most_w || h > most_h) return 0;
    in_use = true;
    film* f = new film();
    f->w = w, f->h = h, f->largest = largest;
    SceAvcdecQueryDecoderInfo query = {w, h, 1};
    SceAvcdecDecoderInfo info = {};
    const char* at = "the size";
    int e = sceAvcdecQueryDecoderMemSize(SCE_VIDEODEC_TYPE_HW_AVCDEC, &query, &info);
    if (e >= 0) {
        const unsigned MB = 1 << 20;
        f->control.frameBuf.size = info.frameMemSize;
        f->memory = contiguous(info.frameMemSize + MB);
        f->room = contiguous(largest + 512);
        for (void*& r : f->rooms) if ((r = contiguous(w * h * 4 + 256))) f->pictures[f->count++] = aligned<unsigned char>(r, 256);
        Msg("* [film] the decoder takes %u KB", info.frameMemSize >> 10);
        at = "memory", e = -1;
        if (f->memory && f->room && f->count > 1) {
            f->control.frameBuf.pBuf = aligned<void>(f->memory, MB);
            f->es = aligned<unsigned char>(f->room, 256);
            at = "the decoder";
            e = sceAvcdecCreateDecoder(SCE_VIDEODEC_TYPE_HW_AVCDEC, &f->control, &query);
            f->made = e >= 0;
        }
    }
    if (e >= 0) return f;
    Msg("! [film] no film: %s, %08x", at, e);
    xr_film_close(f);
    return 0;
}
bool xr_film_decode(void* d, const void* frame, unsigned size) {
    film* f = (film*)d;
    const unsigned long long t = sceKernelGetProcessTimeWide();
    memcpy(f->es, frame, size);
    SceAvcdecAu au;
    memset(&au, 0xff, sizeof au);
    au.es.pBuf = f->es, au.es.size = size;
    SceAvcdecPicture picture = {};
    picture.size = sizeof picture;
    picture.frame.pixelType = SCE_AVCDEC_PIXELFORMAT_RGBA8888;
    picture.frame.framePitch = f->w, picture.frame.frameWidth = f->w, picture.frame.frameHeight = f->h;
    picture.frame.opt.rgba.alpha = 255;
    picture.frame.pPicture[0] = f->pictures[f->back];
    SceAvcdecPicture* list = &picture;
    SceAvcdecArrayPicture all = {0, 1, &list};
    const int e = sceAvcdecDecode(&f->control, &au, &all);
    static int told;
    if (e < 0 && told++ < 5) Msg("! [film] frame %u: %08x", f->frames, e);
    const unsigned us = unsigned(sceKernelGetProcessTimeWide() - t);
    f->us += us, f->frames++;
    if (us > f->most) f->most = us;
    if (e < 0 || !all.numOfOutput) return false;
    f->newest = f->back;
    return true;
}
const unsigned char* xr_film_picture(void* d) {
    film* f = (film*)d;
    const unsigned long long t = sceKernelGetProcessTimeWide();
    if (f->shown++ && t - f->shown_at > f->wait) f->wait = unsigned(t - f->shown_at);
    f->shown_at = t;
    f->back = (f->newest + 1) % f->count;
    return f->pictures[f->newest];
}
#else
namespace {
struct film { unsigned size, frames; unsigned char* picture; };
}
bool xr_film_busy() { return false; }
void* xr_film_open(unsigned w, unsigned h, unsigned) { return new film{w * h * 4, 0, (unsigned char*)calloc(w * h, 4)}; }
bool xr_film_decode(void* d, const void*, unsigned) {
    film* f = (film*)d;
    memset(f->picture, f->frames++ & 255, f->size);
    for (unsigned i = 3; i < f->size; i += 4) f->picture[i] = 255;
    return true;
}
const unsigned char* xr_film_picture(void* d) { return ((film*)d)->picture; }
void xr_film_close(void* d) { film* f = (film*)d; Msg("* [film] %u frames decoded", f->frames); free(f->picture); delete f; }
#endif
