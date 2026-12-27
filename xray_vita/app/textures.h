// Reads the converter's .dds and .pvr files into the block order the GPU wants.
#pragma once
#include "engine.h"

enum TexFormat { tfDXT1, tfDXT5, tfBC4, tfPVRTC2 };

struct TexInfo {
    string_path file;
    TexFormat format;
    u32 width, height, mips;
    u32 header;  // bytes before the first mip
    u32 bytes;   // all mips, which is also the size in GPU memory
};

inline u32 block_bytes(TexFormat f) { return f == tfDXT5 ? 16 : 8; }

// `name` is as in the level's shader list: "prop\prop_box" or "lmap#1_1". Level
// textures are in the level's folder. False if there is no such file.
bool find_texture(LPCSTR level, LPCSTR name, TexInfo& out);

// `out` takes info.bytes. Files store blocks row by row; the GPU reads them in Morton
// order with the row in the even bits.
void load_texture(const TexInfo& info, u8* out);

// Position of a block in the GPU's order. Width and height are in blocks.
u32 morton_index(u32 x, u32 y, u32 width, u32 height);
