// The Direct3D 9 device on OpenGL: desktop GL for the PC test, vitaGL on the console.
// Shaders come translated (tools/make_shaders.py) in a form that is both GLSL and Cg; what Direct3D does
// outside of shaders (alpha test, fog, fixed-function stages) is added to their text here.
#include <malloc.h>
#include "gl_port.h"
#include "xr_draw_core.h"
#include "xr_stream.h"
#include "xr_stream_file.h"
#ifdef __vita__
#include <psp2/gxm.h>
#include <psp2/io/stat.h>
#endif
#include <d3dx9.h>

#include <math.h>
#include <stdio.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <string>
#include <vector>

unsigned long long xr_slow_now();  // engine/xrCore/xr_slow.h
void xr_slow_since(const char* what, const char* name, unsigned long long began);
bool xr_gl_on;
unsigned xr_gl_screen;
bool xr_gl_log;  // set by tests/gl_pc.cpp and app/game_main.cpp
bool xr_gl_small;  // see app/game_main.cpp
int xr_draw_times;
bool xr_wide;  // counts the vertices of large buffers with 32 bits, for comparing
int xr_draw_mode;  // 0: a draw call sets only what has changed, 1: everything, 2: everything, and checks that the rest was unchanged, 3: for Vita3K
unsigned long long xr_gl_skip;  // leaves out what this pixel shader draws, or what has this first texture; for tests
#ifndef __vita__
unsigned xr_gl_texture_bytes, xr_gl_buffer_bytes;  // all so far
#endif
void __cdecl Msg(const char* format, ...);
extern const char* xr_shader_folder;
IDirect3DSurface9* xr_plain_surface(UINT w, UINT h, D3DFORMAT f, DWORD usage);
bool xr_d3d_blocks(D3DFORMAT f);
UINT xr_d3d_bits(D3DFORMAT f);

#ifdef __vita__
// Added to vitaGL by third_party/vitaGL-again.c: like the last glDrawElementsBaseVertex, but for another part of the buffers.
extern "C" GLboolean vglDrawElementsAgain(GLsizei count, const GLvoid* indices, GLint base, GLboolean textures, GLuint shift, GLboolean moved);
extern "C" void vglDrawElementsShifted(GLsizei count, const GLvoid* indices, GLint base, GLuint shift);
extern "C" GLboolean vgl_wide_vertices;  // more than 16 bits can count
#endif
namespace {
typedef unsigned long long u64_t;
const UINT TEXTURES = 8, VCONST = 256, PCONST = 32;
const u64_t SEED = 14695981039346656037ull;
u64_t hash(u64_t h, u64_t v) { return (h ^ v) * 1099511628211ull; }
void once(const char* what, DWORD detail) {  // something that is not done: say so one time
    static std::map<std::string, int> said;
    char line[200];
    snprintf(line, sizeof line, "! [gl] not supported: %s %u", what, unsigned(detail));
    if (!said[line]++) Msg("%s", line);
}
#ifdef __vita__
const GLenum VERTEX = GL_CG_VERTEX_SHADER_EXT, PIXEL = GL_CG_FRAGMENT_SHADER_EXT;
#else
const GLenum VERTEX = GL_VERTEX_SHADER, PIXEL = GL_FRAGMENT_SHADER;
#endif
}

// --- Translated shaders
struct xr_d3d_shader {
    struct input { std::string usage; int reg; };
    u64_t key;
    std::vector<input> inputs;       // vertex shaders
    DWORD texcoords, colors;         // written by a vertex shader or read by a pixel shader, as bits
    bool fog;
    std::string samplers[16], body;
    int constants;
    bool ground;                     // see xr_ground_near
};
static bool ground_shader(const xr_d3d_shader& s);
static xr_d3d_shader* parse_shader(const DWORD* code) {
    if (code[0] != MAKEFOURCC('X', 'R', 'S', 'H')) return 0;  // has no translation
    xr_d3d_shader* s = new xr_d3d_shader;
    s->texcoords = s->colors = 0;
    s->fog = false;
    s->constants = 0;
    const char* p = (const char*)(code + 2) + code[1];
    s->key = SEED;
    for (const char* c = p; *c; ++c) s->key = hash(s->key, (unsigned char)*c);
    while (*p) {
        const char* eol = strchr(p, '\n');
        const std::string line(p, eol);
        p = eol + 1;
        char a[32], b[32];
        int n;
        if (line == "body") break;
        if (sscanf(line.c_str(), "sampler %d %31s", &n, a) == 2) s->samplers[n] = a;
        else if (sscanf(line.c_str(), "constants %d", &n) == 1) s->constants = n;
        else if (sscanf(line.c_str(), "in %31s %31s", a, b) == 2) {
            const xr_d3d_shader::input i = {a, atoi(b + 1)};
            s->inputs.push_back(i);
        } else if (sscanf(line.c_str(), "in t%d", &n) == 1 || sscanf(line.c_str(), "out oT%d", &n) == 1) s->texcoords |= 1 << n;
        else if (sscanf(line.c_str(), "in v%d", &n) == 1 || sscanf(line.c_str(), "out oD%d", &n) == 1) s->colors |= 1 << n;
        else if (line == "out oFog") s->fog = true;
    }
    s->body = p;
    s->ground = ground_shader(*s);
    return s;
}
HRESULT IDirect3DDevice9::CreateVertexShader(const DWORD* code, IDirect3DVertexShader9** out) {
    *out = new IDirect3DVertexShader9;
    (*out)->code = parse_shader(code);
    return S_OK;
}
HRESULT IDirect3DDevice9::CreatePixelShader(const DWORD* code, IDirect3DPixelShader9** out) {
    *out = new IDirect3DPixelShader9;
    (*out)->code = parse_shader(code);
    return S_OK;
}
HRESULT IDirect3DVertexShader9::GetFunction(void*, UINT* size) { *size = 0; return S_OK; }
HRESULT IDirect3DPixelShader9::GetFunction(void*, UINT* size) { *size = 0; return S_OK; }

// --- The device's states
struct xr_d3d_states {
    DWORD render[256], stage[TEXTURES][32], sampler[TEXTURES][12];
    D3DMATRIX world, view, projection;
    RECT scissor;
    IDirect3DBaseTexture9* texture[TEXTURES];
    IDirect3DVertexShader9* vs;
    IDirect3DPixelShader9* ps;
    IDirect3DVertexDeclaration9* declaration;
    IDirect3DVertexBuffer9* vertices;
    UINT vertices_at, stride;
    IDirect3DIndexBuffer9* indices;
    GLuint vertices_name, indices_name;  // dynamic buffers have several
    IDirect3DSurface9 *target, *depth;
    D3DVIEWPORT9 viewport;
    float vconst[VCONST][4], pconst[PCONST][4];
    UINT vversion, pversion;
};

namespace {
struct program {
    struct attribute { GLint location; int element; };
    GLuint name;
    GLint vc, pc, fix, area, ff, fog_color, alpha_ref, factor, shift;
    int vcount, pcount;
    UINT vversion, pversion;
    float have_fix[4], have_area[4], have_fog[4], have_factor[4], have_shift[4], have_ref;  // what these were set to
    std::vector<attribute> attributes;
};
std::map<u64_t, program*> programs;
std::map<u64_t, GLuint> gl_shaders;  // by the text of the game's shader and what was added to it, so they outlive its objects
program* current;

// What GL is set to. ~0 means unknown.
struct {
    DWORD frame, vx, vy, vw, vh, z0, z1, depth_test, depth_write, depth_func, cull, front, blend, src, dst, op, color, bias, slope, scissor,
        stencil, unit, attributes;
    RECT scissor_rect;
    DWORD stencil_func[3], stencil_op[3], stencil_write;
    GLuint bound[TEXTURES], array, element;
} gl;
// What may differ from the last draw. The game's side (the setters below) and GL's side (whatever calls GL) both mark it.
enum { PROGRAM = 1, STATES = 2, TEXTURED = 4, MATRICES = 8 };
unsigned changed = ~0u;
unsigned gl_changes;  // counts what was set in GL, but for textures, buffers and constants
struct { program* p; UINT stride; const BYTE* base; GLuint name; } pointers;  // the vertex attributes GL has
struct { program* p; unsigned gl_changes; UINT end; INT base; UINT window; bool textures, vertices, constants; } last;  // the last draw, if it was an indexed one
void forget() {
    memset(&gl, 0xff, sizeof gl);
    gl.attributes = 0;
    current = 0;
    changed = ~0u;
    ++gl_changes;
    pointers.p = 0;
}
void touch() {
    changed |= STATES;
    ++gl_changes;
}
template <class T> void put(T& have, T want, unsigned what) {
    if (have == want) return;
    have = want;
    changed |= what;
}
bool set(DWORD& have, DWORD want) {
    if (have == want) return false;
    have = want;
    touch();
    return true;
}
void use_unit(UINT unit) {
    if (gl.unit == unit) return;
    gl.unit = unit;
    glActiveTexture(GL_TEXTURE0 + unit);
}
void enable(GLenum what, DWORD& have, bool on) {
    if (!set(have, on)) return;
    if (on) glEnable(what); else glDisable(what);
}
void bind_buffer(GLenum target, GLuint name) {
    GLuint& have = target == GL_ARRAY_BUFFER ? gl.array : gl.element;
    if (have == name) return;
    have = name;
    glBindBuffer(target, name);
}
void bind_texture(UINT unit, GLenum target, GLuint name) {
    if (gl.bound[unit] == name) return;
    use_unit(unit);
    changed |= TEXTURED;
    gl.bound[unit] = name;
    glBindTexture(target, name);
}
GLenum texture_target(IDirect3DBaseTexture9* t) { return t->GetType() == D3DRTYPE_CUBETEXTURE ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D; }
unsigned frame_number = 1;
std::map<GLuint, GLuint> depth_of;  // framebuffer, its depth
}

#ifdef __vita__
// The targets that share a depth surface other than the scene's also share vitaGL's depth buffer for it (see vgl_share_depth): the
// first framebuffer to draw with the surface owns the buffer, and the others use it.
extern "C" int vgl_share_depth(GLuint to, GLuint from);
extern "C" void vgl_unshare_depth(GLuint to);
static std::map<IDirect3DSurface9*, GLuint> depth_owner;
static std::map<GLuint, IDirect3DSurface9*> depth_sharer;  // a framebuffer using its owner's depth buffer, and the surface
static void share_depth(GLuint name, IDirect3DSurface9* depth) {
    // For tests: no_share.txt in the data folder turns this off
    static const bool off = [] {
        SceIoStat st;
        const bool o = sceIoGetstat(xr_path("no_share.txt"), &st) >= 0;
        Msg("* [gl] targets %s depth buffers", o ? "do not share" : "share");
        return o;
    }();
    if (off || !depth || depth_sharer.count(name)) return;
    GLuint& owner = depth_owner[depth];
    if (!owner) owner = name;
    else if (owner != name && vgl_share_depth(name, owner)) depth_sharer[name] = depth;
}
// Before what would free the framebuffer's depth buffer: deleting it, or attaching other depth
static void forget_depth(GLuint name) {
    auto s = depth_sharer.find(name);
    if (s != depth_sharer.end()) {
        vgl_unshare_depth(name);
        depth_sharer.erase(s);
        return;
    }
    for (auto o = depth_owner.begin(); o != depth_owner.end(); ++o) {
        if (o->second != name) continue;
        for (auto i = depth_sharer.begin(); i != depth_sharer.end();)
            if (i->second == o->first) {
                vgl_unshare_depth(i->first);
                i = depth_sharer.erase(i);
            } else ++i;
        depth_owner.erase(o);
        return;
    }
}
#endif
// --- Textures
// Direct3D keeps a texture as long as it is set. Here it goes, so it has to leave its places: the main menu's effect stayed set after a last frame
// without the arrow (D-pad), and loading a game, which makes the targets anew, crashed on it (2026-12-25)
static void xr_unset(const IDirect3DBaseTexture9* t);
IDirect3DBaseTexture9::~IDirect3DBaseTexture9() {
    xr_stream_gone(this);
    xr_unset(this);
    changed = ~0u;  // another may get the same address
    ++gl_changes;
    if (gl_frame) {
        depth_of.erase(gl_frame);
#ifdef __vita__
        forget_depth(gl_frame);
#endif
        glDeleteFramebuffers(1, &gl_frame);
        gl.frame = ~0u;
    }
    if (!gl_name) return;
    glDeleteTextures(1, &gl_name);
    for (GLuint& b : gl.bound) if (b == gl_name) b = ~0u;
}
void xr_gl_delete_depth(IDirect3DSurface9* s) { if (s->gl_depth) glDeleteRenderbuffers(1, &s->gl_depth); }

#ifdef __vita__
// Says how full the GPU's memory is each time another 6 MB of it are gone.
static unsigned largest_free(vglMemType type) {
    for (unsigned size = 64 << 20; size > 4096; size -= size / 8)
        if (void* p = vglAlloc(size, type)) { vglFree(p); return size; }
    return 0;
}
extern "C" void drain_garbage_collector(void);  // vitaGL: frees what waits for later frames; the GPU must be idle
static unsigned upload_copies;                  // bytes since then
static void watch_memory() {
    static unsigned said = ~0u;
    const unsigned left = vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT) + vglMemFree(VGL_MEM_VRAM);
    if (left + (6 << 20) > said) return;
    said = left;
    const float MB = 1 << 20;
    Msg("* [gl] free: main %.1f MB, largest piece %.1f; contiguous %.1f MB; video %.1f MB, largest piece %.1f", vglMemFree(VGL_MEM_RAM) / MB, largest_free(VGL_MEM_RAM) / MB,
        vglMemFree(VGL_MEM_PHYCONT) / MB,
        vglMemFree(VGL_MEM_VRAM) / MB, largest_free(VGL_MEM_VRAM) / MB);
}
#endif
#ifdef __vita__
// The GPU's own memory is full once the level has loaded, and some textures only load later: the pause menu's 1024 x 1024 background
// found no free piece of 1 MB. vitaGL may also put textures in the program's heap, which the GPU can read too; that is only allowed
// for a texture that would otherwise have no memory, so the heap does not fill up with textures while the level loads.
// A piece kept for vitaGL's copy of a large texture: without one it writes to address 0. While a level loads there are some of 4 MB, later
// only of 1 (the maps in the PDA).
static void* copy_room;
static unsigned COPY_ROOM;  // 0 before the first level
static void take_copy_room() {
    if (!copy_room) copy_room = vglAlloc(COPY_ROOM, VGL_MEM_PHYCONT);
    if (!copy_room) copy_room = vglAlloc(COPY_ROOM, VGL_MEM_RAM);
}
static void free_copy_room() {
    if (copy_room) vglFree(copy_room);
    copy_room = 0;
}
// Room for the depth and stencil buffers of the targets as large as the screen. vitaGL only makes them in the first frame after loading, and by
// then textures had taken everything: it said so in its log and went on without. Taken before a level loads; each target's first use frees one.
static void* depth_room[2];
static const unsigned DEPTH_ROOM = 960 * 544 * 5 + 8192;
static void take_depth_room() {
    for (void*& room : depth_room)
        for (vglMemType type : {VGL_MEM_VRAM, VGL_MEM_RAM, VGL_MEM_PHYCONT})
            if (!room) room = vglAlloc(DEPTH_ROOM, type);
}
static void free_depth_room() {
    for (void*& room : depth_room)
        if (room) {
            vglFree(room);
            room = 0;
            return;
        }
}
static bool gl_has(unsigned bytes) {
    for (vglMemType type : {VGL_MEM_VRAM, VGL_MEM_RAM, VGL_MEM_PHYCONT})
        if (void* p = vglAlloc(bytes + 4096, type)) { vglFree(p); return true; }
    return false;
}
// As vitaGL will ask: in its own pools, or in the program's heap
static bool any_room(unsigned bytes) {
    if (gl_has(bytes)) return true;
    void* p = memalign(16, bytes + 4096);
    free(p);
    return p != 0;
}
int xr_gl_refuse;  // for tests: "norooms N" in now.txt: as if the next N textures had no room for their smaller levels
static bool short_of_memory() { return vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT) + vglMemFree(VGL_MEM_VRAM) < (10u << 20); }
struct large_upload {  // around the upload of a texture
    const bool on, heap;  // heap: vitaGL may use the program's heap for this one, and for its copy
    explicit large_upload(unsigned bytes)
        : on(COPY_ROOM && (bytes >= (512 << 10) || (bytes >= (32 << 10) && short_of_memory()))), heap(on && (!gl_has(bytes) || !copy_room)) {
        if (!on) return;
        free_copy_room();
        if (heap) vglUseExtraMem(GL_TRUE);
    }
    ~large_upload() {
        if (!on) return;
        if (heap) vglUseExtraMem(GL_FALSE);
        sceGxmTransferFinish();
        glFinish();
        drain_garbage_collector();
        take_copy_room();
    }
};
static void heap_texture(unsigned name, UINT w, UINT h, D3DFORMAT format, const void* got) {
    Msg("%s [gl] texture %u, %ux%u format %u: no GPU memory, %s", got ? "*" : "!", name, w, h, format, got ? "in the heap instead" : "nor in the heap");
}
#endif
void xr_gl_upload(IDirect3DBaseTexture9* t, GLenum face, UINT level, D3DFORMAT format, UINT w, UINT h, const void* data) {
    if (!xr_gl_on) return;
    static bool amid;  // the drawing thread's: this upload has gone before the orders, so a picture may be half drawn
    if (!xr_draw_here()) {
        if (xr_draw_express) {
            // What waits for the GPU and clears up (below, and large_upload) must not happen in the middle of a picture: only what needs neither goes first
            bool done = false;
            xr_on_gl([&] {
#ifdef __vita__
                const unsigned all = (xr_d3d_blocks(format) ? (w + 3) / 4 * ((h + 3) / 4) * xr_d3d_bits(format) * 2 : w * h * 4) << 2 * level;
                if (all >= (256 << 10) || short_of_memory()) return;
#endif
                amid = true;
                xr_gl_upload(t, face, level, format, w, h, data);
                amid = false;
                done = true;
            });
            if (done) return;
            xr_draw_express = false;
            xr_on_gl([&] { xr_gl_upload(t, face, level, format, w, h, data); });
            xr_draw_express = true;
            return;
        }
        return xr_on_gl([&] { xr_gl_upload(t, face, level, format, w, h, data); });
    }
    const GLenum target = face == GL_TEXTURE_2D ? GL_TEXTURE_2D : GL_TEXTURE_CUBE_MAP;
#ifdef __vita__
    if (level && target == GL_TEXTURE_CUBE_MAP) return;  // vitaGL has no smaller levels for these
    if (level && xr_d3d_blocks(format) && (w < 4 || h < 4)) return;  // it copies no part of a block
    // vitaGL fills textures with the GPU in the background. Adding a level can move a texture and free its old
    // memory, and many uploads reuse the buffer they are copied from, so the last copy has to be over.
    sceGxmTransferFinish();
    // It also keeps the copy it made of each level until some frames later, and no frames pass while a level loads.
    const unsigned bytes = xr_d3d_blocks(format) ? (w + 3) / 4 * ((h + 3) / 4) * xr_d3d_bits(format) * 2 : w * h * 4;
    if (!amid && upload_copies + bytes > (2 << 20) && upload_copies) {
        glFinish();
        drain_garbage_collector();
        upload_copies = 0;
    }
    upload_copies += bytes;
    if (!level) watch_memory();
#endif
    changed |= TEXTURED;
    if (!t->gl_name) glGenTextures(1, &t->gl_name);
    static const bool list = getenv("XR_BUFFERS");
    if (!level && list && (face == GL_TEXTURE_2D || face == GL_TEXTURE_CUBE_MAP_POSITIVE_X))
        Msg("[new] %u: %ux%u format %u, %u levels%s%s", t->gl_name, w, h, format, t->levels, data ? "" : ", target", face == GL_TEXTURE_2D ? "" : ", cube");
    use_unit(0);
    bind_texture(0, target, t->gl_name);
#ifndef __vita__
    glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, t->levels - 1);
    if (!level) xr_gl_texture_bytes += (xr_d3d_blocks(format) ? (w + 3) / 4 * ((h + 3) / 4) * xr_d3d_bits(format) * 2 : w * h * xr_d3d_bits(format) / 8) * (t->levels > 1 ? 4 : 3) / 3;
