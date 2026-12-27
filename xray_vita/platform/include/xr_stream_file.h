// textures.bin: the 512 and 256 texel versions of world textures, as the console's GPU wants them (tools/pack_game.cpp --textures
// writes it, platform/src/xr_stream.cpp reads it). One block per texture: levels from the largest down to 4 texels, each level's 4x4
// blocks in the GPU's order. The smaller version is the end of the larger one.
#pragma once
#include <stdint.h>
#include <string.h>

struct xr_stream_head { char magic[4]; uint32_t count; };         // "XTS1", then the rows by rising name
struct xr_stream_row {
    uint64_t name;                    // xr_stream_name("act\\act_face")
    uint32_t check;                   // xr_stream_check: a mod's texture of the same name is another one
    uint32_t at, size;
    uint16_t w, h;
    uint8_t block, levels, unused[6]; // bytes in 4x4 texels: 8 or 16
};
const unsigned xr_stream_base = 128;  // the longer side of what is always there

inline uint64_t xr_stream_name(const char* n) {
    uint64_t h = 14695981039346656037ull;
    for (; *n; ++n) h = (h ^ uint8_t(*n >= 'A' && *n <= 'Z' ? *n + 32 : *n == '/' ? '\\' : *n)) * 1099511628211ull;
    return h;
}
inline unsigned xr_stream_level(unsigned w, unsigned h, unsigned block) { return ((w + 3) / 4) * ((h + 3) / 4) * block; }
// Textures whose size on the screen the level's and models' surfaces tell. Particles, marks, glows and the interface are not among them.
inline bool xr_stream_folder(const char* n) {  // "act\\act_face"
    static const char* const others[] = {"ui\\", "hud\\", "sky\\", "map\\", "internal\\", "wpn\\wpn_crosshair", "pfx\\", "wm\\", "fx\\", "glow\\", "flare\\",
                                         "lights\\", "ed\\", "controller\\"};
    for (const char* o : others) if (!strncmp(n, o, strlen(o))) return false;
    return strchr(n, '\\') != 0;
}
// Of a .dds file: its levels up to 32 texels, which every version of a texture has. 0: not one for this.
inline uint32_t xr_stream_check(const uint8_t* d, size_t size, unsigned* first_w = 0, unsigned* first_h = 0, unsigned* mips = 0, unsigned* block = 0) {
    uint32_t h[32];
    if (size < 128 || memcmp(d, "DDS ", 4)) return 0;
    memcpy(h, d, 128);
    const uint32_t four = h[21];
    const unsigned b = four == 0x31545844u ? 8 : four == 0x33545844u || four == 0x35545844u ? 16 : 0;
    unsigned W = h[4], H = h[3];
    if (!b || h[28] || !(h[20] & 4) || !W || !H || W & (W - 1) || H & (H - 1)) return 0;
    if (first_w) *first_w = W, *first_h = H, *mips = h[7], *block = b;
    uint32_t sum = 2166136261u;
    size_t at = 128;
    bool any = false;
    for (unsigned l = 0; l < h[7]; ++l) {
        const unsigned x = W >> l ? W >> l : 1, y = H >> l ? H >> l : 1, n = xr_stream_level(x, y, b);
        if (at + n > size) return 0;
        if (x <= 32 && y <= 32) {
            if (!any) sum = (sum ^ (x << 16 | y)) * 16777619u;
            any = true;
            for (unsigned i = 0; i < n; ++i) sum = (sum ^ d[at + i]) * 16777619u;
        }
        at += n;
        if (x <= 4 && y <= 4) break;
    }
    return any ? sum ? sum : 1 : 0;
}
// Where the block of column x and row y lies in a level of w times h blocks: the bits of both in turn as far as the shorter side goes,
// then those of the longer one (SwizzleTexData in vitaGL's texture_swizzler.cpp).
inline unsigned xr_stream_place(unsigned x, unsigned y, unsigned w, unsigned h) {
    const unsigned side = w < h ? w : h;
    unsigned at = 0, bit = 0;
    for (unsigned s = 1; s < side; s <<= 1, bit += 2) at |= (y & s ? 1u : 0u) << bit | (x & s ? 2u : 0u) << bit;
    return at | (w < h ? y / side : x / side) << bit;
}
