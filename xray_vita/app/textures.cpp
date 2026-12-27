#include "textures.h"

static u32 spread(u32 v) {
    v = (v | v << 8) & 0x00ff00ff;
    v = (v | v << 4) & 0x0f0f0f0f;
    v = (v | v << 2) & 0x33333333;
    return (v | v << 1) & 0x55555555;
}

u32 morton_index(u32 x, u32 y, u32 width, u32 height) {
    const u32 side = _min(width, height);  // longer textures are a row of squares
    return (width > height ? x / side : y / side) * side * side + (spread(x & (side - 1)) << 1 | spread(y & (side - 1)));
}

static u32 mip_chain_bytes(TexFormat f, u32 w, u32 h, u32 mips) {
    u32 total = 0;
    for (u32 m = 0; m < mips; ++m) total += (_max(w >> m, 1u) + 3) / 4 * ((_max(h >> m, 1u) + 3) / 4) * block_bytes(f);
    return total;
}

static bool is_power_of_two(u32 v) { return v && !(v & (v - 1)); }

bool find_texture(LPCSTR level, LPCSTR name, TexInfo& out) {
    string_path base, fn;
    strconcat(sizeof base, base, "levels\\", level, "\\", name);
    LPCSTR folders[] = {base, name};
    LPCSTR roots[] = {"$game_data$", "$game_textures$"};
    const CLocatorAPI::file* found = 0;
    bool pvr = false;
    for (int i = 0; i < 4 && !found; ++i) {
        pvr = i & 1;
        found = FS.exist(fn, roots[i / 2], folders[i / 2], pvr ? ".pvr" : ".dds");
    }
    if (!found) return false;
    strcpy_s(out.file, fn);

    u8 head[128];
    CStreamReader* file = FS.rs_open(0, fn);
    R_ASSERT3(file && file->length() > sizeof head, "Bad texture", fn);
    file->r(head, sizeof head);
    const u32 size = file->length();
    FS.r_close(file);
    u32 w[32];
    CopyMemory(w, head, sizeof w);
    if (pvr) {
        // PVR v3: version, flags, format (64 bits), colour space, type, height, width,
        // depth, surfaces, faces, mips, metadata size
        R_ASSERT3(w[0] == 0x03525650 && w[2] == 5 && w[3] == 0, "Not a PVRTC2 4bpp texture", fn);
        out.format = tfPVRTC2;
        out.height = w[6], out.width = w[7], out.mips = w[11];
        out.header = 52 + w[12];
    } else {
        out.height = w[3], out.width = w[4], out.mips = _max(w[7], 1u);
        out.header = 128;
        switch (w[21]) {
        case 0x31545844: out.format = tfDXT1; break;
        case 0x35545844: out.format = tfDXT5; break;
        case 0x31495441: out.format = tfBC4; break;  // ATI1
        default: R_ASSERT3(false, "Unknown texture format", fn);
        }
    }
    out.bytes = mip_chain_bytes(out.format, out.width, out.height, out.mips);
    R_ASSERT3(is_power_of_two(out.width) && is_power_of_two(out.height) && out.width <= 4096 && out.height <= 4096,
              "Bad texture size", fn);
    R_ASSERT3(size == out.header + out.bytes, "Texture file has the wrong length", fn);
    return true;
}

void load_texture(const TexInfo& info, u8* out) {
    CStreamReader* file = FS.rs_open(0, info.file);
    R_ASSERT3(file, "Cannot open texture", info.file);
    file->advance(info.header);
    const u32 size = block_bytes(info.format);
    xr_vector<u8> row;
    for (u32 m = 0; m < info.mips; ++m) {
        const u32 w = (_max(info.width >> m, 1u) + 3) / 4, h = (_max(info.height >> m, 1u) + 3) / 4;
        row.resize(w * size);
        for (u32 y = 0; y < h; ++y) {
            file->r(&row[0], w * size);
            for (u32 x = 0; x < w; ++x) CopyMemory(out + morton_index(x, y, w, h) * size, &row[0] + x * size, size);
        }
        out += w * h * size;
    }
    FS.r_close(file);
}