#endif
#ifdef __vita__
    // For a level smaller than those it has, vitaGL makes room for all up to that one and moves the texture there. The smallest is sent second
    // (d3d9_objects.cpp), so that is 1.4 MB for a level of 16 bytes. Without that room it copies to address 0 and forgets the image: on 2026-12-23
    // the Army Warehouses ended with a crash of the GPU. The texture stays without its smaller levels then.
    if (!level) t->gl_top = 0;
    unsigned whole = bytes;
    if (level && target == GL_TEXTURE_2D) {
        if (t->gl_top < 0 || !vglGetTexDataPointer(target)) return;
        if (int(level) > t->gl_top) {
            whole = 0;
            for (UINT k = 0; k <= level; ++k)
                whole += xr_d3d_blocks(format) ? ((w << k) + 3) / 4 * (((h << k) + 3) / 4) * xr_d3d_bits(format) * 2 : (w << k) * (h << k) * 4;
            whole += 4096;
        }
    }
    large_upload large(data ? whole : 0);
    if (level && target == GL_TEXTURE_2D && int(level) > t->gl_top) {
        if ((short_of_memory() && !any_room(whole)) || (xr_gl_refuse > 0 && xr_gl_refuse--)) {
            Msg("! [gl] texture %u, %ux%u: no room for its smaller levels (%u KB)", t->gl_name, w << level, h << level, whole / 1024);
            t->gl_top = -1;
            return;
        }
        t->gl_top = level;
    }
    if (large.heap && !level) Msg("* [gl] texture %u, %ux%u format %u: may go to the heap, the GPU's memory is full", t->gl_name, w, h, format);
#endif
    if (xr_d3d_blocks(format)) {
        const GLenum f = format == D3DFMT_DXT1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
                       : format == D3DFMT_DXT2 || format == D3DFMT_DXT3 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
        glCompressedTexImage2D(face, level, f, w, h, 0, (w + 3) / 4 * ((h + 3) / 4) * xr_d3d_bits(format) * 2, data);
#ifdef __vita__
        if (!level && target == GL_TEXTURE_2D && !vglGetTexDataPointer(target)) {
            vglUseExtraMem(GL_TRUE);  // see the note below
            glCompressedTexImage2D(face, level, f, w, h, 0, (w + 3) / 4 * ((h + 3) / 4) * xr_d3d_bits(format) * 2, data);
            vglUseExtraMem(GL_FALSE);
            heap_texture(t->gl_name, w, h, format, vglGetTexDataPointer(target));
        }
#endif
        return;
    }
#ifndef __vita__  // always 1 there
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
#endif
    if (format == D3DFMT_L8 || format == D3DFMT_A8 || format == D3DFMT_A8L8) {
        const GLenum f = format == D3DFMT_L8 ? GL_LUMINANCE : format == D3DFMT_A8 ? GL_ALPHA : GL_LUMINANCE_ALPHA;
        glTexImage2D(face, level, f, w, h, 0, f, GL_UNSIGNED_BYTE, data);
        return;
    }
    std::vector<BYTE> out;
    if (data) {
        const UINT n = w * h;
        const BYTE* p = (const BYTE*)data;
        out.resize(n * 4);
        BYTE* q = &out[0];
        for (UINT i = 0; i < n; ++i, q += 4) {
            UINT v = 0;
            if (xr_d3d_bits(format) == 16) v = p[i * 2] | p[i * 2 + 1] << 8;
            switch (format) {
            case D3DFMT_A8R8G8B8: case D3DFMT_X8R8G8B8:
                q[0] = p[i * 4 + 2]; q[1] = p[i * 4 + 1]; q[2] = p[i * 4]; q[3] = format == D3DFMT_X8R8G8B8 ? 255 : p[i * 4 + 3];
                break;
            case D3DFMT_A8B8G8R8: memcpy(q, p + i * 4, 4); break;
            case D3DFMT_R8G8B8: q[0] = p[i * 3 + 2]; q[1] = p[i * 3 + 1]; q[2] = p[i * 3]; q[3] = 255; break;
            case D3DFMT_R5G6B5:
                q[0] = BYTE((v >> 11) * 255 / 31); q[1] = BYTE((v >> 5 & 63) * 255 / 63); q[2] = BYTE((v & 31) * 255 / 31); q[3] = 255;
                break;
            case D3DFMT_A1R5G5B5: case D3DFMT_X1R5G5B5:
                q[0] = BYTE((v >> 10 & 31) * 255 / 31); q[1] = BYTE((v >> 5 & 31) * 255 / 31); q[2] = BYTE((v & 31) * 255 / 31);
                q[3] = format == D3DFMT_X1R5G5B5 || v >> 15 ? 255 : 0;
                break;
            case D3DFMT_A4R4G4B4:
                q[0] = BYTE((v >> 8 & 15) * 17); q[1] = BYTE((v >> 4 & 15) * 17); q[2] = BYTE((v & 15) * 17); q[3] = BYTE((v >> 12) * 17);
                break;
            default: once("texture format", format); return;
            }
        }
    }
    glTexImage2D(face, level, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, out.empty() ? 0 : &out[0]);
#ifdef __vita__
    if (!data && target == GL_TEXTURE_2D && !vglGetTexDataPointer(target)) Msg("! [gl] no memory for a target of %ux%u: what uses it looks wrong", w, h);
    else if (!level && target == GL_TEXTURE_2D && !vglGetTexDataPointer(target)) {
        vglUseExtraMem(GL_TRUE);
        glTexImage2D(face, level, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, out.empty() ? 0 : &out[0]);
        vglUseExtraMem(GL_FALSE);
        heap_texture(t->gl_name, w, h, format, vglGetTexDataPointer(target));
    }
#endif
}

#ifndef __vita__
// Texture streaming: the console's GPU gets a new address, here the levels are sent again, in GL's order
void xr_stream_upload(unsigned name, const BYTE* data, unsigned w, unsigned h, unsigned block, unsigned levels, bool) {
    use_unit(0);
    bind_texture(0, GL_TEXTURE_2D, name);
    GLint format = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &format);
    std::vector<BYTE> rows;
    for (unsigned l = 0; l < levels; ++l) {
        const unsigned x = std::max(w >> l, 1u), y = std::max(h >> l, 1u), bw = (x + 3) / 4, bh = (y + 3) / 4;
        rows.resize(bw * bh * block);
        for (unsigned j = 0; j < bh; ++j) for (unsigned i = 0; i < bw; ++i) memcpy(&rows[(j * bw + i) * block], data + xr_stream_place(i, j, bw, bh) * block, block);
        glCompressedTexImage2D(GL_TEXTURE_2D, l, format, x, y, 0, bw * bh * block, &rows[0]);
        data += bw * bh * block;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    changed |= TEXTURED;
}
#endif
// Films. The texture's own memory is only 16 x 16, for when there is no picture
void IDirect3DTexture9::show(const void* pixels) {
    if (!xr_gl_on) return;
    const D3DSURFACE_DESC& d = surfaces[0]->desc;
#ifdef __vita__
    xr_on_gl([&] {
        if (!gl_name) {
            if (!pixels) return;
            static const DWORD none[16 * 16] = {};
            xr_gl_upload(this, GL_TEXTURE_2D, 0, D3DFMT_A8B8G8R8, 16, 16, none);
        }
        use_unit(0);
        bind_texture(0, GL_TEXTURE_2D, gl_name);
        void* own = vglGetTexDataPointer(GL_TEXTURE_2D);
        if (!own) return;
        SceGxmTexture* t = vglGetGxmTexture(GL_TEXTURE_2D);
        sceGxmTextureSetWidth(t, pixels ? d.Width : 16);
        sceGxmTextureSetHeight(t, pixels ? d.Height : 16);
        sceGxmTextureSetData(t, pixels ? pixels : own);
        changed |= TEXTURED;
    });
#else
    if (pixels) xr_gl_upload(this, GL_TEXTURE_2D, 0, d.Format, d.Width, d.Height, pixels);
#endif
}
static void apply_sampler(UINT unit, IDirect3DBaseTexture9* t, const DWORD* want) {
    const GLenum target = texture_target(t);
    bind_texture(unit, target, t->gl_name);
    static const D3DSAMPLERSTATETYPE used[] = {D3DSAMP_ADDRESSU, D3DSAMP_ADDRESSV, D3DSAMP_MAGFILTER, D3DSAMP_MINFILTER, D3DSAMP_MIPFILTER,
                                               D3DSAMP_MIPMAPLODBIAS};
    DWORD own[D3DSAMP_MIPMAPLODBIAS + 1];
    if (t->pixels) {
        for (D3DSAMPLERSTATETYPE s : used) own[s] = want[s];
        own[D3DSAMP_MAGFILTER] = own[D3DSAMP_MINFILTER] = D3DTEXF_POINT;
        want = own;
    }
    bool same = true;
    for (int i = 0; i < 6; ++i) same &= t->sampler[i] == want[used[i]];
    if (same) return;
    for (int i = 0; i < 6; ++i) t->sampler[i] = want[used[i]];
    changed |= TEXTURED;
    use_unit(unit);
    auto wrap = [](DWORD a) { return a == D3DTADDRESS_WRAP ? GL_REPEAT : a == D3DTADDRESS_MIRROR ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE; };
    const bool linear = want[D3DSAMP_MINFILTER] > D3DTEXF_POINT;
    #ifdef __vita__
    const bool levels = target == GL_TEXTURE_2D && t->GetLevelCount() > 1;
#else
    const bool levels = t->GetLevelCount() > 1;
#endif
    const DWORD mip = levels ? want[D3DSAMP_MIPFILTER] : DWORD(D3DTEXF_NONE);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, wrap(want[D3DSAMP_ADDRESSU]));
    glTexParameteri(target, GL_TEXTURE_WRAP_T, wrap(want[D3DSAMP_ADDRESSV]));
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, want[D3DSAMP_MAGFILTER] > D3DTEXF_POINT ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, mip == D3DTEXF_NONE ? (linear ? GL_LINEAR : GL_NEAREST)
                    : mip == D3DTEXF_POINT ? (linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST)
                                           : (linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR));
    float bias;
    memcpy(&bias, &want[D3DSAMP_MIPMAPLODBIAS], 4);
#ifndef __vita__  // no such setting there
    glTexParameterf(target, GL_TEXTURE_LOD_BIAS, bias);
#endif
}

// --- Buffers
static unsigned game_frame = 1;  // the game's; the drawing counts its own, frame_number
static unsigned loaded_at;  // the frame in which the level's textures were there
// The level's textures are loaded
void xr_gl_loaded() {
#ifdef __vita__
    xr_on_gl([&] {
        glFinish();
        drain_garbage_collector();
        free_copy_room();
        COPY_ROOM = (1 << 20) + (64 << 10);
        take_copy_room();
    });
    loaded_at = game_frame;
#endif
}
#ifdef __vita__
extern "C" bool xr_not_heap(void* at);  // app/spare_memory.cpp
extern "C" void* xr_area_buffer(size_t size);
#endif
unsigned xr_gl_room() {  // bytes free for textures
#ifdef __vita__
    unsigned n = 0;
    xr_on_gl([&] { n = vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT) + vglMemFree(VGL_MEM_VRAM); });
    return n;
#else
    return 0x7fffffff;
#endif
}
// Textures made between the two calls go to main memory: nothing else is left. For pictures that stay (r_pin_ui): in video memory they pushed
// 17 MB of the level's textures out of it, and the same way through the Cordon ran at 39 instead of 49 fps (Vita, 2026-12-25)
void xr_gl_main_only(bool on) {
#ifdef __vita__
    xr_on_gl([&] {
        static std::vector<void*> held;
        if (on) for (unsigned size = 64 << 20; size >= (16 << 10); size /= 2) while (void* p = vglAlloc(size, VGL_MEM_VRAM)) held.push_back(p);
        else { for (void* p : held) vglFree(p); held.clear(); }
    });
#endif
}
void xr_gl_fit() { xr_on_gl([&] { xr_stream_fit(); }); }
// Before a level's: vitaGL frees what was deleted some frames later, and no frames pass while a level loads.
void xr_gl_drain() {
#ifdef __vita__
    xr_on_gl([&] {
        const unsigned before = vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT) + vglMemFree(VGL_MEM_VRAM);
        sceGxmTransferFinish();
        glFinish();
        for (int i = 0; i < 8; ++i) drain_garbage_collector();
        free_copy_room();
        COPY_ROOM = (4 << 20) + (256 << 10);
        take_copy_room();
        take_depth_room();
        Msg("* [gl] before the level: %u KB free, %u KB before that was cleared", (vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT) + vglMemFree(VGL_MEM_VRAM)) / 1024, before / 1024);
    });
#endif
}
#ifdef __vita__
static std::vector<xr_d3d_buffer*> guests;  // whose memory is the program's heap
// What the textures left free. The room kept for them (below) is the same for every level, but some need much less: in Pripyat 31 MB of GL's memory
// stayed empty, and the heap was so full that leaving the level failed. Its geometry moves back as far as 10 MB stay free.
static void guests_go_home() {
    if (!loaded_at || game_frame < loaded_at + 20) return;
    loaded_at = 0;
    if (guests.empty()) return;
    xr_on_gl([] {
        glFinish();
        drain_garbage_collector();
        std::sort(guests.begin(), guests.end(), [](xr_d3d_buffer* a, xr_d3d_buffer* b) { return a->size > b->size; });
        unsigned moved = 0, bytes = 0;
        for (size_t i = 0; i < guests.size();) {
            xr_d3d_buffer& b = *guests[i];
            BYTE* at = 0;
            if (vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT) + vglMemFree(VGL_MEM_VRAM) >= b.size + (10 << 20))
                for (vglMemType type : {VGL_MEM_RAM, VGL_MEM_PHYCONT, VGL_MEM_VRAM})
                    if (!at) at = (BYTE*)vglAlloc(b.size, type);
            if (!at) { ++i; continue; }
            memcpy(at, b.data, b.size);
            BYTE* const old = b.data;
            bind_buffer(b.target, b.names[0]);
            vglBufferData(b.target, at);
            b.data = b.copies[0] = at;
            free(old);
            ++moved, bytes += b.size;
            guests.erase(guests.begin() + i);
        }
        gl.array = gl.element = ~0u;
        pointers.p = 0;
        last.p = 0;
        Msg("* [gl] %u buffers, %u KB, moved from the heap to GL's memory; %u stay", moved, bytes / 1024, unsigned(guests.size()));
    });
}
#endif
#ifdef __vita__
// The game writes directly into memory the GPU reads.
int xr_buffers_in = -1;  // for tests: where large ones go if there is room, a vglMemType
xr_d3d_buffer::xr_d3d_buffer(UINT bytes, DWORD use, bool indices)
    : size(bytes), usage(use), target(indices ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER), lock_at(0), lock_size(0), current(0) {
    memset(copies, 0, sizeof copies);
    memset(names, 0, sizeof names);
    memset(left_in, 0, sizeof left_in);
    xr_on_gl([&] {
        const int n = use & D3DUSAGE_DYNAMIC ? 3 : 1;
        for (int i = 0; i < n; ++i) {
            // The largest levels have more corners than GL's memory can take beside the textures and targets that load after them (some 90 MB).
            // What would cut into that goes to the program's heap, which the GPU reads as well. It does not know what malloc takes from elsewhere
            // when the heap is full (app/spare_memory.cpp).
            const unsigned left = vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT) + vglMemFree(VGL_MEM_VRAM);
            if (bytes >= (512 << 10) && !(use & D3DUSAGE_DYNAMIC) && (left < bytes + (94 << 20))) {
                copies[i] = (BYTE*)xr_area_buffer(bytes);  // glDeleteBuffers frees it
                if (!copies[i]) copies[i] = (BYTE*)malloc(bytes);
                if (xr_not_heap(copies[i])) free(copies[i]), copies[i] = 0;
                Msg("%s [gl] a buffer of %u KB: %s", copies[i] ? "*" : "!", bytes / 1024, copies[i] ? "in the heap, so that textures have room" : "no room in the heap");
                if (copies[i]) guests.push_back(this);
            }
            if (!copies[i] && xr_buffers_in >= 0 && bytes >= (512 << 10)) copies[i] = (BYTE*)vglAlloc(bytes, (vglMemType)xr_buffers_in);
            if (!copies[i]) copies[i] = (BYTE*)vglAlloc(bytes, VGL_MEM_RAM);
            if (!copies[i]) copies[i] = (BYTE*)vglAlloc(bytes, VGL_MEM_PHYCONT);
            if (!copies[i]) copies[i] = (BYTE*)vglAlloc(bytes, VGL_MEM_VRAM);
            if (!copies[i]) {  // a model's, once the level fills everything
                copies[i] = (BYTE*)malloc(bytes);
                if (xr_not_heap(copies[i])) free(copies[i]), copies[i] = 0;
            }
            if (!copies[i]) {
                Msg("! [gl] no memory for a buffer of %u bytes", bytes);
                break;
            }
            if (bytes >= (2 << 20)) Msg("* [gl] %u KB of %s at %p", bytes / 1024, indices ? "indices" : "vertices", copies[i]);
            glGenBuffers(1, &names[i]);
            bind_buffer(target, names[i]);
            vglBufferData(target, copies[i]);
        }
    });
    data = copies[0];
    gl_name = names[0];
}
xr_d3d_buffer::~xr_d3d_buffer() {
    guests.erase(std::remove(guests.begin(), guests.end(), this), guests.end());
    for (int i = 0; i < 3; ++i) if (names[i]) glDeleteBuffers(1, &names[i]);
    gl.array = gl.element = ~0u;
    pointers.p = 0;
    last.p = 0;
}
HRESULT xr_d3d_buffer::Lock(UINT offset, UINT, void** out, DWORD flags) {
    if (flags & D3DLOCK_DISCARD && copies[1] && copies[2]) {
        left_in[current] = game_frame;
        // The drawing may be a frame behind. When the copies come round so soon that this matters, let it catch up
        if (xr_draw_queued && game_frame - left_in[(current + 1) % 3] < 4) xr_draw_drain();
        current = (current + 1) % 3;
        data = copies[current];
        gl_name = names[current];
    }
    *out = data + offset;
    return S_OK;
}
HRESULT xr_d3d_buffer::Unlock() { return S_OK; }
#else
xr_d3d_buffer::xr_d3d_buffer(UINT bytes, DWORD use, bool indices)
    : data((BYTE*)calloc(1, bytes)), size(bytes), usage(use), target(indices ? GL_ELEMENT_ARRAY_BUFFER : GL_ARRAY_BUFFER), gl_name(0), lock_at(0),
      lock_size(0) {
    if (getenv("XR_BUFFERS")) Msg("[buffer] + %p %u %s", this, bytes, indices ? "indices" : "vertices");
    if (!xr_gl_on) return;
    xr_gl_buffer_bytes += bytes;
    xr_on_gl([&] {
        glGenBuffers(1, &gl_name);
        bind_buffer(target, gl_name);
        glBufferData(target, size, 0, usage & D3DUSAGE_DYNAMIC ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
    });
}
xr_d3d_buffer::~xr_d3d_buffer() {
    if (getenv("XR_BUFFERS")) Msg("[buffer] - %p %u", this, size);
    free(data);
    if (gl_name) glDeleteBuffers(1, &gl_name);
    gl.array = gl.element = ~0u;
    pointers.p = 0;
    last.p = 0;
}
HRESULT xr_d3d_buffer::Lock(UINT offset, UINT bytes, void** out, DWORD flags) {
    lock_at = offset;
    lock_size = flags & D3DLOCK_READONLY ? 0 : bytes ? std::min(bytes, size - offset) : size - offset;
    *out = data + offset;
    return S_OK;
}
static void send_bytes(xr_d3d_buffer* b, UINT at, UINT size, const BYTE* from);
HRESULT xr_d3d_buffer::Unlock() {
    if (gl_name && lock_size) send_bytes(this, lock_at, lock_size, data + lock_at);
    lock_size = 0;
    return S_OK;
}
#endif

// --- Setting states
#ifdef __vita__
static IDirect3DSurface9* scene_depth;  // the device's own; see borrow_depth
#endif
static xr_d3d_states* drawing;  // the device's
static xr_d3d_states* asked_for;  // its other one
static void xr_unset(const IDirect3DBaseTexture9* t) {
    for (UINT i = 0; drawing && i < TEXTURES; ++i) if (drawing->texture[i] == t) drawing->texture[i] = 0;
}
IDirect3DDevice9::IDirect3DDevice9(const D3DPRESENT_PARAMETERS& p) : present(p), draws(0), primitives(0), recording(0) {
    target = xr_plain_surface(p.BackBufferWidth, p.BackBufferHeight, p.BackBufferFormat, D3DUSAGE_RENDERTARGET);
    depth = xr_plain_surface(p.BackBufferWidth, p.BackBufferHeight, p.AutoDepthStencilFormat, D3DUSAGE_DEPTHSTENCIL);
    const D3DVIEWPORT9 v = {0, 0, p.BackBufferWidth, p.BackBufferHeight, 0, 1};
    viewport = v;
    states = (xr_d3d_states*)calloc(1, sizeof *states);
    states->target = target;
    states->depth = depth;
    states->viewport = v;
#ifdef __vita__
    scene_depth = depth;
#endif
    states->vversion = states->pversion = 1;
    DWORD* r = states->render;
    r[D3DRS_ZENABLE] = r[D3DRS_ZWRITEENABLE] = 1;
    r[D3DRS_ZFUNC] = D3DCMP_LESSEQUAL;
    r[D3DRS_CULLMODE] = D3DCULL_CCW;
    r[D3DRS_SRCBLEND] = D3DBLEND_ONE;
    r[D3DRS_DESTBLEND] = D3DBLEND_ZERO;
    r[D3DRS_BLENDOP] = 1;
    r[D3DRS_ALPHAFUNC] = r[D3DRS_STENCILFUNC] = D3DCMP_ALWAYS;
    r[D3DRS_COLORWRITEENABLE] = 15;
    r[D3DRS_TEXTUREFACTOR] = r[D3DRS_STENCILMASK] = r[D3DRS_STENCILWRITEMASK] = ~0u;
    r[D3DRS_STENCILFAIL] = r[D3DRS_STENCILZFAIL] = r[D3DRS_STENCILPASS] = D3DSTENCILOP_KEEP;
    for (UINT i = 0; i < TEXTURES; ++i) {
        DWORD* s = states->stage[i];
        s[D3DTSS_COLOROP] = i ? D3DTOP_DISABLE : D3DTOP_MODULATE;
        s[D3DTSS_ALPHAOP] = i ? D3DTOP_DISABLE : D3DTOP_SELECTARG1;
        s[D3DTSS_COLORARG1] = s[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
        s[D3DTSS_COLORARG2] = s[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
        s[D3DTSS_TEXCOORDINDEX] = i;
        DWORD* t = states->sampler[i];
        t[D3DSAMP_ADDRESSU] = t[D3DSAMP_ADDRESSV] = t[D3DSAMP_ADDRESSW] = D3DTADDRESS_WRAP;
        t[D3DSAMP_MAGFILTER] = t[D3DSAMP_MINFILTER] = D3DTEXF_POINT;
        t[D3DSAMP_MIPFILTER] = D3DTEXF_NONE;
    }
    asked = (xr_d3d_states*)malloc(sizeof *asked);
    memcpy(asked, states, sizeof *asked);
    asked_for = asked;
    drawing = states;
    forget();
}
IDirect3DDevice9::~IDirect3DDevice9() {
    for (auto& p : programs) {
        glDeleteProgram(p.second->name);
        delete p.second;
    }
    programs.clear();
    for (auto& s : gl_shaders) glDeleteShader(s.second);
    gl_shaders.clear();
    target->Release();
    depth->Release();
    free(states);
    free(asked);
    drawing = asked_for = 0;
}
IDirect3DVertexShader9::~IDirect3DVertexShader9() { changed |= PROGRAM; delete code; }
IDirect3DPixelShader9::~IDirect3DPixelShader9() { changed |= PROGRAM; delete code; }

void IDirect3DStateBlock9::add(WORD kind, DWORD index, DWORD state, DWORD value) {
    for (UINT i = 0; i < count; ++i)
        if (entries[i].kind == kind && entries[i].index == index && entries[i].state == state) {
            entries[i].value = value;
            return;
        }
    if (count % 32 == 0) entries = (entry*)realloc(entries, (count + 32) * sizeof *entries);
    const entry e = {kind, WORD(index), state, value};
    entries[count++] = e;
}
// The game's side compares with what it asked for last ("asked") and passes on what differs, as an order for the drawing thread or, without
// one, straight to the functions below, which belong to the drawing's side.
static void do_state(UINT kind, UINT index, UINT state, DWORD value) {  // kind as in a state block
    xr_d3d_states& s = *drawing;
    kind == 0 ? put(s.render[state], value, PROGRAM | STATES) : kind == 1 ? put(s.stage[index][state], value, PROGRAM) : put(s.sampler[index][state], value, TEXTURED);
}
static void do_texture(UINT stage, IDirect3DBaseTexture9* t) { put(drawing->texture[stage], t, drawing->ps ? TEXTURED : TEXTURED | PROGRAM); }
static void do_matrix(UINT which, const D3DMATRIX& m) {
    (&drawing->world)[which] = m;
    changed |= MATRICES;
}
static void do_viewport(const D3DVIEWPORT9& v) {
    if (memcmp(&drawing->viewport, &v, sizeof v)) changed |= STATES;
    drawing->viewport = v;
}
static void do_scissor(const RECT& r) { drawing->scissor = r; changed |= STATES; }
static void do_declaration(IDirect3DVertexDeclaration9* d) { put(drawing->declaration, d, PROGRAM); }
static void do_vertex_shader(IDirect3DVertexShader9* s) { put(drawing->vs, s, PROGRAM); }
static void do_pixel_shader(IDirect3DPixelShader9* s) { put(drawing->ps, s, PROGRAM); }
static void do_vertex_constants(UINT at, const void* v, UINT n) {
    memcpy(drawing->vconst[at], v, n * 16);
    ++drawing->vversion;
}
static void do_pixel_constants(UINT at, const void* v, UINT n) {
    memcpy(drawing->pconst[at], v, n * 16);
    ++drawing->pversion;
}
static void do_vertices(IDirect3DVertexBuffer9* b, UINT at, UINT stride) { drawing->vertices = b, drawing->vertices_at = at, drawing->stride = stride; }
static void do_target(IDirect3DSurface9* s) {
    drawing->target = s;
    const D3DVIEWPORT9 v = {0, 0, s->desc.Width, s->desc.Height, 0, 1};
    drawing->viewport = v;
    changed |= STATES;
}
static void do_depth(IDirect3DSurface9* s) { drawing->depth = s; changed |= STATES; }

namespace {
enum kind : unsigned char { STATE = XR_DRAW_FRAME + 1, TEXTURE, MATRIX, VIEWPORT, SCISSOR, DECLARATION, VERTEX_SHADER, PIXEL_SHADER, VERTEX_CONSTANTS, PIXEL_CONSTANTS,
    VERTICES, INDICES, SET_TARGET, SET_DEPTH, CLEAR, DRAW, DRAW_INDEXED, DRAW_UP, DRAW_INDEXED_UP, DRAW_LATE, DELETE_IT, SEE_FRAME, SEE_BEGIN, SEE_END, BYTES, WORK };
struct order { unsigned char kind, a, b, c; DWORD value; };  // the smallest one, and how all begin
struct order_pointer { order o; void* p; UINT at, stride; };
struct order_draw { order o; INT base; UINT vertices, start, count; GLuint vertices_name, indices_name; };
struct order_late { order o; UINT (*give)(void*, const void**); void* arg; };
struct order_work { order o; void (*work)(void*); void* arg; };
struct order_clear { order o; D3DCOLOR color; float z; DWORD stencil, none; };
UINT whole(size_t bytes) { return UINT(bytes + 7) & ~7u; }
template <class T> T* add(kind k, UINT a = 0, UINT b = 0, UINT c = 0, DWORD value = 0, size_t more = 0) {
    T* t = (T*)xr_draw_add(whole(sizeof(T)) + whole(more));
    const order o = {k, (unsigned char)a, (unsigned char)b, (unsigned char)c, value};
    *(order*)t = o;
    return t;
}
template <class T> void* behind(T* t) { return (BYTE*)t + whole(sizeof *t); }
template <class T> const BYTE* behind(const T* t) { return (const BYTE*)t + whole(sizeof *t); }
void add_pointer(kind k, void* p, UINT a = 0) { add<order_pointer>(k, a)->p = p; }
template <class T> bool ask(T& have, T want) {
    if (have == want) return false;
    have = want;
    return true;
}
unsigned matrices_left;  // the ones the drawing has not got: only draws without a vertex shader need them
}
static void send_state(UINT kind, UINT index, UINT state, DWORD value) {
    if (xr_draw_queued) add<order>(STATE, kind, index, state, value);
    else do_state(kind, index, state, value);
}
HRESULT IDirect3DStateBlock9::Apply() {
    xr_d3d_states& s = *device->asked;
    for (const entry *e = entries, *end = entries + count; e < end; ++e)
        if (ask(e->kind == 0 ? s.render[e->state] : e->kind == 1 ? s.stage[e->index][e->state] : s.sampler[e->index][e->state], e->value))
            send_state(e->kind, e->index, e->state, e->value);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetRenderState(D3DRENDERSTATETYPE state, DWORD value) {
    if (DWORD(state) >= 256) return S_OK;
    if (recording) recording->add(0, 0, state, value);
    else if (ask(asked->render[state], value)) send_state(0, 0, state, value);
    return S_OK;
}
HRESULT IDirect3DDevice9::GetRenderState(D3DRENDERSTATETYPE state, DWORD* out) { *out = asked->render[state]; return S_OK; }
HRESULT IDirect3DDevice9::SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE state, DWORD value) {
    if (stage >= TEXTURES || DWORD(state) >= 32) return S_OK;
    if (recording) recording->add(1, stage, state, value);
    else if (ask(asked->stage[stage][state], value)) send_state(1, stage, state, value);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetSamplerState(DWORD stage, D3DSAMPLERSTATETYPE state, DWORD value) {
    if (stage >= TEXTURES || DWORD(state) >= 12) return S_OK;
    if (recording) recording->add(2, stage, state, value);
    else if (ask(asked->sampler[stage][state], value)) send_state(2, stage, state, value);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetTexture(DWORD stage, IDirect3DBaseTexture9* t) {
    if (stage >= TEXTURES || !ask(asked->texture[stage], t)) return S_OK;
    if (xr_draw_queued) add_pointer(TEXTURE, t, stage);
    else do_texture(stage, t);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetTransform(D3DTRANSFORMSTATETYPE what, const D3DMATRIX* m) {
    const int which = what == D3DTS_WORLD ? 0 : what == D3DTS_VIEW ? 1 : what == D3DTS_PROJECTION ? 2 : -1;
    if (which < 0) return once("texture matrix", what), S_OK;
    (&asked->world)[which] = *m;
    matrices_left |= 1u << which;
    return S_OK;
}
static void send_matrices(const xr_d3d_states& asked) {
    if (!matrices_left || asked.vs) return;
    for (UINT i = 0; i < 3; ++i)
        if (matrices_left >> i & 1) {
            const D3DMATRIX& m = (&asked.world)[i];
            if (xr_draw_queued) memcpy(behind(add<order>(MATRIX, i, 0, 0, 0, sizeof m)), &m, sizeof m);
            else do_matrix(i, m);
        }
    matrices_left = 0;
}
HRESULT IDirect3DDevice9::SetViewport(const D3DVIEWPORT9* v) {
    if (!memcmp(&viewport, v, sizeof viewport)) return S_OK;
    viewport = *v;
    if (xr_draw_queued) memcpy(behind(add<order>(VIEWPORT, 0, 0, 0, 0, sizeof *v)), v, sizeof *v);
    else do_viewport(*v);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetScissorRect(const RECT* r) {
    if (xr_draw_queued) memcpy(behind(add<order>(SCISSOR, 0, 0, 0, 0, sizeof *r)), r, sizeof *r);
    else do_scissor(*r);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetVertexDeclaration(IDirect3DVertexDeclaration9* d) {
    if (!ask(asked->declaration, d)) return S_OK;
    if (xr_draw_queued) add_pointer(DECLARATION, d);
    else do_declaration(d);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetFVF(DWORD fvf) {
    static std::map<DWORD, IDirect3DVertexDeclaration9*> made;
    IDirect3DVertexDeclaration9*& d = made[fvf];
    if (!d && fvf) {
        D3DVERTEXELEMENT9 e[MAX_FVF_DECL_SIZE];
        if (FAILED(D3DXDeclaratorFromFVF(fvf, e))) return D3DERR_INVALIDCALL;
        CreateVertexDeclaration(e, &d);
    }
    return SetVertexDeclaration(d);
}
HRESULT IDirect3DDevice9::SetVertexShader(IDirect3DVertexShader9* s) {
    if (!ask(asked->vs, s)) return S_OK;
    if (xr_draw_queued) add_pointer(VERTEX_SHADER, s);
    else do_vertex_shader(s);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetPixelShader(IDirect3DPixelShader9* s) {
    if (!ask(asked->ps, s)) return S_OK;
    if (xr_draw_queued) add_pointer(PIXEL_SHADER, s);
    else do_pixel_shader(s);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetVertexShaderConstantF(UINT at, const float* v, UINT n) {
    if (at + n > VCONST) return D3DERR_INVALIDCALL;
    if (!memcmp(asked->vconst[at], v, n * 16)) return S_OK;
    memcpy(asked->vconst[at], v, n * 16);
    if (xr_draw_queued) memcpy(behind(add<order>(VERTEX_CONSTANTS, at, 0, 0, n, n * 16)), v, n * 16);
    else do_vertex_constants(at, v, n);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetPixelShaderConstantF(UINT at, const float* v, UINT n) {
    if (at + n > PCONST) return D3DERR_INVALIDCALL;
    if (!memcmp(asked->pconst[at], v, n * 16)) return S_OK;
    memcpy(asked->pconst[at], v, n * 16);
    if (xr_draw_queued) memcpy(behind(add<order>(PIXEL_CONSTANTS, at, 0, 0, n, n * 16)), v, n * 16);
    else do_pixel_constants(at, v, n);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetStreamSource(UINT stream, IDirect3DVertexBuffer9* b, UINT at, UINT stride) {
    if (stream) {
        if (b) once("vertex stream", stream);
        return S_OK;
    }
    if (!(ask(asked->vertices, b) | ask(asked->vertices_at, at) | ask(asked->stride, stride))) return S_OK;
    if (xr_draw_queued) {
        order_pointer* o = add<order_pointer>(VERTICES);
        o->p = b, o->at = at, o->stride = stride;
    } else
        do_vertices(b, at, stride);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetIndices(IDirect3DIndexBuffer9* b) {
    if (!ask(asked->indices, b)) return S_OK;
    if (xr_draw_queued) add_pointer(INDICES, b);
    else drawing->indices = b;
    return S_OK;
}

// --- Render targets. The game draws to the screen, or to a texture that it shows later. Images in textures have
// their first row on top, as in Direct3D, so drawing into one is upside down for GL.
HRESULT IDirect3DDevice9::GetRenderTarget(DWORD, IDirect3DSurface9** out) { *out = asked->target; (*out)->AddRef(); return S_OK; }
HRESULT IDirect3DDevice9::GetDepthStencilSurface(IDirect3DSurface9** out) {
    *out = asked->depth;
    if (*out) (*out)->AddRef();
    return S_OK;
}
HRESULT IDirect3DDevice9::SetRenderTarget(DWORD index, IDirect3DSurface9* s) {
    if (index) return S_OK;
    asked->target = s ? s : target;
    const D3DVIEWPORT9 v = {0, 0, asked->target->desc.Width, asked->target->desc.Height, 0, 1};
    viewport = v;
    if (xr_draw_queued) add_pointer(SET_TARGET, asked->target);
    else do_target(asked->target);
    return S_OK;
}
HRESULT IDirect3DDevice9::SetDepthStencilSurface(IDirect3DSurface9* s) {
    asked->depth = s;
    if (xr_draw_queued) add_pointer(SET_DEPTH, s);
    else do_depth(s);
    return S_OK;
}

static bool flipped(const xr_d3d_states& s) { return s.target->texture != 0; }
static void use_frame(GLuint name, const xr_d3d_states& s) {
    if (!set(gl.frame, name)) return;
    glBindFramebuffer(GL_FRAMEBUFFER, name);
    gl.vw = gl.front = ~0u;  // these depend on the target
    gl.scissor_rect.right = -1;
}
#ifdef __vita__
extern "C" void vgl_lend_depth(GLuint to, GLuint from);  // third_party/vitaGL-scene.c
// Direct3D lets targets share a depth buffer: the heat haze is drawn into a target of its own and tested against the depth of the
// scene drawn just before it into another. vitaGL gives each framebuffer its own, so the framebuffer that drew last with the same
// depth surface in this frame lends its depth. It has to store it, which it is told the first time; it lends from the next frame on.
// Only the scene's depth is lent: smaller depth surfaces are scratch space that several targets clear and fill in turn (the tree
// shadow maps and the characters' shadows share one), and a target drawing with another's would keep what that one left in it.
static GLuint depth_lent;  // the framebuffer drawing with another's depth in this frame
static bool borrow_depth(GLuint name, IDirect3DSurface9* depth) {
    if (name == depth_lent) return true;
    if (!depth || depth != scene_depth) return false;
    struct user { GLuint frame; unsigned when; };
    static std::map<IDirect3DSurface9*, user> last;
    static std::map<GLuint, unsigned> stores;  // framebuffers that store their depth, from which frame
    user& u = last[depth];
    const GLuint from = u.when == frame_number ? u.frame : 0;
    u.frame = name;
    u.when = frame_number;
    if (!from || from == name || depth_lent) return false;
    unsigned& since = stores[from];
    if (!since) {
        since = frame_number;
        vglSetFramebufferStoreLoadMode(from, GL_TRUE, GL_FALSE);
    }
    if (since == frame_number) return false;
    vgl_lend_depth(name, from);
    depth_lent = name;
    return true;
}
#endif
// For a target that is complete: vitaGL cannot clear one that has no texture yet.
static void clear_own_depth(GLuint name) {
#ifdef __vita__
    if (name == depth_lent) return;  // it draws with the scene's
    // Each target has a depth buffer of its own in vitaGL. The game expects to share the screen's, so for
    // one that it does not clear (heat haze) everything counts as visible.
    static std::map<GLuint, unsigned> cleared;
    unsigned& at = cleared[name];
    if (at == frame_number) return;
    at = frame_number;
    enable(GL_SCISSOR_TEST, gl.scissor, false);
    if (set(gl.depth_write, 1)) glDepthMask(1);
    glClearDepthf(1);
    glClear(GL_DEPTH_BUFFER_BIT);
    touch();
#endif
}
int xr_gl_samples;  // MSAA, 0, 2 or 4: for the screen, which app/game_main.cpp starts with it, and for targets as large
static void use_target(xr_d3d_states& s) {
    IDirect3DTexture9* t = s.target->texture;
    if (!t) return use_frame(xr_gl_screen, s);
    if (!t->gl_name) xr_gl_upload(t, GL_TEXTURE_2D, 0, s.target->desc.Format, s.target->desc.Width, s.target->desc.Height, 0);
    const bool fresh = !t->gl_frame;
    if (fresh) glGenFramebuffers(1, &t->gl_frame);
#ifdef __vita__
    if (fresh && t->gl_name && s.target->desc.Width * s.target->desc.Height >= 960 * 544) free_depth_room();
    if (gl.frame != t->gl_frame) borrow_depth(t->gl_frame, s.depth);  // before its scene starts
#endif
    use_frame(t->gl_frame, s);
#ifdef __vita__
    // The haze's target draws with the scene's depth, so both have the same samples. Shadows, 512 x 512 and less, need none
    if (fresh && xr_gl_samples && s.target->desc.Width * s.target->desc.Height >= 960 * 544) glFramebufferTexture2DMultisample(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->gl_name, 0, xr_gl_samples);
    else
#endif
    if (fresh) glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->gl_name, 0);
    GLuint wanted = 0;
    if (s.depth) {
        if (!s.depth->gl_depth) {
            glGenRenderbuffers(1, &s.depth->gl_depth);
            glBindRenderbuffer(GL_RENDERBUFFER, s.depth->gl_depth);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, s.depth->desc.Width, s.depth->desc.Height);
        }
        wanted = s.depth->gl_depth;
    }
#ifdef __vita__
    IDirect3DSurface9* const scratch = s.depth != scene_depth ? s.depth : 0;  // a depth surface that it may share
#endif
    if (!fresh && depth_of[t->gl_frame] == wanted) {
#ifdef __vita__
        share_depth(t->gl_frame, scratch);
#endif
        return clear_own_depth(t->gl_frame);
    }
#ifdef __vita__
    if (!fresh) forget_depth(t->gl_frame);
#endif
    depth_of[t->gl_frame] = wanted;
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, wanted);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) once("framebuffer", status);
#ifdef __vita__
    share_depth(t->gl_frame, scratch);
#endif
    clear_own_depth(t->gl_frame);
}
// A render target gets its memory when it is made, as in Direct3D, and not when it is first drawn into: the game makes them while a level
// loads, before its textures, which would otherwise fill the video memory and leave no free piece of 1 MB for a 512 x 512 target.
void xr_gl_target_made(IDirect3DTexture9* t) {
    if (!xr_gl_on || t->gl_name || !t->surfaces[0]) return;
    const D3DSURFACE_DESC& d = t->surfaces[0]->desc;
    xr_gl_upload(t, GL_TEXTURE_2D, 0, d.Format, d.Width, d.Height, 0);
}
static int gl_y(const xr_d3d_states& s, int top, int height) { return flipped(s) ? top : int(s.target->desc.Height) - top - height; }
static void set_scissor(const xr_d3d_states& s, bool on, const RECT& r) {
    enable(GL_SCISSOR_TEST, gl.scissor, on);
    if (!on || !memcmp(&gl.scissor_rect, &r, sizeof r)) return;
    gl.scissor_rect = r;
    touch();
    const int w = int(r.right - r.left), h = int(r.bottom - r.top);
    glScissor(r.left, gl_y(s, r.top, h), w > 0 ? w : 0, h > 0 ? h : 0);
}

int xr_gl_cut = 1;  // "r_view_cut": what is drawn into a part of a target ends at its edge
static GLuint last_parted;  // the texture that was last drawn in parts: the light projector's
static void do_clear(DWORD flags, D3DCOLOR color, float z, DWORD stencil) {
    xr_d3d_states& s = *drawing;
    const D3DVIEWPORT9& viewport = s.viewport;
    use_target(s);
    const D3DSURFACE_DESC& d = s.target->desc;
    const RECT area = {LONG(viewport.X), LONG(viewport.Y), LONG(viewport.X + viewport.Width), LONG(viewport.Y + viewport.Height)};
    set_scissor(s, viewport.X || viewport.Y || viewport.Width != d.Width || viewport.Height != d.Height, area);
    GLbitfield what = 0;
    if (flags & D3DCLEAR_TARGET) {
        what |= GL_COLOR_BUFFER_BIT;
        if (set(gl.color, 15)) glColorMask(1, 1, 1, 1);
        glClearColor((color >> 16 & 255) / 255.f, (color >> 8 & 255) / 255.f, (color & 255) / 255.f, (color >> 24) / 255.f);
    }
    if (flags & D3DCLEAR_ZBUFFER && s.depth) {
        what |= GL_DEPTH_BUFFER_BIT;
        if (set(gl.depth_write, 1)) glDepthMask(1);
        glClearDepthf(z);
    }
    if (flags & D3DCLEAR_STENCIL && s.depth) {
        what |= GL_STENCIL_BUFFER_BIT;
        if (set(gl.stencil_write, ~0u - 1)) glStencilMask(~0u);
        glClearStencil(stencil);
    }
    if (xr_gl_log) Msg("[draw] clear %u, color %08x, target %u at %u %u, %ux%u", flags, color, d.Width == 0 ? 0 : s.target->texture ? s.target->texture->gl_name : 0,
                       viewport.X, viewport.Y, viewport.Width, viewport.Height);
    if (s.target->texture && viewport.Width != d.Width) last_parted = s.target->texture->gl_name;
    if (what) glClear(what);
    touch();
}

// For tests: an uncompressed texture as a picture, its colour on the left and its alpha on the right.
void xr_gl_save(unsigned name, unsigned w, unsigned h, const char* path) {
    if (!xr_draw_here()) return xr_on_gl([&] { xr_gl_save(name, w, h, path); });
    if (!name) name = last_parted;
    use_unit(0);
    bind_texture(0, GL_TEXTURE_2D, name);
    glFinish();
#ifdef __vita__
    const BYTE* p = (const BYTE*)vglGetTexDataPointer(GL_TEXTURE_2D);
#else
    std::vector<BYTE> all(w * h * 4);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, &all[0]);
    const BYTE* p = &all[0];
#endif
    Msg("[texture] %u, %ux%u at %p", name, w, h, p);
    if (!p) return;
    const unsigned part = 51;  // of the light projector
    for (unsigned y = 0; y + part <= h && y < part * 2; y += part)
        for (unsigned x = 0; x + part <= w; x += part) {
            unsigned sum[4] = {};
            for (unsigned i = 0; i < part * part; ++i)
                for (int k = 0; k < 4; ++k) sum[k] += p[((y + i / part) * w + x + i % part) * 4 + k];
            Msg("[texture]   part %u %u: mean %u %u %u, alpha %u", x / part, y / part, sum[0] / part / part, sum[1] / part / part, sum[2] / part / part, sum[3] / part / part);
        }
    FILE* f = fopen(path, "wb");
    if (!f) return Msg("[texture] cannot write %s", path);
    fprintf(f, "P6 %u %u 255\n", w * 2, h);
    std::vector<BYTE> row(w * 6);
    for (unsigned y = 0; y < h; ++y, p += w * 4) {
        for (unsigned x = 0; x < w; ++x) {
            memcpy(&row[x * 3], p + x * 4, 3);
            memset(&row[(w + x) * 3], p[x * 4 + 3], 3);
        }
        fwrite(&row[0], 1, row.size(), f);
    }
    fclose(f);
}

#ifndef __vita__
// XR_TEXNEED=1, for tests: every pixel counts which level of its texture it wants. Each second the log has "[need] TEXTURE:n0,..,n7 ...": pixels that want
// a level 8 times finer than the largest there is, 4 times, twice up to that, then the largest itself (index 4), the one below, and so on.
static const unsigned NEEDS = 16384;
static bool texture_needs() { static const bool on = getenv("XR_TEXNEED") != 0; return on; }
static std::string count_needs(std::string text) {
    const size_t v = text.find("#version 120\n");
    if (v == text.npos) return text;
    std::string head = "#version 430 compatibility\n";
    if (text.find("discard") == text.npos) head += "layout(early_fragment_tests) in;\n";
    head += "layout(std430, binding = 3) buffer x_needs { uint x_need[]; };\nuniform int x_id[8];\n"
            "vec4 x_fetch(int i, sampler2D s, vec2 uv) {\n    float l = textureQueryLod(s, uv).y;\n"
            "    if (x_id[i] > 0) atomicAdd(x_need[x_id[i] * 8 + clamp(int(floor(l)) + 4, 0, 7)], 1u);\n    return texture2D(s, uv);\n}\n";
    text.replace(v, 13, head);
    for (size_t at = head.size(); (at = text.find("TEX2D(s", at)) != text.npos; ++at)
        if (isdigit(text[at + 7]) && text[at + 8] == ',') text.replace(at, 9, std::string("x_fetch(") + text[at + 7] + ", s" + text[at + 7] + ",");
    return text;
}
static void needs_ids(GLuint program, IDirect3DBaseTexture9* const* t, bool screen) {
    static GLuint buffer;
    if (!buffer) {
        glGenBuffers(1, &buffer);
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, buffer);
        glBufferData(GL_SHADER_STORAGE_BUFFER, NEEDS * 32, std::vector<GLuint>(NEEDS * 8).data(), GL_DYNAMIC_READ);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, buffer);
    }
    static std::map<GLuint, GLint> places;
    auto p = places.find(program);
    if (p == places.end()) p = places.insert(std::make_pair(program, glGetUniformLocation(program, "x_id"))).first;
    if (p->second < 0) return;
    GLint id[8] = {};
    if (screen) for (int i = 0; i < 8; ++i) if (t[i] && t[i]->gl_name < NEEDS) id[i] = t[i]->gl_name;
    glUniform1iv(p->second, 8, id);
}
static void needs_log() {
    static LARGE_INTEGER then, second;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!second.QuadPart) QueryPerformanceFrequency(&second), then = now;
    if (now.QuadPart - then.QuadPart < second.QuadPart) return;
    then = now;
    static std::vector<GLuint> n(NEEDS * 8);
    glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
    glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, NEEDS * 32, n.data());
    std::string line;
    for (unsigned i = 1; i < NEEDS; ++i) {
        const GLuint* k = &n[i * 8];
        if (!(k[0] | k[1] | k[2] | k[3] | k[4] | k[5] | k[6] | k[7])) continue;
        char one[160];
        snprintf(one, sizeof one, " %u:%u,%u,%u,%u,%u,%u,%u,%u", i, k[0], k[1], k[2], k[3], k[4], k[5], k[6], k[7]);
        line += one;
        if (line.size() > 700) Msg("[need]%s", line.c_str()), line.clear();
    }
    static std::string have;
    have.clear();
    xr_stream_list([](unsigned name, int version, int most) { char one[40]; snprintf(one, sizeof one, " %u:%d/%d", name, version, most); have += one; });
    for (size_t at = 0; at < have.size(); at += 700) Msg("[have]%s", have.substr(at, 700).c_str());
    Msg("[need]%s end", line.c_str());
    std::fill(n.begin(), n.end(), 0);
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, NEEDS * 32, n.data());
}
#endif
// --- Building programs
static const char* const header =
#ifdef __vita__
    "#define F4 float4\n#define S4(x) float4(x, x, x, x)\n#define LESS(a, b) ((a) < (b))\n#define TEX2D tex2D\n#define TEXCube texCUBE\n"
    // TEX2DV is not used any more; without it the texts, and so the names of the compiled shaders, would differ
    "#define TEX2DV(s, uv) tex2Dlod(s, float4(uv, 0.0, 0.0))\n#define fract frac\n#define mix lerp\n";
#else
    "#version 120\n#define F4 vec4\n#define S4(x) vec4(x)\n#define LESS(a, b) lessThan(a, b)\n#define TEX2D texture2D\n#define TEXCube textureCube\n"
    "#define TEX2DV(s, uv) texture2DLod(s, uv, 0.0)\n";
#endif
static const char* const float_n[] = {"", "float ",
#ifdef __vita__
                                      "float2 ", "float3 ", "float4 "};
#else
                                      "vec2 ", "vec3 ", "vec4 "};
#endif
static const char* const usage_name[] = {"position", "weight", "indices", "normal", "psize", "texcoord", "tangent", "binormal", "tess", "positiont", "color"};
static const BYTE components[] = {1, 2, 3, 4, 4, 4, 2, 4, 4, 2, 4, 2, 4, 3, 3, 2, 4, 0};

static std::string number(int n) {
    char t[16];
    snprintf(t, sizeof t, "%d", n);
    return t;
}
#ifndef __vita__
static bool numbered() {  // each pixel also keeps which piece it is from
    static const bool on = getenv("XR_PIECES") != 0;
    return on;
}
#endif
#ifdef __vita__
// For tests only (XR_OWN_SHADERS in CMakeLists.txt), as they are made from the original game's:
// shaders compiled beforehand come with the program in one file (tools/pack_shaders.py makes it from those the game wrote into the folder
// "shader_pack" on a console or in Vita3K). They are found by their text, so what differs from it is compiled here as before.
// The file: "XRSP", version, number, then key, place and size of each, then the shaders as vglGetShaderBinary gives them.
namespace {
struct packed_shader { u64_t key; DWORD at, size; };
struct shader_pack {
    std::vector<unsigned char> file;
    bool read = false;
    DWORD count = 0;
    const packed_shader* list = 0;
    unsigned used = 0, compiled = 0;
    void load() {
        if (read) return;
        read = true;
        FILE* f = fopen("app0:shaders.bin", "rb");
        if (!f) return;
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        file.resize(size > 0 ? size : 0);
        const bool whole = size > 16 && fread(file.data(), 1, size, f) == size_t(size);
        fclose(f);
        const DWORD* head = (const DWORD*)file.data();
        if (!whole || memcmp(head, "XRSP", 4) || head[1] != 5 || head[2] > (size - 16) / sizeof(packed_shader)) {  // 5: vitaGL's SHADER_CACHE_MAGIC
            Msg("! [gl] shaders.bin is of no use to this version");
            return;
        }
        count = head[2];
        list = (const packed_shader*)(head + 4);
    }
    const packed_shader* find(u64_t key) {
        load();
        const packed_shader* end = list + count;
        const packed_shader* p = std::lower_bound(list, end, key, [](const packed_shader& a, u64_t k) { return a.key < k; });
        return p != end && p->key == key && p->at + p->size <= file.size() ? p : 0;
    }
    void forget() {  // most games need no other shader after loading
        std::vector<unsigned char>().swap(file);
        read = false, count = 0, list = 0;
    }
} shaders_packed;
}
static void write_for_pack(GLuint name, u64_t key) {
    static int wanted = -1;
    SceIoStat s;
    if (wanted < 0) wanted = sceIoGetstat(xr_path("shader_pack"), &s) >= 0;
    if (!wanted) return;
    std::vector<unsigned char> out(256 * 1024);
    GLsizei size = 0;
    vglGetShaderBinary(name, out.size(), &size, out.data());
    char path[96];
    snprintf(path, sizeof path, "shader_pack/%016llx.gxp", key);
    if (FILE* f = fopen(path, "wb")) {
        fwrite(out.data(), 1, size, f);
        fclose(f);
    }
}
#endif

static GLuint compile(GLenum kind, const std::string& text, const char* what) {
    const GLuint name = glCreateShader(kind);
#ifdef __vita__
    u64_t key = hash(SEED, kind);
    for (char c : text) key = hash(key, (unsigned char)c);
    if (const packed_shader* p = shaders_packed.find(key)) {
        glShaderBinary(1, &name, 0, shaders_packed.file.data() + p->at, p->size);
        ++shaders_packed.used;
        write_for_pack(name, key);
        return name;
    }
    ++shaders_packed.compiled;
#endif
    const char* p = text.c_str();
#ifndef __vita__
    const std::string counted = kind == GL_FRAGMENT_SHADER && texture_needs() ? count_needs(text) : text;
    p = counted.c_str();
#endif
    glShaderSource(name, 1, &p, 0);
    glCompileShader(name);
    GLint good = 0;
    glGetShaderiv(name, GL_COMPILE_STATUS, &good);
    if (!good) {
        static char log[4096];
        GLsizei n = 0;
        glGetShaderInfoLog(name, sizeof log - 1, &n, log);
        log[n] = 0;
        Msg("! [gl] %s shader does not compile: %s", what, log);
        for (size_t at = 0; at < text.size();) {
            const size_t e = std::min(text.find('\n', at), text.size());
            Msg("    %s", text.substr(at, e - at).c_str());
            at = e + 1;
        }
    }
#ifdef __vita__
    else write_for_pack(name, key);
#endif
    return name;
}

// Pixel shaders calculate with 16-bit numbers on the Vita, whose GPU does two such calculations in the time of one with 32 bits. Colours come from textures
// with 8 bits or fewer and go into a picture with 8. Places in a texture stay at 32 bits (W4), also those a shader works out itself.
// "-float32" in the start line: 32 bits for everything, as before 2026-12-23.
#ifdef __vita__
extern bool wide_colors;  // app/game_main.cpp
#endif
static bool half_numbers() {
#ifdef __vita__
    return !wide_colors;
#else
    return false;
#endif
}
static const char* const half_header =
    "#define F4 half4\n#define W4 float4\n#define S4(x) half4(x, x, x, x)\n#define LESS(a, b) ((a) < (b))\n#define TEX2D tex2D<half4>\n#define TEXCube texCUBE<half4>\n"
    "#define fract frac\n#define mix lerp\n";
static std::string in_half(std::string t) {
    for (int i = 0; i < 16; ++i) {  // registers a texture is looked up with
        const std::string reg = "(r" + number(i) + ")", declared = "F4 r" + number(i) + " = ";
        const size_t at = t.find(declared);
        if (at == std::string::npos) continue;
        bool place = false;
        for (size_t k = t.find("TEX"); k != std::string::npos && !place; k = t.find("TEX", k + 1)) {
            const size_t comma = t.find(", ", k), end = t.find('\n', k);
            place = comma < end && t.compare(comma + 2, reg.size(), reg) == 0;
        }
        if (place) t[at] = 'W';
    }
    for (size_t k = t.find("pc["); k != std::string::npos; k = t.find("pc[", k + 5)) {  // the constants themselves stay as vitaGL sets them
        const size_t end = t.find(']', k);
        t.insert(end + 1, ")");
        t.insert(k, "F4(");
        k += 3;
    }
    return t;
}

// Varyings a program needs: what its pixel shader reads.
namespace {
struct linkage { DWORD texcoords, colors; bool fog; };
}
static std::string varyings(const linkage& l, bool output, bool half = false) {
    std::string t;
#ifdef __vita__
    const std::string before = output ? ", out float4 x_" : ", float4 x_";
    for (int i = 0; i < 8; ++i) if (l.texcoords >> i & 1) t += before + "t" + number(i) + " : TEXCOORD" + number(i);
    for (int i = 0; i < 2; ++i) if (l.colors >> i & 1) t += (half ? ", half4 x_" : before) + "d" + number(i) + " : COLOR" + number(i);
    if (l.fog) t += (half ? ", half4 x_" : before) + "fog : TEXCOORD9";
#else
    for (int i = 0; i < 8; ++i) if (l.texcoords >> i & 1) t += "varying vec4 x_t" + number(i) + ";\n";
    for (int i = 0; i < 2; ++i) if (l.colors >> i & 1) t += "varying vec4 x_d" + number(i) + ";\n";
    if (l.fog) t += "varying vec4 x_fog;\n";
#endif
    return t;
}

// The ground of a level: its detail texture (oT2) repeats up to 163 times across the level. The Vita's GPU has no digits left for the place within
// a texel of such large numbers, and the ground gets jagged. A whole number of repeats less changes nothing but that, so the number at the camera
// is taken off: near the camera, where it shows, the places are then small.
int xr_ground_near = 1;  // "r_ground_near"
static bool ground_shader(const xr_d3d_shader& s) {
    return (s.texcoords & 15) == 7 && s.constants > 9 && s.body.find("oT2.xy = (r0 * vc[9]).xy;") != std::string::npos && s.body.find("(v0 + (-vc[8]))") != std::string::npos;
}
// Where the camera is in the ground's texture. u and v follow from x and z, the same way everywhere; the first large triangle that is drawn tells how.
namespace { struct ground_place { IDirect3DBaseTexture9* texture; int tries; bool known; float u[3], v[3]; }; }
static ground_place grounds[4];
static ground_place& ground_of(IDirect3DBaseTexture9* t) {
    static int next;
    for (ground_place& g : grounds) if (g.texture == t) return g;
    ground_place& g = grounds[next++ % 4];
    g = ground_place();
    g.texture = t;
    return g;
}
static void see_ground(const xr_d3d_states& s, INT base, UINT start, UINT count) {
    ground_place& ground = ground_of(s.texture[0]);
    if (ground.known || ground.tries >= 200 || !s.vertices->data || !s.indices->data || !s.declaration) return;
    ++ground.tries;
    int at = -1;
    for (UINT i = 0; i + 1 < s.declaration->count; ++i) {
        const D3DVERTEXELEMENT9& e = s.declaration->elements[i];
        if (e.Usage == D3DDECLUSAGE_TEXCOORD && !e.UsageIndex && (e.Type == D3DDECLTYPE_SHORT2 || e.Type == D3DDECLTYPE_SHORT4)) at = e.Offset;
    }
    if (at < 0) return;
    const WORD* index = (const WORD*)s.indices->data + start;
    double best = 0, p[3][4];
    for (UINT i = 0; i < std::min(count, 300u); ++i) {
        double q[3][4];
        for (int k = 0; k < 3; ++k) {
            const BYTE* from = s.vertices->data + s.vertices_at + size_t(base + index[i * 3 + k]) * s.stride;
            float place[3];
            short uv[2];
            memcpy(place, from, sizeof place), memcpy(uv, from + at, sizeof uv);
            q[k][0] = place[0], q[k][1] = place[2], q[k][2] = uv[0] / 1024.0, q[k][3] = uv[1] / 1024.0;
        }
        const double area = fabs((q[1][0] - q[0][0]) * (q[2][1] - q[0][1]) - (q[2][0] - q[0][0]) * (q[1][1] - q[0][1]));
        if (area > best) best = area, memcpy(p, q, sizeof p);
    }
    if (best < 8) return;
    const double x1 = p[1][0] - p[0][0], z1 = p[1][1] - p[0][1], x2 = p[2][0] - p[0][0], z2 = p[2][1] - p[0][1], d = x1 * z2 - x2 * z1;
    for (int c = 0; c < 2; ++c) {
        const double a = p[1][2 + c] - p[0][2 + c], b = p[2][2 + c] - p[0][2 + c];
        float* to = c ? ground.v : ground.u;
        to[0] = float((a * z2 - b * z1) / d), to[1] = float((x1 * b - x2 * a) / d);
        to[2] = float(p[0][2 + c] - to[0] * p[0][0] - to[1] * p[0][1]);
    }
    ground.known = true;
    Msg("* [gl] ground: u %.6f x %+.6f z %+.4f, v %.6f x %+.6f z %+.4f", ground.u[0], ground.u[1], ground.u[2], ground.v[0], ground.v[1], ground.v[2]);
}
static void ground_shift(const xr_d3d_states& s, float* to) {
    memset(to, 0, 16);
    if (!xr_ground_near || !s.texture[0]) return;
    const ground_place& ground = ground_of(s.texture[0]);
    if (!ground.known) return;
    const float *eye = s.vconst[8], *repeat = s.vconst[9];
    const float at[] = {ground.u[0] * eye[0] + ground.u[1] * eye[2] + ground.u[2], ground.v[0] * eye[0] + ground.v[1] * eye[2] + ground.v[2]};
    for (int c = 0; c < 2; ++c) {
        const float whole = floorf(at[c] * repeat[c] + 0.5f);
        if (fabsf(whole) < 1000) to[c] = whole;
    }
}

// mode 0: the game's shader. 1: positions in pixels. 2: no shader, the three matrices.
static GLuint vertex_shader(xr_d3d_shader* code, int mode, const IDirect3DVertexDeclaration9& d, const linkage& l) {
    std::string attributes, load, body;
    auto element = [&](const std::string& usage) -> std::string {  // expression for an input; declares it
        for (UINT i = 0; i + 1 < d.count; ++i) {
            const D3DVERTEXELEMENT9& e = d.elements[i];
            if (e.Stream || usage != usage_name[e.Usage] + number(e.UsageIndex)) continue;
            const int n = components[e.Type];
            const std::string name = "a_" + usage;
#ifdef __vita__
            attributes += std::string(attributes.empty() ? "" : ", ") + float_n[n] + name;
#else
            attributes += std::string("attribute ") + float_n[n] + name + ";\n";
#endif
            if (n == 4) return e.Type == D3DDECLTYPE_D3DCOLOR ? name + ".zyxw" : name;
            return "F4(" + name + (n == 1 ? ", 0.0, 0.0, 1.0)" : n == 2 ? ", 0.0, 1.0)" : ", 1.0)");
        }
        return "";
    };
    const DWORD outs = mode ? 0 : code->texcoords, color_outs = mode ? 0 : code->colors;
    for (int i = 0; i < 8; ++i) if ((outs | l.texcoords) >> i & 1) load += "F4 oT" + number(i) + " = S4(0.0);\n";
    for (int i = 0; i < 2; ++i) if ((color_outs | l.colors) >> i & 1) load += "F4 oD" + number(i) + " = S4(" + (mode && !i ? "1.0" : "0.0") + ");\n";
    load += "F4 oPos = S4(0.0);\nF4 oFog = S4(1.0);\nF4 oPts = S4(1.0);\n";
    if (mode == 0) {
        for (const xr_d3d_shader::input& in : code->inputs) {
            const std::string e = element(in.usage);
            load += "F4 v" + number(in.reg) + " = " + (e.empty() ? "F4(0.0, 0.0, 0.0, 1.0)" : e) + ";\n";
        }
        body = code->body;
    } else {
        for (int i = 0; i < 8; ++i) {
            const std::string e = l.texcoords >> i & 1 ? element("texcoord" + number(i)) : "";
            if (!e.empty()) body += "oT" + number(i) + " = " + e + ";\n";
        }
        for (int i = 0; i < 2; ++i) {
            const std::string e = l.colors >> i & 1 ? element("color" + number(i)) : "";
            if (!e.empty()) body += "oD" + number(i) + " = " + e + ";\n";
        }
        const std::string e = element(mode == 1 ? "positiont0" : "position0");
        body += "F4 p = " + (e.empty() ? "S4(0.0)" : e) + ";\n";
        if (mode == 1)
            body += "float w = p.w > 0.0 ? 1.0 / p.w : 1.0;\noPos = F4((p.x * area.x + area.z) * w, (p.y * area.y + area.w) * w, p.z * w, w);\n";
        else
            body += "oPos = F4(dot(p, ff[0]), dot(p, ff[1]), dot(p, ff[2]), dot(p, ff[3]));\n";
    }
    const int constants = mode ? 0 : code->constants;
    std::string text = header;
#ifdef __vita__
    text += "void main(" + attributes + (attributes.empty() ? "" : ", ") + "uniform float4 fix";
    if (constants) text += ", uniform float4 vc[" + number(constants) + "]";
    if (!mode && code->ground) text += ", uniform float4 shift";
    if (mode == 1) text += ", uniform float4 area";
    if (mode == 2) text += ", uniform float4 ff[4]";
    text += ", out float4 x_pos : POSITION" + varyings(l, true) + ")\n{\n";
#else
    text += attributes + "uniform vec4 fix;\n";
    if (constants) text += "uniform vec4 vc[" + number(constants) + "];\n";
    if (!mode && code->ground) text += "uniform vec4 shift;\n";
    if (mode == 1) text += "uniform vec4 area;\n";
    if (mode == 2) text += "uniform vec4 ff[4];\n";
    text += varyings(l, true) + "#define x_pos gl_Position\nvoid main()\n{\n";
#endif
    text += load + body + "x_pos = F4(oPos.xy * fix.xy + fix.zw * oPos.w, oPos.z * 2.0 - oPos.w, oPos.w);\n";
    if (!mode && code->ground) text += "oT2.xy = oT2.xy - shift.xy;\n";
    for (int i = 0; i < 8; ++i) if (l.texcoords >> i & 1) text += "x_t" + number(i) + " = oT" + number(i) + ";\n";
    for (int i = 0; i < 2; ++i) if (l.colors >> i & 1) text += "x_d" + number(i) + " = clamp(oD" + number(i) + ", 0.0, 1.0);\n";
    if (l.fog) text += "x_fog = clamp(oFog.xxxx, 0.0, 1.0);\n";
    return compile(VERTEX, text + "}\n", "vertex");
}

// Fixed-function texture stages: what of their states a pixel shader depends on, and that as its body.
namespace {
enum { COP, CARG1, CARG2, AOP, AARG1, AARG2, FROM, TARGET, STAGE };  // TARGET: the GL kind of texture that is set, or 0
}
static UINT read_stages(const xr_d3d_states& s, DWORD out[TEXTURES][STAGE]) {
    static const int used[] = {D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1, D3DTSS_ALPHAARG2, D3DTSS_TEXCOORDINDEX};
    UINT n = 0;
    for (; n < TEXTURES && s.stage[n][D3DTSS_COLOROP] != D3DTOP_DISABLE && s.stage[n][D3DTSS_COLOROP]; ++n) {
        for (int i = 0; i < TARGET; ++i) out[n][i] = s.stage[n][used[i]];
        out[n][TARGET] = s.texture[n] ? texture_target(s.texture[n]) : 0;
    }
    return n;
}
static std::string stages(const DWORD stage[TEXTURES][STAGE], UINT count, DWORD& texcoords, DWORD& samplers) {
    std::string t = "F4 cur = x_d0;\nF4 tex = S4(1.0);\nF4 col = S4(0.0);\nF4 a = S4(0.0);\nF4 b = S4(0.0);\n";
    for (UINT i = 0; i < count; ++i) {
        const DWORD* g = stage[i];
        auto reads = [](DWORD op, DWORD a1, DWORD a2) {
            const bool one = (a1 & 15) == D3DTA_TEXTURE, two = (a2 & 15) == D3DTA_TEXTURE;
            return op == D3DTOP_SELECTARG1 ? one : op == D3DTOP_SELECTARG2 ? two : one || two || op == D3DTOP_BLENDTEXTUREALPHA;
        };
        if (g[TARGET] && (reads(g[COP], g[CARG1], g[CARG2])
                             || reads(g[AOP], g[AARG1], g[AARG2]))) {
            const DWORD from = g[FROM] & 7;
            if (g[FROM] > 7) once("generated texture coordinates", g[FROM]);
            const bool cube = g[TARGET] == GL_TEXTURE_CUBE_MAP;
            texcoords |= 1 << from;
            samplers |= (cube ? 2 : 1) << i * 2;
            t += "tex = " + std::string(cube ? "TEXCube(s" : "TEX2D(s") + number(i) + ", x_t" + number(from) + (cube ? ".xyz" : ".xy") + ");\n";
        }
        auto argument = [](DWORD a) {
            static const char* const names[] = {"x_d0", "cur", "tex", "factor", "S4(0.0)", "S4(0.0)"};
            std::string e = names[std::min(a & 15, DWORD(5))];
            if (a & D3DTA_ALPHAREPLICATE) e += ".wwww";
            return a & D3DTA_COMPLEMENT ? "(S4(1.0) - " + e + ")" : e;
        };
        auto operation = [](DWORD op) -> std::string {
            switch (op) {
            case D3DTOP_SELECTARG1: return "a";
            case D3DTOP_SELECTARG2: return "b";
            case D3DTOP_MODULATE: return "a * b";
            case D3DTOP_MODULATE2X: return "a * b * 2.0";
            case D3DTOP_MODULATE4X: return "a * b * 4.0";
            case D3DTOP_ADD: return "a + b";
            case D3DTOP_ADDSIGNED: return "a + b - S4(0.5)";
            case D3DTOP_ADDSIGNED2X: return "(a + b - S4(0.5)) * 2.0";
            case D3DTOP_SUBTRACT: return "a - b";
            case D3DTOP_ADDSMOOTH: return "a + b - a * b";
            case D3DTOP_BLENDDIFFUSEALPHA: return "mix(b, a, x_d0.wwww)";
            case D3DTOP_BLENDTEXTUREALPHA: return "mix(b, a, tex.wwww)";
            default: once("texture operation", op); return "a";
            }
        };
        t += "a = " + argument(g[CARG1]) + ";\nb = " + argument(g[CARG2]) + ";\n";
        t += "col = clamp(" + operation(g[COP]) + ", 0.0, 1.0);\n";
        if (g[AOP] == D3DTOP_DISABLE) t += "col.w = cur.w;\n";
        else {
            t += "a = " + argument(g[AARG1]) + ";\nb = " + argument(g[AARG2]) + ";\n";
            t += "col.w = clamp(" + operation(g[AOP]) + ", 0.0, 1.0).w;\n";
        }
        t += "cur = col;\n";
    }
    return t + "oC0 = cur;\n";
}

static GLuint pixel_shader(xr_d3d_shader* code, const std::string& fixed, DWORD samplers, const linkage& l, DWORD alpha_func, DWORD projected, bool dither) {
#ifdef __vita__
    const std::string lead = ", uniform ", tail = "";
#else
    const std::string lead = "uniform ", tail = ";\n";
#endif
    const bool half = half_numbers();
    const std::string wide = half ? "W4 " : "F4 ";
    std::string uniforms;
    for (int i = 0; i < 16; ++i) {
        std::string kind = code ? code->samplers[i] : i < 8 && samplers >> i * 2 & 3 ? (samplers >> i * 2 & 2 ? "Cube" : "2D") : "";
        if (kind.empty()) continue;
#ifdef __vita__
        if (kind == "Cube") kind = "CUBE";
#endif
        uniforms += lead + "sampler" + kind + " s" + number(i) + tail;
    }
    if (code && code->constants) uniforms += lead + wide + "pc[" + number(code->constants) + "]" + tail;
    if (!code) uniforms += lead + wide + "factor" + tail;
    if (l.fog) uniforms += lead + wide + "fog_color" + tail;
    if (alpha_func) uniforms += lead + "float alpha_ref" + tail;
    std::string text = half ? half_header : header;
#ifdef __vita__
    text += "void main(out float4 x_out : COLOR" + std::string(dither ? ", float4 x_at : WPOS" : "") + varyings(l, false, half) + uniforms + ")\n{\n";
#else
    text += varyings(l, false) + uniforms + (numbered() ? "uniform vec4 piece_id;\n#define x_out gl_FragData[0]\n" : "#define x_out gl_FragColor\n") + "void main()\n{\n";
    if (numbered()) text += "gl_FragData[1] = piece_id;\n";
#endif
    text += "F4 oC0 = S4(0.0);\n";
    if (code) {
        for (int i = 0; i < 8; ++i) if (code->texcoords >> i & 1) text += wide + "t" + number(i) + " = x_t" + number(i) + ";\n";
        for (int i = 0; i < 4; ++i) if (code->texcoords & projected & 1 << i) text += "t" + number(i) + ".xyz = t" + number(i) + ".xyz / t" + number(i) + ".w;\n";
        for (int i = 0; i < 2; ++i) if (code->colors >> i & 1) text += "F4 v" + number(i) + " = x_d" + number(i) + ";\n";
        text += half ? in_half(code->body) : code->body;
    } else if (half) {
        std::string t = fixed;
        for (size_t k = t.find("factor"); k != std::string::npos; k = t.find("factor", k + 10)) t.replace(k, 6, "F4(factor)");
        text += t;
    } else
        text += fixed;
    switch (alpha_func) {  // the reference already lies between two 8-bit values
    case 0: break;
    case D3DCMP_NEVER: text += "discard;\n"; break;
    case D3DCMP_GREATER: case D3DCMP_GREATEREQUAL: text += "if (oC0.w < alpha_ref) discard;\n"; break;
    case D3DCMP_LESS: case D3DCMP_LESSEQUAL: text += "if (oC0.w > alpha_ref) discard;\n"; break;
    case D3DCMP_EQUAL: text += "if (abs(oC0.w - alpha_ref) > 0.002) discard;\n"; break;
    default: text += "if (abs(oC0.w - alpha_ref) < 0.002) discard;\n"; break;
    }
    // The colour multiplies the picture, so 1 leaves a pixel as it is. The vertices' w tells how many of 16 in a 4 x 4 pattern change
    if (dither) {
#ifndef __vita__
        text += "vec4 x_at = gl_FragCoord;\n";
#endif
        text += float_n[2] + std::string("x_p = floor(x_at.xy), x_q = floor(x_p * 0.5);\n"
                "float x_b = fract(x_q.x * 0.5 + x_q.y * x_q.y * 0.75) * 0.25 + fract(x_p.x * 0.5 + x_p.y * x_p.y * 0.75);\n"
                "if (x_d0.w < x_b + 0.03) oC0 = S4(1.0);\n");
    }
    if (l.fog) text += std::string("oC0.xyz = mix(") + (half ? "F4(fog_color)" : "fog_color") + ".xyz, oC0.xyz, x_fog.x);\n";
    return compile(PIXEL, text + "x_out = oC0;\n}\n", "pixel");
}

// All that makes a program differ from the others.
namespace {
struct recipe {
    u64_t vs, ps;  // the texts of the game's shaders, or 0
    DWORD mode, alpha, fog, projected, dither, none;  // none: always 0. It keeps the keys, and so the compiled shaders that are there already
    UINT stages;
    DWORD stage[TEXTURES][STAGE];  // without a pixel shader
    u64_t added() const { return hash(hash(hash(hash(hash(SEED, alpha), fog), projected), dither), none); }
    u64_t fixed() const {
        u64_t h = SEED;
        for (UINT i = 0; i < stages; ++i)
            for (DWORD w : stage[i]) h = hash(h, w);
        return h;
    }
    u64_t key(const IDirect3DVertexDeclaration9& d) const {
        return hash(hash(hash(hash(added(), ps ? ps : fixed()), mode ? mode : vs), d.key), ps != 0);
    }
};
}
static program* build_program(const recipe& r, xr_d3d_shader* vs, xr_d3d_shader* ps, const IDirect3DVertexDeclaration9& d);
static void keep_recipe(u64_t key, const recipe& r, const IDirect3DVertexDeclaration9& d, float ms);

static program* find_program(const xr_d3d_states& s) {
    if (!s.declaration) return 0;
    const IDirect3DVertexDeclaration9& d = *s.declaration;
    xr_d3d_shader* vs = s.vs ? s.vs->code : 0;
    xr_d3d_shader* ps = s.ps ? s.ps->code : 0;
    if ((s.vs && !vs && !d.transformed) || (s.ps && !ps)) {
        once("shader without translation", 0);
        return 0;
    }
    recipe r;
    r.mode = d.transformed ? 1 : vs ? 0 : 2;
    r.vs = r.mode ? 0 : vs->key;
    r.ps = ps ? ps->key : 0;
    r.alpha = s.render[D3DRS_ALPHATESTENABLE] && s.render[D3DRS_ALPHAFUNC] != D3DCMP_ALWAYS ? s.render[D3DRS_ALPHAFUNC] : 0;
    r.fog = s.render[D3DRS_FOGENABLE] && r.mode == 0 && vs->fog;
    r.projected = 0;  // the game's pixel shaders are of version 1, where this is a state. Stages they do not read keep it from earlier draws
    for (UINT i = 0; i < 4 && ps; ++i) r.projected |= (s.stage[i][D3DTSS_TEXTURETRANSFORMFLAGS] & D3DTTFF_PROJECTED ? 1u : 0u) << i;
    if (ps) r.projected &= ps->texcoords;
    r.dither = s.render[D3DRS_DITHERENABLE] == 2 && (ps ? ps->colors & 1 : true);  // the game's is 1: no effect with 8 bits. 2 is ours
    r.none = 0;
    r.stages = ps ? 0 : read_stages(s, r.stage);
    u64_t key = r.key(d);
#ifdef __vita__
    if (wide_colors) key = ~key;  // "wide 1" in now.txt changes it while the game runs
#endif
    program*& p = programs[key];
    if (p) return p;
    LARGE_INTEGER from, to, second;
    QueryPerformanceCounter(&from);
    p = build_program(r, vs, ps, d);
    QueryPerformanceCounter(&to);
    QueryPerformanceFrequency(&second);
    keep_recipe(key, r, d, float(to.QuadPart - from.QuadPart) * 1000.f / float(second.QuadPart));
    return p;
}

static program* build_program(const recipe& r, xr_d3d_shader* vs, xr_d3d_shader* ps, const IDirect3DVertexDeclaration9& d) {
    std::string fixed;
    DWORD texcoords = 0, samplers = 0;
    const int mode = r.mode;
    if (!ps) fixed = stages(r.stage, r.stages, texcoords, samplers);
    const linkage l = {ps ? ps->texcoords : texcoords, ps ? ps->colors : 1, r.fog != 0};
    const u64_t vertex_key = hash(hash(hash(hash(hash(d.key, l.texcoords), l.colors), l.fog), mode), r.none);
    GLuint& v = gl_shaders[hash(hash(vertex_key, r.vs), VERTEX)];
    if (!v) v = vertex_shader(vs, mode, d, l);
    const unsigned long long slow = xr_slow_now();
    GLuint& f = gl_shaders[hash(hash(r.added(), ps ? ps->key : r.fixed()), hash(PIXEL, ps != 0))];
    if (!f) f = pixel_shader(ps, fixed, samplers, l, r.alpha, r.projected, r.dither != 0);

    program* p;
    p = new program;
    p->name = glCreateProgram();
    glAttachShader(p->name, v);
    glAttachShader(p->name, f);
    std::vector<std::string> names;
    for (UINT i = 0; i + 1 < d.count; ++i) {
        const std::string name = std::string("a_") + usage_name[d.elements[i].Usage] + number(d.elements[i].UsageIndex);
        glBindAttribLocation(p->name, i, name.c_str());
        names.push_back(name);
    }
    glLinkProgram(p->name);
    GLint good = 0;
    glGetProgramiv(p->name, GL_LINK_STATUS, &good);
    xr_slow_since("shader", "a new pair", slow);
    if (!good) {
        static char log[2048];
        GLsizei n = 0;
        glGetProgramInfoLog(p->name, sizeof log - 1, &n, log);
        log[n] = 0;
        Msg("! [gl] program does not link: %s", log);
    }
    for (UINT i = 0; i < names.size(); ++i) {
        const program::attribute a = {glGetAttribLocation(p->name, names[i].c_str()), int(i)};
        if (a.location >= 0 && !d.elements[i].Stream) p->attributes.push_back(a);
    }
    glUseProgram(p->name);
    current = p;
    auto at = [&](const char* name) { return glGetUniformLocation(p->name, name); };
    p->vc = at("vc");
    p->pc = at("pc");
    p->fix = at("fix");
    p->area = at("area");
    p->ff = at("ff");
    p->fog_color = at("fog_color");
    p->alpha_ref = at("alpha_ref");
    p->factor = at("factor");
    p->shift = !mode && vs && vs->ground ? at("shift") : -1;
    p->vcount = vs && !mode ? vs->constants : 0;
    p->pcount = ps ? ps->constants : 0;
    p->vversion = p->pversion = 0;
    memset(p->have_fix, 0xff, sizeof p->have_fix);  // no numbers, so nothing is equal
    memset(p->have_area, 0xff, sizeof p->have_area);
    memset(p->have_fog, 0xff, sizeof p->have_fog);
    memset(p->have_factor, 0xff, sizeof p->have_factor);
    memset(p->have_shift, 0xff, sizeof p->have_shift);
    memset(&p->have_ref, 0xff, 4);
    for (int i = 0; i < 16; ++i) {
        const std::string name = "s" + number(i);
        const GLint u = at(name.c_str());
        if (u >= 0) glUniform1i(u, i);
    }
    return p;
}

// The programs are built while a level loads, not when something first needs them, which stops the game: on the console a shader takes a
// third of a second or more to compile. A program does not follow from the game's data alone (states and vertex formats matter too), so
// what each one needs is written down when it is first drawn with. "shaders/programs.txt" comes with the game: the programs of many test
// runs. The game adds those that are missing there (a mod's, say) to its own list and has them the next time.
static const char* const own_programs = "userdata/programs.txt";
static std::vector<std::string> program_lines;
static std::map<u64_t, bool> program_listed;
static void read_programs() {
    static bool done;
    if (done) return;
    done = true;
    const std::string files[] = {std::string(xr_shader_folder) + "/programs.txt", own_programs};
    for (const std::string& name : files)
        if (FILE* f = fopen(name.c_str(), "rb")) {
            static char line[2048];
            while (fgets(line, sizeof line, f)) {
                const u64_t key = strtoull(line, 0, 16);
                if (!key || !strchr(line, '\n') || program_listed[key]) continue;  // or cut off: the game was closed while writing
                program_listed[key] = true;
                program_lines.push_back(line);
            }
            fclose(f);
        }
}
static void keep_recipe(u64_t key, const recipe& r, const IDirect3DVertexDeclaration9& d, float ms) {
    read_programs();
    bool& listed = program_listed[key];
    Msg("* [gl] program %016llx made when needed, %.0f ms%s", key, ms, listed ? "" : ", not listed before");
    if (listed) return;
    listed = true;
    char t[64];
    snprintf(t, sizeof t, "%016llx %016llx %016llx", key, r.vs, r.ps);
    std::string line = t;
    auto add = [&](DWORD n) {
        snprintf(t, sizeof t, " %x", unsigned(n));
        line += t;
    };
    for (DWORD n : {r.mode, r.alpha, r.fog, r.projected, r.dither, r.none, DWORD(r.stages)}) add(n);
    for (UINT i = 0; i < r.stages; ++i)
        for (DWORD n : r.stage[i]) add(n);
    add(d.count - 1);
    for (UINT i = 0; i + 1 < d.count; ++i)
        for (DWORD n : {DWORD(d.elements[i].Stream), DWORD(d.elements[i].Type), DWORD(d.elements[i].Usage), DWORD(d.elements[i].UsageIndex)}) add(n);
    if (FILE* f = fopen(own_programs, "ab")) {
        fputs((line + '\n').c_str(), f);
        fclose(f);
    }
}
static bool read_recipe(const std::string& line, u64_t& key, recipe& r, D3DVERTEXELEMENT9* elements) {
    const char* p = line.c_str();
    bool good = true;
    auto next = [&](u64_t most) -> u64_t {
        char* end;
        const u64_t n = strtoull(p, &end, 16);
        good &= end != p && n <= most;
        p = end;
        return good ? n : 0;
    };
    key = next(~0ull), r.vs = next(~0ull), r.ps = next(~0ull);
    for (DWORD* n : {&r.mode, &r.alpha, &r.fog, &r.projected, &r.dither, &r.none}) *n = DWORD(next(15));
    r.stages = UINT(next(TEXTURES));
    for (UINT i = 0; i < r.stages; ++i)
        for (DWORD& n : r.stage[i]) n = DWORD(next(~0u));
    const UINT count = UINT(next(MAX_FVF_DECL_SIZE - 1));
    for (UINT i = 0; i < count; ++i) {
        D3DVERTEXELEMENT9 e = {};
        e.Stream = WORD(next(15)), e.Type = BYTE(next(sizeof components - 2));
        e.Usage = BYTE(next(sizeof usage_name / sizeof *usage_name - 1)), e.UsageIndex = BYTE(next(15));
        elements[i] = e;
    }
    const D3DVERTEXELEMENT9 end = D3DDECL_END();
    elements[count] = end;
    return good && !r.none && r.mode < 3 && (r.mode == 0) == (r.vs != 0);
}
void xr_gl_programs(IDirect3DDevice9* device, void (*progress)(unsigned done, unsigned all)) {
    static bool done;
    if (done || !xr_gl_on) return;
    done = true;
    xr_draw_core_stop();  // there is nothing to win here, and the game's own thread has the stack a compiler wants
    LARGE_INTEGER from, to, second;
    QueryPerformanceCounter(&from);
    read_programs();
    std::map<u64_t, xr_d3d_shader*> texts;
    // The converter makes the shaders from the player's copy of the game and puts them into the data's "shaders"; the program has at most the list
    for (const std::string from : {std::string(xr_shader_folder), std::string("shaders")}) {
        _finddata_t file;
        const intptr_t folder = _findfirst((from + "/*.*").c_str(), &file);
        if (folder == -1) continue;
        do {
            const std::string name = file.name;
            FILE* f = name.size() > 4 && name.compare(name.size() - 4, 4, ".shd") == 0 ? fopen((from + '/' + name).c_str(), "rb") : 0;
            if (!f) continue;
            std::vector<DWORD> code(file.size / 4 + 2);  // ends with a zero
            const size_t got = fread(code.data(), 1, file.size, f);
            fclose(f);
            xr_d3d_shader* s = got == size_t(file.size) && got > 8 ? parse_shader(code.data()) : 0;
            if (!s) continue;
            xr_d3d_shader*& have = texts[s->key];
            if (have) delete s; else have = s;
        } while (_findnext(folder, &file) == 0);
        _findclose(folder);
        if (from == "shaders") break;  // both are the same folder on a PC
    }
    unsigned made = 0, had = 0, old = 0;
    for (size_t i = 0; i < program_lines.size(); ++i) {
        if (progress) progress(unsigned(i), unsigned(program_lines.size()));
        u64_t key;
        recipe r;
        D3DVERTEXELEMENT9 elements[MAX_FVF_DECL_SIZE];
        IDirect3DVertexDeclaration9* d = 0;
        const bool good = read_recipe(program_lines[i], key, r, elements) && SUCCEEDED(device->CreateVertexDeclaration(elements, &d));
        auto vs = texts.find(r.vs), ps = texts.find(r.ps);
        if (!good || r.key(*d) != key || (r.vs && vs == texts.end()) || (r.ps && ps == texts.end())) ++old;  // for other shaders than these
        else if (programs.count(key)) ++had;
        else {
#ifdef __vita__
            if (wide_colors) key = ~key;
#endif
            programs[key] = build_program(r, r.vs ? vs->second : 0, r.ps ? ps->second : 0, *d);
            ++made;
        }
        if (d) d->Release();
    }
    for (auto& s : texts) delete s.second;
    std::vector<std::string>().swap(program_lines);
    changed |= PROGRAM;
    ++gl_changes;
    QueryPerformanceCounter(&to);
    QueryPerformanceFrequency(&second);
    Msg("* [gl] %u programs made while loading in %.1f s, %u were there, %u lines do not fit these shaders", made,
        float(to.QuadPart - from.QuadPart) / float(second.QuadPart), had, old);
#ifdef __vita__
    Msg("* [gl] shaders: %u came with the game, %u did not", shaders_packed.used, shaders_packed.compiled);
    shaders_packed.forget();
#endif
}

#ifndef __vita__
// For tests: logs one pass of the game's shaders, and with how many programs (vertex formats) it is listed.
void xr_gl_pass(IDirect3DVertexShader9* vs, IDirect3DPixelShader9* ps, const IDirect3DStateBlock9* state, const char* about) {
    DWORD alpha_on = 0, func = D3DCMP_GREATER, fog = 0, projected = 0;  // the function is set once, by Device_create.cpp
    for (UINT i = 0; i < state->count; ++i) {
        const IDirect3DStateBlock9::entry& e = state->entries[i];
        if (e.kind == 0 && e.state == D3DRS_ALPHATESTENABLE) alpha_on = e.value;
        if (e.kind == 0 && e.state == D3DRS_ALPHAFUNC) func = e.value;
        if (e.kind == 0 && e.state == D3DRS_FOGENABLE) fog = e.value;
        if (e.kind == 1 && e.state == D3DTSS_TEXTURETRANSFORMFLAGS && e.index < 4 && e.value & D3DTTFF_PROJECTED) projected |= 1 << e.index;
    }
    const u64_t v = vs && vs->code ? vs->code->key : 0, p = ps && ps->code ? ps->code->key : 0;
    std::string fixed;  // the stages without a pixel shader: stage.state=value
    char one[32];
    for (UINT i = 0; i < state->count && !p; ++i)
        if (state->entries[i].kind == 1 && state->entries[i].state != D3DTSS_TEXTURETRANSFORMFLAGS) {
            snprintf(one, sizeof one, "%u.%u=%x ", unsigned(state->entries[i].index), unsigned(state->entries[i].state), unsigned(state->entries[i].value));
            fixed += one;
        }
    if (!p) Msg("[fixed] %x: %s| %s", unsigned(alpha_on ? func : 0), fixed.c_str(), about);
    Msg("[pass] %016llx %016llx %x %x %x: %s", v, p, unsigned(alpha_on && func != D3DCMP_ALWAYS ? func : 0), unsigned(fog && v && vs->code->fog),
        unsigned(p ? projected & ps->code->texcoords : 0), about);
}
#endif

// --- Drawing
static GLenum compare(DWORD f) { return GL_NEVER + (f ? f - 1 : 7); }  // both count never, less, equal, ... always
static GLenum blend_factor(DWORD b) {
    static const GLenum f[] = {GL_ONE, GL_ZERO, GL_ONE, GL_SRC_COLOR, GL_ONE_MINUS_SRC_COLOR, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA,
                               GL_ONE_MINUS_DST_ALPHA, GL_DST_COLOR, GL_ONE_MINUS_DST_COLOR, GL_SRC_ALPHA_SATURATE};
    return f[b < 12 ? b : 0];
}
static GLenum stencil_operation(DWORD o) {
    static const GLenum f[] = {GL_KEEP, GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR, GL_INVERT, GL_INCR_WRAP, GL_DECR_WRAP};
    return f[o < 9 ? o : 0];
}
static float as_float(DWORD v) { float f; memcpy(&f, &v, 4); return f; }
static void color_vector(DWORD c, float* out) {
    out[0] = (c >> 16 & 255) / 255.f;
    out[1] = (c >> 8 & 255) / 255.f;
    out[2] = (c & 255) / 255.f;
    out[3] = (c >> 24) / 255.f;
}

// "draw_times 1": how long each step of the draw calls takes
static unsigned long long step_ticks[8], step_at;
static unsigned step_count, kinds[8], windows;
static inline void step(int finished) {
    if (!xr_draw_times) return;
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    if (finished >= 0) step_ticks[finished] += t.QuadPart - step_at;
    step_at = t.QuadPart;
}
void xr_draw_times_show(float frames) {
    xr_draw_core_show(frames);
    char stream[300];
    xr_stream_show(stream, sizeof stream);
    if (stream[0]) Msg("%s", stream);
    if (!xr_draw_here()) return xr_on_gl([&] { xr_draw_times_show(frames); });
    if (!xr_draw_times || !step_count) return;
    static const char* const names[] = {"target", "shaders", "states", "constants", "textures", "vertices", "draw"};
    for (int i = 0; i < 7; ++i) Msg("* [step] %.2f ms a frame, %.1f us a draw: %s", step_ticks[i] / 1000.f / frames, step_ticks[i] / float(step_count), names[i]);
    Msg("* [step] indexed draws a frame: %.0f in full (%.0f other shaders, %.0f other states, %.0f other vertices), %.0f with other textures, %.0f the same but for the piece (%.0f of them without new constants, %.0f of those follow the last)",
        kinds[0] / frames, kinds[3] / frames, kinds[4] / frames, kinds[5] / frames, kinds[1] / frames, kinds[2] / frames, kinds[6] / frames, kinds[7] / frames);
    if (windows) Msg("* [step] %.0f times a frame the vertices begin elsewhere", windows / frames);
    windows = 0;
    memset(kinds, 0, sizeof kinds);
    memset(step_ticks, 0, sizeof step_ticks);
    step_count = 0;
}
static program* found_program() { return pointers.p; }  // of the draw that was just prepared
static void apply_states(xr_d3d_states& s, const D3DVIEWPORT9& v) {
    const DWORD* r = s.render;
    if (gl.vx != v.X || gl.vy != v.Y || gl.vw != v.Width || gl.vh != v.Height) {
        gl.vx = v.X, gl.vy = v.Y, gl.vw = v.Width, gl.vh = v.Height;
        glViewport(v.X, gl_y(s, v.Y, v.Height), v.Width, v.Height);
        touch();
    }
    DWORD z[2];
    memcpy(z, &v.MinZ, 8);
    if (gl.z0 != z[0] || gl.z1 != z[1]) {
        gl.z0 = z[0], gl.z1 = z[1];
        glDepthRangef(v.MinZ, v.MaxZ);
        touch();
    }
    static const RECT corner = {0, 0, 32, 32};
    if (xr_gl_small) set_scissor(s, true, corner);
    else if (xr_gl_cut && (v.Width != s.target->desc.Width || v.Height != s.target->desc.Height)) {
        // Direct3D draws nothing outside of the viewport, the Vita's chip does: the floor under one thing in the light projector's texture ran into the squares
        // of others, so that a box in a dark railway car was lit by the sun (2026-12-25)
        RECT cut = {LONG(v.X), LONG(v.Y), LONG(v.X + v.Width), LONG(v.Y + v.Height)};
        if (r[D3DRS_SCISSORTESTENABLE]) {
            cut.left = std::max(cut.left, s.scissor.left), cut.top = std::max(cut.top, s.scissor.top);
            cut.right = std::min(cut.right, s.scissor.right), cut.bottom = std::min(cut.bottom, s.scissor.bottom);
        }
        set_scissor(s, true, cut);
    } else set_scissor(s, r[D3DRS_SCISSORTESTENABLE] != 0, s.scissor);
    enable(GL_DEPTH_TEST, gl.depth_test, r[D3DRS_ZENABLE] && s.depth);
    if (set(gl.depth_write, r[D3DRS_ZWRITEENABLE] != 0)) glDepthMask(gl.depth_write != 0);
    if (set(gl.depth_func, r[D3DRS_ZFUNC])) glDepthFunc(compare(r[D3DRS_ZFUNC]));
    if (set(gl.front, flipped(s))) glFrontFace(flipped(s) ? GL_CCW : GL_CW);
    if (set(gl.cull, r[D3DRS_CULLMODE])) {
        if (r[D3DRS_CULLMODE] <= D3DCULL_NONE) glDisable(GL_CULL_FACE);
        else {
            glEnable(GL_CULL_FACE);
            glCullFace(r[D3DRS_CULLMODE] == D3DCULL_CCW ? GL_BACK : GL_FRONT);
        }
    }
    enable(GL_BLEND, gl.blend, r[D3DRS_ALPHABLENDENABLE] != 0);
    if (gl.blend && (gl.src != r[D3DRS_SRCBLEND] || gl.dst != r[D3DRS_DESTBLEND])) {
        gl.src = r[D3DRS_SRCBLEND], gl.dst = r[D3DRS_DESTBLEND];
        glBlendFunc(blend_factor(gl.src), blend_factor(gl.dst));
        touch();
    }
    if (gl.blend && set(gl.op, r[D3DRS_BLENDOP])) {
        static const GLenum f[] = {GL_FUNC_ADD, GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX};
        glBlendEquation(f[gl.op < 6 ? gl.op : 0]);
    }
    if (set(gl.color, r[D3DRS_COLORWRITEENABLE] & 15)) glColorMask(gl.color & 1, gl.color >> 1 & 1, gl.color >> 2 & 1, gl.color >> 3 & 1);
    if (gl.bias != r[D3DRS_DEPTHBIAS] || gl.slope != r[D3DRS_SLOPESCALEDEPTHBIAS]) {
        gl.bias = r[D3DRS_DEPTHBIAS], gl.slope = r[D3DRS_SLOPESCALEDEPTHBIAS];
        touch();
        if (gl.bias || gl.slope) {
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(as_float(gl.slope), as_float(gl.bias) * 16777216.f);
        } else
            glDisable(GL_POLYGON_OFFSET_FILL);
    }
    enable(GL_STENCIL_TEST, gl.stencil, r[D3DRS_STENCILENABLE] != 0);
    if (!gl.stencil) return;
    if (memcmp(gl.stencil_func, &r[D3DRS_STENCILFUNC], 12)) {  // function, reference, mask
        memcpy(gl.stencil_func, &r[D3DRS_STENCILFUNC], 12);
        touch();
        glStencilFunc(compare(r[D3DRS_STENCILFUNC]), r[D3DRS_STENCILREF], r[D3DRS_STENCILMASK]);
    }
    if (memcmp(gl.stencil_op, &r[D3DRS_STENCILFAIL], 12)) {  // fail, depth fail, pass
        memcpy(gl.stencil_op, &r[D3DRS_STENCILFAIL], 12);
        touch();
        glStencilOp(stencil_operation(r[D3DRS_STENCILFAIL]), stencil_operation(r[D3DRS_STENCILZFAIL]), stencil_operation(r[D3DRS_STENCILPASS]));
    }
    if (set(gl.stencil_write, r[D3DRS_STENCILWRITEMASK])) glStencilMask(gl.stencil_write);
}

static void uniform(GLint location, float* have, const float* want) {
    if (!memcmp(have, want, 16) && xr_draw_mode != 1) return;
    memcpy(have, want, 16);
    glUniform4fv(location, 1, want);
}
static void apply_constants(program* p, xr_d3d_states& s, const D3DVIEWPORT9& v, unsigned change) {
    if (current != p) {
        glUseProgram(p->name);
        current = p;
    }
    last.constants = (p->vc >= 0 && p->vversion != s.vversion) || (p->pc >= 0 && p->pversion != s.pversion);
    if (p->vc >= 0 && p->vversion != s.vversion) {
        p->vversion = s.vversion;
        glUniform4fv(p->vc, p->vcount, s.vconst[0]);
    }
    if (p->pc >= 0 && p->pversion != s.pversion) {
        p->pversion = s.pversion;
        glUniform4fv(p->pc, p->pcount, s.pconst[0]);
    }
    if (p->shift >= 0) {
        float shift[4];
        ground_shift(s, shift);
        last.constants |= memcmp(p->have_shift, shift, 16) != 0;
        uniform(p->shift, p->have_shift, shift);
    }
    if (!change) return;
    // Direct3D's pixel centres are half a pixel off from GL's
    // (a 64th of a pixel less downwards: an edge exactly on the first row's centres has to take that row in)
    const float up = flipped(s) ? -1.f : 1.f, fix[] = {1, up, 1.f / v.Width, -up * (1 - 1 / 32.f) / v.Height};
    uniform(p->fix, p->have_fix, fix);
    if (p->area >= 0) {
        const float area[] = {2.f / v.Width, -2.f / v.Height, -1 - 2.f * v.X / v.Width, 1 + 2.f * v.Y / v.Height};
        uniform(p->area, p->have_area, area);
    }
    if (p->ff >= 0) {
        float m[4][4], t[4][4];
        auto product = [](const float a[4][4], const float b[4][4], float out[4][4]) {
            for (int i = 0; i < 4; ++i)
                for (int k = 0; k < 4; ++k) {
                    out[i][k] = 0;
                    for (int n = 0; n < 4; ++n) out[i][k] += a[i][n] * b[n][k];
                }
        };
        product(s.world.m, s.view.m, t);
        product(t, s.projection.m, m);
        for (int i = 0; i < 4; ++i) for (int k = 0; k < 4; ++k) t[k][i] = m[i][k];
        glUniform4fv(p->ff, 4, t[0]);
    }
    const DWORD* r = s.render;
    float c[4];
    if (p->fog_color >= 0) {
        color_vector(r[D3DRS_FOGCOLOR], c);
        uniform(p->fog_color, p->have_fog, c);
    }
    if (p->factor >= 0) {
        color_vector(r[D3DRS_TEXTUREFACTOR], c);
        uniform(p->factor, p->have_factor, c);
    }
    if (p->alpha_ref >= 0) {
        const DWORD f = r[D3DRS_ALPHAFUNC];
        const float step = f == D3DCMP_GREATER || f == D3DCMP_LESSEQUAL ? 0.5f : f == D3DCMP_GREATEREQUAL || f == D3DCMP_LESS ? -0.5f : 0.f;
        const float ref = (float(r[D3DRS_ALPHAREF] & 255) + step) / 255.f;
        if (p->have_ref != ref || xr_draw_mode == 1) glUniform1f(p->alpha_ref, p->have_ref = ref);
    }
}

// vertices: 0 for the buffer that is set, else the caller's memory.
#ifndef __vita__
static UINT log_vertex;
#endif
static bool prepare(xr_d3d_states& s, const void* vertices, UINT stride) {
    if (!vertices && !s.vertices) return false;
    if (xr_gl_skip && ((s.ps && s.ps->code && s.ps->code->key == xr_gl_skip) || (s.texture[0] && s.texture[0]->gl_name == xr_gl_skip))) return false;
    step(-1);
    step_count += xr_draw_times != 0;
    static program* found;
    const unsigned gl_before = gl_changes;
    unsigned change = xr_draw_mode == 1 ? ~0u : changed;
    const unsigned unchanged = xr_draw_mode == 2 ? ~change : 0;
    if (xr_draw_mode == 2) change = ~0u;
    changed &= ~TEXTURED;
    if (change & STATES) use_target(s);
    if (changed & TEXTURED) change |= TEXTURED;  // a new target was bound as a texture
    step(0);
    program* p = change & PROGRAM ? find_program(s) : found;
    if (unchanged & PROGRAM && p != found) once("DIFFERENT PROGRAM", 1);
    if (!p) {
        changed = ~0u;
        return false;
    }
    found = p;
    step(1);
    if (change & STATES) apply_states(s, s.viewport);
    if (unchanged & STATES && gl_changes != gl_before) once("DIFFERENT STATES", 1);
    step(2);
    apply_constants(p, s, s.viewport, change & (PROGRAM | STATES | MATRICES));
    step(3);
    if (xr_gl_log) {  // one frame's draws, for tests
        const float(*c)[4] = s.vconst;
        Msg("[draw] vs %08x%08x ps %08x%08x", s.vs && s.vs->code ? unsigned(s.vs->code->key >> 32) : 0, s.vs && s.vs->code ? unsigned(s.vs->code->key) : 0,
            s.ps && s.ps->code ? unsigned(s.ps->code->key >> 32) : 0, s.ps && s.ps->code ? unsigned(s.ps->code->key) : 0);
        Msg("[draw]   %d constants %d bones", p->vcount, s.vs && s.vs->code && s.vs->code->constants == 256);
        Msg("[draw]   target %u at %u %u, %ux%u", s.target->texture ? s.target->texture->gl_name : 0, s.viewport.X, s.viewport.Y, s.viewport.Width, s.viewport.Height);
        for (int i = 11; i < 20 && p->vcount > i; ++i) Msg("[draw]   c%d %.3f %.3f %.3f %.3f", i, c[i][0], c[i][1], c[i][2], c[i][3]);
        for (UINT i = 0; i < TEXTURES; ++i)
            if (s.texture[i]) {
                D3DSURFACE_DESC d = {};
                if (texture_target(s.texture[i]) == GL_TEXTURE_2D) static_cast<IDirect3DTexture9*>(s.texture[i])->GetLevelDesc(0, &d);
                Msg("[draw]   s%u gl %u, %ux%u format %u, %u levels", i, s.texture[i]->gl_name, d.Width, d.Height, d.Format, s.texture[i]->levels);
            }
#ifndef __vita__  // the console keeps no copy of the vertices
        if (s.vertices && s.declaration) {
            const BYTE* v = s.vertices->data + s.vertices_at + log_vertex * stride;
            for (UINT i = 0; i + 1 < s.declaration->count; ++i) {
                const D3DVERTEXELEMENT9& e = s.declaration->elements[i];
                const float* f = (const float*)(v + e.Offset);
                Msg("[draw]   vertex %s%u type %u: %.3f %.3f %.3f %.3f = %08x", usage_name[e.Usage], e.UsageIndex, e.Type, f[0], f[1], f[2], f[3], *(const DWORD*)f);
            }
        }
#endif
        Msg("[draw]   blend %u %u %u, test %u, z %u %u %u, cull %u, fog %u", s.render[D3DRS_ALPHABLENDENABLE], s.render[D3DRS_SRCBLEND], s.render[D3DRS_DESTBLEND],
            s.render[D3DRS_ALPHATESTENABLE], s.render[D3DRS_ZENABLE], s.render[D3DRS_ZWRITEENABLE], s.render[D3DRS_ZFUNC], s.render[D3DRS_CULLMODE], s.render[D3DRS_FOGENABLE]);
    }
    changed &= ~TEXTURED;
    if (change & TEXTURED)
        for (UINT i = 0; i < TEXTURES; ++i)
            if (s.texture[i] && s.texture[i]->gl_name) apply_sampler(i, s.texture[i], s.sampler[i]);
#ifndef __vita__
    if (texture_needs()) needs_ids(p->name, s.texture, s.viewport.Width >= 900);
#endif
    last.textures = (changed & TEXTURED) != 0;  // GL has others now
    if (unchanged & TEXTURED && last.textures) once("DIFFERENT TEXTURES", 1);
    changed = 0;
    step(4);

    const BYTE* base = (const BYTE*)vertices;
    if (!base) base = (const BYTE*)(size_t)s.vertices_at;
    const GLuint name = vertices ? 0 : s.vertices_name;
    last.vertices = pointers.p != p || pointers.stride != stride || pointers.base != base || pointers.name != name;
    if (!last.vertices && xr_draw_mode != 1) {
        step(5);
        return true;
    }
    pointers.p = p, pointers.stride = stride, pointers.base = base, pointers.name = name;
    bind_buffer(GL_ARRAY_BUFFER, name);
    DWORD wanted = 0;
    for (const program::attribute& a : p->attributes) {
        static const struct { GLenum type; GLboolean normal; } kinds[] = {
            {GL_FLOAT, 0}, {GL_FLOAT, 0}, {GL_FLOAT, 0}, {GL_FLOAT, 0}, {GL_UNSIGNED_BYTE, 1}, {GL_UNSIGNED_BYTE, 0}, {GL_SHORT, 0}, {GL_SHORT, 0},
            {GL_UNSIGNED_BYTE, 1}, {GL_SHORT, 1}, {GL_SHORT, 1}, {GL_UNSIGNED_SHORT, 1}, {GL_UNSIGNED_SHORT, 1}};
        const D3DVERTEXELEMENT9& e = s.declaration->elements[a.element];
        if (e.Type > D3DDECLTYPE_USHORT4N) {
            once("vertex type", e.Type);
            continue;
        }
        wanted |= 1u << a.location;
        glVertexAttribPointer(a.location, components[e.Type], kinds[e.Type].type, kinds[e.Type].normal, stride, base + e.Offset);
    }
    for (DWORD change = wanted ^ gl.attributes, i = 0; change; change >>= 1, ++i) {
        if (!(change & 1)) continue;
        if (wanted >> i & 1) glEnableVertexAttribArray(i);
        else glDisableVertexAttribArray(i);
    }
    gl.attributes = wanted;
    step(5);
    return true;
}
#ifndef __vita__
// For tests: counts what each pair of shaders costs in one frame (see "count" in tests/game_pc.cpp).
bool xr_gl_count;
struct cost { unsigned draws, triangles, texture; unsigned long long pixels; bool blend, test; };
static std::map<std::pair<unsigned long long, unsigned long long>, cost> costs;
struct xr_piece_cost { unsigned draws, triangles, pixels, blended_pixels; bool blend, test; };  // as in r__pieces.cpp
bool xr_pieces_on;
int xr_piece_now = -1;
static std::vector<xr_piece_cost> piece_costs;
static GLuint piece_picture, piece_frame;
static int piece_w, piece_h;
int xr_piece_new() { piece_costs.push_back(xr_piece_cost()); return int(piece_costs.size()) - 1; }
void xr_pieces_begin() {
    xr_draw_core_stop();  // and until xr_pieces_end
    if (!numbered()) Msg("! XR_PIECES is not set");
    piece_costs.clear();
    piece_frame = 0;
    piece_w = 0;
    xr_pieces_on = numbered();
}
struct numbered_draw {
    int id;
    bool blend, counts;
    static GLuint query;
    numbered_draw(const xr_d3d_states& s, UINT triangles) : id(-1), blend(false), counts(false) {
        if (!xr_pieces_on) return;
        const int w = s.target->desc.Width, h = s.target->desc.Height;
        if (!piece_w) {  // the first draw decides which target the picture is made in
            piece_w = w, piece_h = h, piece_frame = gl.frame;
            if (!piece_picture) {
                glGenRenderbuffers(1, &piece_picture);
                glBindRenderbuffer(GL_RENDERBUFFER, piece_picture);
                glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
            }
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, piece_picture);
            const GLenum both[] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
            glDrawBuffers(2, both);
            glColorMaski(1, 1, 1, 1, 1);
            const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
            glDisable(GL_SCISSOR_TEST);
            const GLfloat none[4] = {};
            glClearBufferfv(GL_COLOR, 1, none);
            if (scissor) glEnable(GL_SCISSOR_TEST);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) Msg("! [pieces] framebuffer");
        }
        if (gl.frame != piece_frame) return;
        id = xr_piece_now >= 0 ? xr_piece_now : xr_piece_new();
        blend = s.render[D3DRS_ALPHABLENDENABLE] != 0;
        GLint busy = 0;
        glGetQueryiv(GL_SAMPLES_PASSED, GL_CURRENT_QUERY, &busy);  // a test of r__see.cpp
        if (busy && blend) ++piece_costs[id].blended_pixels;
        counts = blend && !busy;
        xr_piece_cost& c = piece_costs[id];
        ++c.draws;
        c.triangles += triangles;
        c.blend |= blend;
        c.test |= s.render[D3DRS_ALPHATESTENABLE] != 0;
        GLint program = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        glUniform4f(glGetUniformLocation(program, "piece_id"), (id & 255) / 255.f, (id >> 8) / 255.f, 1, 1);
        glColorMaski(1, !blend, !blend, !blend, !blend);
        if (!query) glGenQueries(1, &query);
        if (counts) glBeginQuery(GL_SAMPLES_PASSED, query);  // what is behind stays visible; these come last
    }
    ~numbered_draw() {
        if (id < 0 || !counts) return;
        glEndQuery(GL_SAMPLES_PASSED);
        GLuint n = 0;
        glGetQueryObjectuiv(query, GL_QUERY_RESULT, &n);
        piece_costs[id].blended_pixels += n;
    }
};
GLuint numbered_draw::query;
// From the top: the piece, depth and colour of each pixel
void xr_pieces_end(std::vector<xr_piece_cost>& costs, std::vector<int>& owner, std::vector<float>& depth, std::vector<unsigned>& colour, int& w, int& h) {
    xr_pieces_on = false;
    w = piece_w, h = piece_h;
    if (!w) return;
    const GLuint before = gl.frame;
    glBindFramebuffer(GL_FRAMEBUFFER, piece_frame);
    std::vector<unsigned> ids(w * h), c(w * h);
    std::vector<float> d(w * h);
    glReadBuffer(GL_COLOR_ATTACHMENT1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, &ids[0]);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, &c[0]);
    glReadPixels(0, 0, w, h, GL_DEPTH_COMPONENT, GL_FLOAT, &d[0]);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, 0);
    glDrawBuffer(GL_COLOR_ATTACHMENT0);
    const GLenum e = glGetError();
    if (e) Msg("! [pieces] GL error %x", e);
    glBindFramebuffer(GL_FRAMEBUFFER, before);
    const bool turn = piece_frame == xr_gl_screen;
    owner.resize(w * h), depth.resize(w * h), colour.resize(w * h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int from = (turn ? h - 1 - y : y) * w + x, to = y * w + x;
            owner[to] = ids[from] >> 16 & 255 ? int(ids[from] & 65535) : -1;
            depth[to] = d[from], colour[to] = c[from];
            if (owner[to] >= 0 && owner[to] < int(piece_costs.size())) ++piece_costs[owner[to]].pixels;
        }
    costs = piece_costs;
}
struct counted {
    static GLuint query;
    const xr_d3d_states& s;
    const UINT triangles;
    const bool on;
    counted(const xr_d3d_states& states, UINT count) : s(states), triangles(count), on(xr_gl_count && states.vs && states.ps && states.vs->code && states.ps->code) {
        static const bool order = getenv("XR_ORDER") != 0;  // each draw of the frame in turn, for scripts/drawpass.py
        if (on && order) {
            GLint counts = 0;
            glGetQueryiv(GL_SAMPLES_PASSED, GL_CURRENT_QUERY, &counts);
            const DWORD* r = s.render;
            Msg("[order] %ux%u target %u triangles %u test %u blend %u %u %u z %u %u %u counted %d colour %u ps %016llx", s.target->desc.Width, s.target->desc.Height, gl.frame, count,
                r[D3DRS_ALPHATESTENABLE] && r[D3DRS_ALPHAFUNC] != D3DCMP_ALWAYS, r[D3DRS_ALPHABLENDENABLE], r[D3DRS_SRCBLEND], r[D3DRS_DESTBLEND], r[D3DRS_ZENABLE], r[D3DRS_ZWRITEENABLE],
                r[D3DRS_ZFUNC], counts != 0, r[D3DRS_COLORWRITEENABLE] & 15, s.ps->code->key);
        }
        if (!query) glGenQueries(1, &query);
        if (on) glBeginQuery(GL_FRAGMENT_SHADER_INVOCATIONS_ARB, query);
    }
    ~counted() {
        if (!on) return;
        glEndQuery(GL_FRAGMENT_SHADER_INVOCATIONS_ARB);
        GLuint64 n = 0;
        glGetQueryObjectui64v(query, GL_QUERY_RESULT, &n);
        cost& c = costs[std::make_pair(s.vs->code->key, s.ps->code->key)];
        ++c.draws;
        c.triangles += triangles;
        c.pixels += n;
        c.blend = s.render[D3DRS_ALPHABLENDENABLE];
        c.test = s.render[D3DRS_ALPHATESTENABLE];
        c.texture = s.texture[0] ? s.texture[0]->gl_name : 0;
    }
};
GLuint counted::query;
void xr_gl_costs() {  // after the frame
    for (auto& i : costs)
        Msg("[cost] vs %016llx ps %016llx draws %u triangles %u pixels %llu blend %u test %u texture %u", i.first.first, i.first.second, i.second.draws,
            i.second.triangles, i.second.pixels, i.second.blend, i.second.test, i.second.texture);
    costs.clear();
    xr_gl_count = false;
}
#define COUNTED(n) counted count_this(*states, n); numbered_draw number_this(*states, n)
#else
#define COUNTED(n)
#endif
// --- Counting visible pixels (xrRender/r__see.cpp): sets of 256 draws, read some frames later
#ifdef __vita__
extern "C" {  // third_party/vitaGL-scene.c
void vgl_see_clear(GLuint set);
void vgl_see_begin(GLuint set, GLuint draw);
void vgl_see_end(GLuint set);
GLboolean vgl_see_done(GLuint set, GLuint draws, GLuint* pixels);
void vgl_see_visible(GLuint set, GLuint draw);
GLboolean vglDrawElementsSeen(GLuint set, GLuint draw, GLsizei count, const GLvoid* indices, GLint base);  // vitaGL-again.c
}
static void see_start(unsigned set, unsigned test) { vgl_see_begin(set, test); }
static void see_stop(unsigned set) { vgl_see_end(set); }
static void do_see_frame(unsigned set) { vgl_see_clear(set); }
static unsigned see_place[4];  // after the last orders for a set: until they are carried out it has the counts of an earlier use
bool xr_see_result(unsigned set, unsigned tests, unsigned* pixels) { return xr_draw_passed(see_place[set]) && vgl_see_done(set, tests, pixels); }
#else
static GLuint see_queries[4][256];
static unsigned see_frame[4], see_place[4];
static void do_see_frame(unsigned) {
    if (xr_gl_on && !see_queries[0][0]) glGenQueries(4 * 256, &see_queries[0][0]);
}
static void see_start(unsigned set, unsigned test) { glBeginQuery(GL_SAMPLES_PASSED, see_queries[set][test]); }
static void see_stop(unsigned) { glEndQuery(GL_SAMPLES_PASSED); }
bool xr_see_result(unsigned set, unsigned tests, unsigned* pixels) {
    if (game_frame - see_frame[set] < 2) return false;  // as late as on the Vita
    if (!xr_draw_here()) {
        xr_on_gl([&] { xr_see_result(set, tests, pixels); });
        return true;
    }
    for (unsigned i = 0; i < tests; ++i)
        if (xr_gl_on && !glIsQuery(see_queries[set][i])) pixels[i] = 0;  // never drawn
        else if (xr_gl_on) glGetQueryObjectuiv(see_queries[set][i], GL_QUERY_RESULT, &pixels[i]);
        else pixels[i] = 1;
    return true;
}
#endif
int xr_see_cut = 1;  // "r__see_cut 0": pieces with holes are counted as they are drawn. It can stop the Vita's GPU for good
static unsigned see_set, see_draws;
static int see_test = -1;  // the draws until xr_see_end() belong to this test
static void do_see_begin(unsigned set, unsigned test) { see_set = set, see_test = int(test), see_draws = 0; }
static void do_see_end() { see_test = -1; }
// Around a draw that prepare() made ready. Without holes it is counted; one with holes is drawn uncounted, and then once more
// without holes, colour and depth to be counted: the GPU must not count and leave out pixels at once (vglDrawElementsSeen).
struct see_draw {
    const xr_d3d_states& s;
    const bool counts, again;
    GLsizei n = 0;  // set by those that can be drawn again
    const void* indices = 0;
    GLint base = 0;
    see_draw(const xr_d3d_states& states) : s(states), counts(see_test >= 0 && !(xr_see_cut && found_program()->alpha_ref >= 0)), again(see_test >= 0 && !counts) {
        if (see_test >= 0 && see_draws++) once("DRAWS IN ONE TEST", see_draws);
        if (counts) see_start(see_set, see_test);
    }
    ~see_draw() {
        if (counts) see_stop(see_set);
        if (!again) return;
#ifdef __vita__
        if (!n || !vglDrawElementsSeen(see_set, see_test, n, indices, base)) vgl_see_visible(see_set, see_test);
#else
        const DWORD f = s.render[D3DRS_ALPHAFUNC];
        const program* p = found_program();
        glColorMask(0, 0, 0, 0);
        glDepthMask(0);
        glUniform1f(p->alpha_ref, f == D3DCMP_LESS || f == D3DCMP_LESSEQUAL ? 1e9f : -1e9f);
        see_start(see_set, see_test);
        if (n) glDrawElementsBaseVertex(GL_TRIANGLES, n, GL_UNSIGNED_SHORT, indices, base);
        else once("NOT COUNTED", 1);
        see_stop(see_set);
        glUniform1f(p->alpha_ref, p->have_ref);
        glDepthMask(gl.depth_write != 0);
        glColorMask(gl.color & 1, gl.color >> 1 & 1, gl.color >> 2 & 1, gl.color >> 3 & 1);
#endif
    }
};
static GLenum shape(D3DPRIMITIVETYPE t, UINT count, GLsizei& n) {
    switch (t) {
    case D3DPT_POINTLIST: n = count; return GL_POINTS;
    case D3DPT_LINELIST: n = count * 2; return GL_LINES;
    case D3DPT_LINESTRIP: n = count + 1; return GL_LINE_STRIP;
    case D3DPT_TRIANGLELIST: n = count * 3; return GL_TRIANGLES;
    case D3DPT_TRIANGLESTRIP: n = count + 2; return GL_TRIANGLE_STRIP;
    default: n = count + 2; return GL_TRIANGLE_FAN;
    }
}
static void do_draw(D3DPRIMITIVETYPE t, UINT start, UINT count) {
    xr_d3d_states* const states = drawing;
    if (!xr_gl_on || !count || !prepare(*states, 0, states->stride)) return;
    GLsizei n;
    const GLenum mode = shape(t, count, n);
    see_draw see(*states);
    COUNTED(count);
    glDrawArrays(mode, start, n);
    last.p = 0;
    step(6);
}
// Where the vertices begin for the GPU, so that 16 bits can count them up to the last one of this piece.
static UINT vertex_window(bool same, INT base, UINT vertices) {
    return same && UINT(base) >= last.window && base + vertices <= last.window + 65536 ? last.window : base + vertices <= 65536 ? 0 : base;
}
#ifdef __vita__
static bool wide_changed() {
    static bool was;
    const bool is = was != xr_wide;
    was = xr_wide;
    return is;
}
#endif
static void do_draw_indexed(D3DPRIMITIVETYPE t, INT base, UINT vertices, UINT start, UINT count) {
    xr_d3d_states* const states = drawing;
#ifndef __vita__
    log_vertex = base;
#endif
    if (xr_gl_on && count && t == D3DPT_TRIANGLELIST && states->indices && states->vertices && states->texture[0]
        && states->vs && states->vs->code && states->vs->code->ground) see_ground(*states, base, start, count);
    if (!xr_gl_on || !count || !states->indices || !prepare(*states, 0, states->stride)) return;
    GLsizei n;
    const GLenum mode = shape(t, count, n);
    bind_buffer(GL_ELEMENT_ARRAY_BUFFER, states->indices_name);
    see_draw see(*states);
    if (mode == GL_TRIANGLES) see.n = n, see.indices = (void*)(size_t)(start * 2), see.base = base;
    COUNTED(count);
    const bool same = last.p == found_program() && last.gl_changes == gl_changes && !last.vertices && mode == GL_TRIANGLES;
    if (xr_draw_times) {
        ++kinds[!same ? 0 : last.textures ? 1 : 2];
        if (last.p != found_program()) ++kinds[3];
        else if (last.gl_changes != gl_changes) ++kinds[4];
        else if (last.vertices) ++kinds[5];
        if (same && !last.textures && !last.constants) ++kinds[6], kinds[7] += last.end == start;
    }
#ifdef __vita__
    const bool large = states->vertices->size > states->stride * 65536u;
    vgl_wide_vertices = large && (xr_wide || mode != GL_TRIANGLES);
    const UINT window = !large || vgl_wide_vertices ? 0 : vertex_window(same, base, vertices), shift = window * states->stride;
    const bool moved = window != last.window;
    windows += moved;
    last.window = window;
    see.base = base - window;
    if (vgl_wide_vertices) see.n = 0;  // 32 bits
    if (xr_draw_mode == 3 && mode == GL_TRIANGLES && base) {  // Vita3K does not know the GPU's base vertex: each piece's vertices begin at 0
        vgl_wide_vertices = false;
        last.window = ~0u, last.p = 0;
        see.n = n, see.base = 0;
        vglDrawElementsShifted(n, (void*)(size_t)(start * 2), 0, base * states->stride);
        step(6);
        return;
    }
    if (same && xr_draw_mode != 1 && !wide_changed() && vglDrawElementsAgain(n, (void*)(size_t)(start * 2), base - window, last.textures, shift, moved)) {
    } else if (window)
        vglDrawElementsShifted(n, (void*)(size_t)(start * 2), base - window, shift);
    else
#else
    if (xr_draw_mode == 2 && mode == GL_TRIANGLES) {  // the same choice as on the Vita, and whether 16 bits are enough for it
        const UINT window = vertex_window(same, base, vertices);
        windows += window != last.window;
        last.window = window;
        const WORD* i = (const WORD*)states->indices->data + start;
        for (GLsizei k = 0; k < n; ++k) if (i[k] + UINT(base) - window > 65535) once("DIFFERENT VERTICES", 1);
    }
#endif
        glDrawElementsBaseVertex(mode, n, GL_UNSIGNED_SHORT, (void*)(size_t)(start * 2), base);
    last.p = found_program();
    last.gl_changes = gl_changes;
    last.base = base;
    last.end = start + n;
    step(6);
}
static void do_draw_up(D3DPRIMITIVETYPE t, UINT count, const void* vertices, UINT stride) {
    xr_d3d_states* const states = drawing;
    if (!xr_gl_on || !count || !prepare(*states, vertices, stride)) return;
    GLsizei n;
    const GLenum mode = shape(t, count, n);
    see_draw see(*states);
    COUNTED(count);
    glDrawArrays(mode, 0, n);
    last.p = 0;
    step(6);
}
static void do_draw_late(D3DPRIMITIVETYPE t, UINT stride, UINT (*give)(void*, const void**), void* arg) {
    const void* vertices = 0;
    while (const UINT count = give(arg, &vertices)) do_draw_up(t, count, vertices, stride);
}
static void do_draw_indexed_up(D3DPRIMITIVETYPE t, UINT count, const void* indices, const void* vertices, UINT stride) {
    xr_d3d_states* const states = drawing;
    if (!xr_gl_on || !count || !prepare(*states, vertices, stride)) return;
    GLsizei n;
    const GLenum mode = shape(t, count, n);
    bind_buffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    see_draw see(*states);
    COUNTED(count);
    glDrawElements(mode, n, GL_UNSIGNED_SHORT, indices);
    last.p = 0;
    step(6);
}
static void do_present() {
    {
#ifndef __vita__
        for (GLenum e; (e = glGetError());) once("GL error", e);
#endif
        xr_gl_present();
#ifdef __vita__
        if (depth_lent) vgl_lend_depth(0, 0);  // its scene has ended
        depth_lent = 0;
#endif
        touch();
        last.p = 0;
        xr_stream_switch();
        ++frame_number;
        gl.frame = ~0u;
    }
}

// --- The game's side of all this, and the orders
#ifndef __vita__
extern bool xr_pieces_on;
static bool testing() { return xr_gl_log || xr_gl_count || xr_pieces_on; }  // these look at both sides
#else
static bool testing() { return xr_gl_log; }
#endif
static bool queued() {
    if (!xr_draw_queued) return false;
    if (testing()) xr_draw_core_stop();
    return xr_draw_queued;
}
HRESULT IDirect3DDevice9::Clear(DWORD, const D3DRECT*, DWORD flags, D3DCOLOR color, float z, DWORD stencil) {
    if (!xr_gl_on) return S_OK;
    if (!queued()) return do_clear(flags, color, z, stencil), S_OK;
    order_clear* o = add<order_clear>(CLEAR, 0, 0, 0, flags);
    o->color = color, o->z = z, o->stencil = stencil;
    xr_draw_go();
    return S_OK;
}
HRESULT IDirect3DDevice9::DrawPrimitive(D3DPRIMITIVETYPE t, UINT start, UINT count) {
    count_draw(count);
    if (!xr_gl_on || !count || !asked->vertices) return S_OK;
    const bool later = queued();
    send_matrices(*asked);
    if (!later) {
        drawing->vertices_name = asked->vertices->gl_name;
        return do_draw(t, start, count), S_OK;
    }
    order_draw* o = add<order_draw>(DRAW, t);
    o->start = start, o->count = count, o->vertices_name = asked->vertices->gl_name;
    xr_draw_go();
    return S_OK;
}
HRESULT IDirect3DDevice9::DrawIndexedPrimitive(D3DPRIMITIVETYPE t, INT base, UINT, UINT vertices, UINT start, UINT count) {
    count_draw(count);
    if (!xr_gl_on || !count || !asked->vertices || !asked->indices) return S_OK;
    const bool later = queued();
    send_matrices(*asked);
    if (!later) {
        drawing->vertices_name = asked->vertices->gl_name, drawing->indices_name = asked->indices->gl_name;
        return do_draw_indexed(t, base, vertices, start, count), S_OK;
    }
    order_draw* o = add<order_draw>(DRAW_INDEXED, t);
    o->base = base, o->vertices = vertices, o->start = start, o->count = count;
    o->vertices_name = asked->vertices->gl_name, o->indices_name = asked->indices->gl_name;
    xr_draw_go();
    return S_OK;
}
// The caller's memory may change as soon as these return, so what is in it goes with the order
HRESULT IDirect3DDevice9::DrawPrimitiveUP(D3DPRIMITIVETYPE t, UINT count, const void* vertices, UINT stride) {
    count_draw(count);
    if (!xr_gl_on || !count) return S_OK;
    const bool later = queued();
    send_matrices(*asked);
    GLsizei n;
    shape(t, count, n);
    const UINT bytes = n * stride;
    if (!later || bytes > XR_DRAW_LARGEST / 2) {
        xr_on_gl([&] { do_draw_up(t, count, vertices, stride); });
        return S_OK;
    }
    order_draw* o = add<order_draw>(DRAW_UP, t, 0, 0, 0, bytes);
    o->count = count, o->start = stride;
    memcpy(behind(o), vertices, bytes);
    xr_draw_go();
    return S_OK;
}
HRESULT IDirect3DDevice9::DrawPrimitiveLate(D3DPRIMITIVETYPE t, UINT stride, UINT (*give)(void*, const void**), void* arg) {
    count_draw(0);
    if (!xr_gl_on) return S_OK;
    const bool later = queued();
    send_matrices(*asked);
    if (!later) return do_draw_late(t, stride, give, arg), S_OK;
    order_late* o = add<order_late>(DRAW_LATE, t, 0, 0, stride);
    o->give = give, o->arg = arg;
    xr_draw_go();
    return S_OK;
}
HRESULT IDirect3DDevice9::DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE t, UINT, UINT all, UINT count, const void* indices, D3DFORMAT, const void* vertices, UINT stride) {
    count_draw(count);
    if (!xr_gl_on || !count) return S_OK;
    const bool later = queued();
    send_matrices(*asked);
    GLsizei n;
    shape(t, count, n);
    const UINT bytes = whole(all * stride);
    if (!later || bytes + n * 2 > XR_DRAW_LARGEST / 2) {
        xr_on_gl([&] { do_draw_indexed_up(t, count, indices, vertices, stride); });
        return S_OK;
    }
    order_draw* o = add<order_draw>(DRAW_INDEXED_UP, t, 0, 0, bytes, bytes + n * 2);
    o->count = count, o->start = stride;
    memcpy(behind(o), vertices, all * stride);
    memcpy((BYTE*)behind(o) + bytes, indices, n * 2);
    xr_draw_go();
    return S_OK;
}

static std::atomic<bool> late_lock, late_any;
static std::vector<IUnknown*> late;  // released by another thread than the game's, which alone may write orders
static void send_delete(IUnknown* o) { add_pointer(DELETE_IT, o); }
void xr_d3d_delete(IUnknown* o) {
    if (xr_draw_foreign()) {
        while (late_lock.exchange(true)) {}
        late.push_back(o);
        late_any = true;
        late_lock = false;
        return;
    }
    for (UINT i = 0; asked_for && i < TEXTURES; ++i)  // the next one may get the same address
        if (asked_for->texture[i] == o) asked_for->texture[i] = 0;
    if (xr_draw_here()) delete o;
    else send_delete(o);
}
static void delete_late() {
    if (!late_any.load()) return;
    std::vector<IUnknown*> all;
    while (late_lock.exchange(true)) {}
    all.swap(late);
    late_any = false;
    late_lock = false;
    for (IUnknown* o : all) xr_d3d_delete(o);
}
HRESULT IDirect3DDevice9::Present(const RECT*, const RECT*, HWND, const void*) {
#ifndef __vita__
    if (texture_needs() && xr_gl_on) xr_on_gl([] { needs_log(); });
#endif
    draws = primitives = 0;
    delete_late();
    ++game_frame;
    if (!xr_gl_on) return S_OK;
#ifdef __vita__
    guests_go_home();
#endif
    if (!queued()) return do_present(), S_OK;
    static unsigned last_place;  // where the frame before this one ends
    static unsigned last_frame;
    add<order>((kind)XR_DRAW_FRAME);
    const unsigned place = xr_draw_place();
    if (xr_draw_core == 1) xr_draw_wait(place, 0);
    else if (last_frame + 1 == game_frame) xr_draw_wait(last_place, 0);
    else xr_draw_go();
    last_place = place, last_frame = game_frame;
    return S_OK;
}

void xr_see_frame(unsigned set) {
#ifndef __vita__
    see_frame[set] = game_frame;
#endif
    if (!xr_draw_queued) return do_see_frame(set);
    add<order>(SEE_FRAME, set);
    see_place[set] = xr_draw_place();
}
static unsigned see_asked;
void xr_see_begin(unsigned set, unsigned test) {
    see_asked = set;
    if (xr_draw_queued) add<order>(SEE_BEGIN, set, 0, 0, test);
    else do_see_begin(set, test);
}
void xr_see_end() {
    if (!xr_draw_queued) return do_see_end();
    add<order>(SEE_END);
    see_place[see_asked] = xr_draw_place();
}
#ifndef __vita__
static void do_bytes(xr_d3d_buffer* b, UINT at, UINT size, const BYTE* from) {
    bind_buffer(b->target, b->gl_name);
    glBufferSubData(b->target, at, size, from);
}
static void send_bytes(xr_d3d_buffer* b, UINT at, UINT size, const BYTE* from) {
    if (xr_draw_here() || size > XR_DRAW_LARGEST / 2) return xr_on_gl([&] { do_bytes(b, at, size, from); });
    order_pointer* o = add<order_pointer>(BYTES, 0, 0, 0, size, size);
    o->p = b, o->at = at;
    memcpy(behind(o), from, size);
}
#endif

// --- Work that draws by itself (xrRender/r__level.cpp), on the drawing's side: it changes the states there directly. What the game
// has asked for must hold again afterwards, so they are put back.
bool xr_d3d_watched() { return testing(); }
void xr_d3d_work(void (*work)(void*), void* arg) {
    if (!queued()) return work(arg);
    order_work* o = add<order_work>(WORK);
    o->work = work, o->arg = arg;
    xr_draw_go();
}
void xr_see_given(unsigned set) {  // the tests of this set are in the work just handed over
#ifndef __vita__
    see_frame[set] = game_frame;
#endif
    if (xr_draw_queued) see_place[set] = xr_draw_place();
}
namespace xr_direct {
static xr_d3d_states before;
void begin() { before = *drawing; }
void end() {
    const UINT v = drawing->vversion + 1, p = drawing->pversion + 1;
    *drawing = before;
    drawing->vversion = v, drawing->pversion = p;  // the programs have the work's constants
    changed |= PROGRAM | STATES | TEXTURED | MATRICES;
    last.p = 0;
}
void vertex_shader(IDirect3DVertexShader9* s) { do_vertex_shader(s); }
void pixel_shader(IDirect3DPixelShader9* s) { do_pixel_shader(s); }
void states(const IDirect3DStateBlock9* b) {
    for (const IDirect3DStateBlock9::entry *e = b->entries, *end = e + b->count; e < end; ++e) do_state(e->kind, e->index, e->state, e->value);
}
void texture(UINT stage, IDirect3DBaseTexture9* t) { if (stage < TEXTURES) do_texture(stage, t); }
void vertex_constants(const float* v, UINT n) { if (memcmp(drawing->vconst, v, n * 16)) do_vertex_constants(0, v, n); }
void pixel_constants(const float* v, UINT n) { if (memcmp(drawing->pconst, v, n * 16)) do_pixel_constants(0, v, n); }
void geometry(IDirect3DVertexDeclaration9* d, IDirect3DVertexBuffer9* v, UINT stride, IDirect3DIndexBuffer9* i) {
    do_declaration(d);
    do_vertices(v, 0, stride);
    drawing->indices = i;
    drawing->vertices_name = v->gl_name, drawing->indices_name = i->gl_name;
}
void triangles(INT base, UINT vertices, UINT start, UINT count) { do_draw_indexed(D3DPT_TRIANGLELIST, base, vertices, start, count); }
void see_frame(unsigned set) { do_see_frame(set); }
void see_begin(unsigned set, unsigned test) { do_see_begin(set, test); }
void see_end() { do_see_end(); }
}

unsigned xr_draw_run(const unsigned char* at) {
    const order& o = *(const order*)at;
    const order_pointer& p = *(const order_pointer*)at;
    const order_draw& d = *(const order_draw*)at;
    const UINT small = sizeof(order), pointer = whole(sizeof(order_pointer)), draw = whole(sizeof(order_draw));
    switch (o.kind) {
    case XR_DRAW_SKIP: return o.value;
    case XR_DRAW_CALL: return xr_draw_run_call(at);
    case XR_DRAW_FRAME: do_present(); return small;
    case STATE: do_state(o.a, o.b, o.c, o.value); return small;
    case TEXTURE: do_texture(o.a, (IDirect3DBaseTexture9*)p.p); return pointer;
    case MATRIX: do_matrix(o.a, *(const D3DMATRIX*)behind(&o)); return small + whole(sizeof(D3DMATRIX));
    case VIEWPORT: do_viewport(*(const D3DVIEWPORT9*)behind(&o)); return small + whole(sizeof(D3DVIEWPORT9));
    case SCISSOR: do_scissor(*(const RECT*)behind(&o)); return small + whole(sizeof(RECT));
    case DECLARATION: do_declaration((IDirect3DVertexDeclaration9*)p.p); return pointer;
    case VERTEX_SHADER: do_vertex_shader((IDirect3DVertexShader9*)p.p); return pointer;
    case PIXEL_SHADER: do_pixel_shader((IDirect3DPixelShader9*)p.p); return pointer;
    case VERTEX_CONSTANTS: do_vertex_constants(o.a, behind(&o), o.value); return small + o.value * 16;
    case PIXEL_CONSTANTS: do_pixel_constants(o.a, behind(&o), o.value); return small + o.value * 16;
    case VERTICES: do_vertices((IDirect3DVertexBuffer9*)p.p, p.at, p.stride); return pointer;
    case INDICES: drawing->indices = (IDirect3DIndexBuffer9*)p.p; return pointer;
    case SET_TARGET: do_target((IDirect3DSurface9*)p.p); return pointer;
    case SET_DEPTH: do_depth((IDirect3DSurface9*)p.p); return pointer;
    case CLEAR: {
        const order_clear& c = *(const order_clear*)at;
        do_clear(o.value, c.color, c.z, c.stencil);
        return whole(sizeof c);
    }
    case DRAW:
        drawing->vertices_name = d.vertices_name;
        do_draw(D3DPRIMITIVETYPE(o.a), d.start, d.count);
        return draw;
    case DRAW_INDEXED:
        drawing->vertices_name = d.vertices_name, drawing->indices_name = d.indices_name;
        do_draw_indexed(D3DPRIMITIVETYPE(o.a), d.base, d.vertices, d.start, d.count);
        return draw;
    case DRAW_UP: {
        GLsizei n;
        shape(D3DPRIMITIVETYPE(o.a), d.count, n);
        do_draw_up(D3DPRIMITIVETYPE(o.a), d.count, behind(&d), d.start);
        return draw + whole(n * d.start);
    }
    case DRAW_INDEXED_UP: {
        GLsizei n;
        shape(D3DPRIMITIVETYPE(o.a), d.count, n);
        do_draw_indexed_up(D3DPRIMITIVETYPE(o.a), d.count, behind(&d) + o.value, behind(&d), d.start);
        return draw + whole(o.value + n * 2);
    }
    case DRAW_LATE: {
        const order_late& l = *(const order_late*)at;
        do_draw_late(D3DPRIMITIVETYPE(o.a), o.value, l.give, l.arg);
        return whole(sizeof l);
    }
    case DELETE_IT: delete (IUnknown*)p.p; return pointer;
    case SEE_FRAME: do_see_frame(o.a); return small;
    case SEE_BEGIN: do_see_begin(o.a, o.value); return small;
    case SEE_END: do_see_end(); return small;
    case WORK: ((const order_work*)at)->work(((const order_work*)at)->arg); return whole(sizeof(order_work));
#ifndef __vita__
    case BYTES: do_bytes((xr_d3d_buffer*)p.p, p.at, o.value, behind(&p)); return pointer + whole(o.value);
#endif
    }
    Msg("! [draw core] unknown order %u", o.kind);
    __builtin_trap();
}
