// Picks the textures a level uses and stores each in a suitable Vita format
#include <algorithm>
#include <array>
#include <cmath>
#include <set>

#include "common.h"
#include "pvrtc2.h"

namespace {

struct Dds {
    Bytes file;
    u32 width, height, mips, faces;
    int format;  // 1, 3, 5 for DXTn, or 0
    u32 block() const { return format == 1 ? 8 : 16; }
    size_t mip_size(u32 m) const {
        return size_t((std::max(width >> m, 1u) + 3) / 4) * ((std::max(height >> m, 1u) + 3) / 4) * block();
    }
    size_t mip_offset(u32 m) const {
        size_t at = 128;
        for (u32 i = 0; i < m; ++i) at += mip_size(i);
        return at;
    }
    View mip(u32 m) const { return View(file).subspan(mip_offset(m), mip_size(m)); }
};

Dds parse_dds(Bytes file) {
    Dds d;
    d.file = std::move(file);
    if (get<u32>(d.file, 0) != 0x20534444) throw std::runtime_error("not a DDS file");
    d.height = get<u32>(d.file, 12);
    d.width = get<u32>(d.file, 16);
    d.mips = std::max(get<u32>(d.file, 28), 1u);
    const u32 code = get<u32>(d.file, 84);
    d.format = code == 0x31545844 ? 1 : code == 0x33545844 ? 3 : code == 0x35545844 ? 5 : 0;
    d.faces = get<u32>(d.file, 112) & 0x200 ? 6 : 1;
    if (d.format && d.faces == 1 && d.mip_offset(d.mips) > d.file.size())
        throw std::runtime_error("DDS is cut short");
    return d;
}

using Pixels = std::array<Rgba, 16>;

Pixels decode_block(const u8* b, int format) {
    Pixels out;
    const u8* color = format == 1 ? b : b + 8;
    u16 c0, c1;
    u32 index;
    std::memcpy(&c0, color, 2);
    std::memcpy(&c1, color + 2, 2);
    std::memcpy(&index, color + 4, 4);
    auto expand = [](u16 c) {
        const int r = c >> 11, g = c >> 5 & 63, b = c & 31;
        return Rgba{r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2, 255};
    };
    Rgba p[4] = {expand(c0), expand(c1)};
    const bool four = format != 1 || c0 > c1;
    for (int i = 0; i < 3; ++i) {
        p[2][i] = four ? (2 * p[0][i] + p[1][i]) / 3 : (p[0][i] + p[1][i]) / 2;
        p[3][i] = four ? (p[0][i] + 2 * p[1][i]) / 3 : 0;
    }
    p[2][3] = 255;
    p[3][3] = four ? 255 : 0;
    for (int i = 0; i < 16; ++i) out[i] = p[index >> i * 2 & 3];
    if (format == 3) {
        for (int i = 0; i < 16; ++i) out[i][3] = (b[i / 2] >> (i % 2) * 4 & 15) * 17;
    } else if (format == 5) {
        int a[8] = {b[0], b[1]};
        for (int i = 2; i < 8; ++i)
            a[i] = a[0] > a[1] ? ((8 - i) * a[0] + (i - 1) * a[1]) / 7
                   : i < 6     ? ((6 - i) * a[0] + (i - 1) * a[1]) / 5
                               : (i == 7) * 255;
        u64 bits = 0;
        std::memcpy(&bits, b + 2, 6);
        for (int i = 0; i < 16; ++i) out[i][3] = a[bits >> i * 3 & 7];
    }
    return out;
}

// Same colours in DXT1, as a fully opaque block.
void to_dxt1(const u8* src, u8* dst) {
    u16 c[2];
    u32 index;
    std::memcpy(c, src + 8, 4);
    std::memcpy(&index, src + 12, 4);
    if (c[0] < c[1]) {  // DXT1 reads this order as the 3-colour mode, so swap the ends
        std::swap(c[0], c[1]);
        index ^= 0x55555555;
    } else if (c[0] == c[1]) {
        index = 0;
    }
    std::memcpy(dst, c, 4);
    std::memcpy(dst + 4, &index, 4);
}

Bytes dds_header(const Dds& d, u32 skip, const char* code, u32 block) {
    Bytes h(d.file.begin(), d.file.begin() + 128);
    const u32 w = std::max(d.width >> skip, 1u), hgt = std::max(d.height >> skip, 1u), mips = d.mips - skip;
    const u32 linear = ((w + 3) / 4) * ((hgt + 3) / 4) * block;
    std::memcpy(&h[12], &hgt, 4);
    std::memcpy(&h[16], &w, 4);
    std::memcpy(&h[20], &linear, 4);
    std::memcpy(&h[28], &mips, 4);
    std::memcpy(&h[84], code, 4);
    return h;
}

Bytes pvr_header(u32 w, u32 h, u32 mips) {
    Bytes out;
    put(out, u32(0x03525650));  // PVR version 3
    put(out, u32(0));
    put(out, u64(5));  // PVRTC-II 4bpp
    put(out, u32(0));  // linear colour space, as the engine treats all textures
    put(out, u32(0));
    for (u32 v : {h, w, 1u, 1u, 1u, mips, 0u}) put(out, v);
    return out;
}

struct Job {
    std::string name, source;
    bool lightmap = false;  // baked lighting: never touched
    bool lodLight = false;  // only its alpha channel is used
    bool detail = false;    // only its colour is used
    bool coverage = true;   // alpha means see-through, not shine or baked light
};

// Adds the textures of an .ogf model and its parts
void model_textures(View ogf, std::set<std::string>& names) {
    for (const Chunk& c : read_chunks(ogf)) {
        if (c.id == 2) {
            size_t pos = 0;
            names.insert(lower(read_string(c.body, pos)));
        } else if (c.id == 9) {
            for (const Chunk& child : read_chunks(c.body)) model_textures(child.body, names);
        }
    }
}

std::map<std::string, std::string> detail_links(const GameFiles& files) {
    std::map<std::string, std::string> out;
    const Bytes raw = files.read("textures\\textures.ltx");
    std::string text(raw.begin(), raw.end()), line;
    bool active = false;
    auto trim = [](std::string s) {
        const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    };
    for (size_t pos = 0; pos < text.size();) {
        const size_t end = std::min(text.find('\n', pos), text.size());
        line = trim(text.substr(pos, std::min(end, text.find(';', pos)) - pos));
        pos = end + 1;
        if (line.starts_with("[")) active = line.starts_with("[association]");
        const size_t eq = line.find('=');
        if (!active || eq == std::string::npos) continue;
        const std::string value = line.substr(eq + 1);
        out[lower(trim(line.substr(0, eq)))] = lower(trim(value.substr(0, value.find(','))));
    }
    return out;
}

// Converts one texture. Blocks run in parallel, since a few textures hold most of the work.
TextureResult convert(const GameFiles& files, const Job& job, const std::string& base, const fs::path& out,
                      int dropMips) {
    const Dds d = parse_dds(files.read(job.source));
    TextureResult r;
    r.source = job.source;
    r.bytesIn = d.file.size();
    // Small textures keep all their detail
    u32 skip = std::max(d.width, d.height) > 256 ? std::min<u32>(dropMips, d.mips - 1) : 0;
    const bool terrain = job.name.starts_with("terrain\\");  // alpha holds baked sky light
    std::string path = base;
    Bytes file;

    bool alpha = false;
    if (!job.detail && (d.format == 3 || d.format == 5))
        for (size_t at = 128; at < d.mip_offset(d.mips) && !alpha; at += 16)
            for (const Rgba& p : decode_block(&d.file[at], d.format)) alpha |= p[3] != 255;

    if (job.lightmap || terrain || !d.format || d.faces != 1) {
        skip = 0;
        r.action = job.lightmap ? "lightmap kept" : terrain ? "terrain kept" : "kept";
        file = d.file;
        path += ".dds";
    } else if (d.format == 1) {
        r.action = skip ? "DXT1, top mip dropped" : "DXT1 kept";
        file = dds_header(d, skip, "DXT1", 8);
        for (u32 m = skip; m < d.mips; ++m) file.insert(file.end(), d.mip(m).begin(), d.mip(m).end());
        path += ".dds";
    } else if (job.lodLight && d.format == 5) {
        r.action = "alpha only, BC4 (lossless)";
        file = dds_header(d, skip, "ATI1", 8);
        for (u32 m = skip; m < d.mips; ++m)
            for (size_t at = 0; at < d.mip_size(m); at += 16) {
                const u8* b = &d.mip(m)[at];
                file.insert(file.end(), b, b + 8);
            }
        path += ".dds";
    } else if (!alpha) {
        r.action = "unused alpha, DXT1 (same colour)";
        file = dds_header(d, skip, "DXT1", 8);
        for (u32 m = skip; m < d.mips; ++m)
            for (size_t at = 0; at < d.mip_size(m); at += 16) {
                file.resize(file.size() + 8);
                to_dxt1(&d.mip(m)[at], file.data() + file.size() - 8);
            }
        path += ".dds";
    } else {
        r.action = "PVRTC2 4bpp";
        file = pvr_header(std::max(d.width >> skip, 1u), std::max(d.height >> skip, 1u), d.mips - skip);
        const size_t source = d.mip_offset(skip), blocks = (d.mip_offset(d.mips) - source) / 16;
        const size_t start = file.size();
        file.resize(start + blocks * 8);
        const size_t step = 1024;
        std::vector<double> errors((blocks + step - 1) / step), weights(errors.size());
        parallel_for(errors.size(), [&](size_t i) {
            for (size_t b = i * step; b < std::min(blocks, (i + 1) * step); ++b) {
                const Pixels px = decode_block(&d.file[source + b * 16], d.format);
                const u64 packed = pvrtc2_encode(px.data(), job.coverage);
                std::memcpy(&file[start + b * 8], &packed, 8);
                Pixels got;
                pvrtc2_decode(packed, got.data());
                for (int k = 0; k < 16; ++k) {
                    // Colour under invisible pixels does not matter
                    const double w = job.coverage ? px[k][3] / 255.0 : 1;
                    for (int c = 0; c < 4; ++c) {
                        const double e = px[k][c] - got[k][c];
                        errors[i] += e * e * (c < 3 ? w : 1);
                        weights[i] += c < 3 ? w : 1;
                    }
                }
            }
        });
        double error = 0, weight = 0;
        for (size_t i = 0; i < errors.size(); ++i) error += errors[i], weight += weights[i];
        r.psnr = 10 * std::log10(255 * 255 / std::max(error / weight, 1e-3));
        path += ".pvr";
    }
    r.width = std::max(d.width >> skip, 1u);
    r.height = std::max(d.height >> skip, 1u);
    r.mips = d.mips - skip;
    r.bytesOut = file.size();
    std::replace(path.begin(), path.end(), '\\', '/');
    r.output = path;
    write_file(out / fs::path(path), file);
    return r;
}

}  // namespace

std::vector<TextureResult> convert_textures(const GameFiles& files, const std::string& levelDir, View level,
                                            const fs::path& out, int dropMips,
                                            std::vector<std::string>& missing) {
    std::map<std::string, Job> jobs;
    auto add = [&](const std::string& raw, bool lightmap, bool coverage) -> Job& {
        const std::string name = lower(raw);
        Job& j = jobs.try_emplace(name).first->second;
        j.name = name;
        j.lightmap |= lightmap;
        j.coverage &= coverage;
        return j;
    };

    // "shader/base,lightmap,lightmap" for each material in the level
    const View shaders = find_chunk(level, 2);
    size_t pos = 4;
    for (u32 i = 0, n = get<u32>(shaders, 0); i < n; ++i) {
        const std::string text = read_string(shaders, pos);
        const size_t slash = text.find('/');
        if (slash == std::string::npos) continue;
        const std::string shader = lower(text.substr(0, slash));
        const bool solid = shader == "default" || shader.ends_with("def_vertex") || shader.ends_with("def_objects_lod");
        size_t at = slash + 1;
        for (int slot = 0; at <= text.size(); ++slot) {
            const size_t end = std::min(text.find(',', at), text.size());
            add(text.substr(at, end - at), slot > 0, !solid);
            at = end + 1;
        }
        if (shader == "details\\lod") add(text.substr(slash + 1) + "_nm", false, false).lodLight = true;
    }
    if (files.has(levelDir + "level.details")) {
        const Bytes details = files.read(levelDir + "level.details");
        for (const Chunk& c : read_chunks(find_chunk(details, 1))) {
            size_t p = 0;
            read_string(c.body, p);
            add(read_string(c.body, p), false, true);
        }
    }
    std::set<std::string> models;
    for (const std::string& name : files.list(levelDir + "meshes\\"))
        if (name.ends_with(".ogf")) model_textures(files.read(name), models);
    for (const std::string& name : models) add(name, false, false);
    const auto links = detail_links(files);
    std::vector<std::string> names;
    for (const auto& [name, job] : jobs) names.push_back(name);
    for (const std::string& name : names)
        if (const auto it = links.find(name); it != links.end()) {
            const bool only = !std::binary_search(names.begin(), names.end(), it->second);
            add(it->second, false, false).detail = only;
        }

    std::vector<std::pair<Job, std::string>> work;  // and the output path without its extension
    for (auto& [name, job] : jobs) {
        if (name.empty() || name[0] == '$') continue;
        std::string base = levelDir + name;
        if (!files.has(base + ".dds")) base = "textures\\" + name;
        if (!files.has(base + ".dds")) {
            missing.push_back(name);
            continue;
        }
        job.source = base + ".dds";
        work.push_back({job, base});
    }
    std::vector<TextureResult> results(work.size());
    parallel_for(work.size(), [&](size_t i) {
        try {
            results[i] = convert(files, work[i].first, work[i].second, out, dropMips);
        } catch (const std::exception& e) {
            throw std::runtime_error(work[i].first.source + ": " + e.what());
        }
    });
    return results;
}

Bytes read_pixels(Bytes file, u32& width, u32& height) {
    if (file.size() > 128 && !std::memcmp(file.data(), "DDS ", 4)) {  // plain pixels, four bytes each: red first
        u32 h[32];
        std::memcpy(h, file.data(), sizeof h);
        if (h[20] == 0x41 && h[22] == 32 && h[23] == 0xff && h[24] == 0xff00 && h[25] == 0xff0000) {
            width = h[4], height = h[3];
            if (width > 8192 || height > 8192 || file.size() < 128 + size_t(width) * height * 4) throw std::runtime_error("broken texture");
            return Bytes(file.begin() + 128, file.begin() + 128 + size_t(width) * height * 4);
        }
    }
    const Dds d = parse_dds(std::move(file));
    if (!d.format || d.width % 4 || d.height % 4) throw std::runtime_error("not a DXT texture");
    width = d.width, height = d.height;
    Bytes out(size_t(width) * height * 4);
    const View data = d.mip(0);
    for (u32 y = 0; y < height; y += 4)
        for (u32 x = 0; x < width; x += 4) {
            const Pixels p = decode_block(&data[(size_t(y) / 4 * (width / 4) + x / 4) * d.block()], d.format);
            for (int i = 0; i < 16; ++i)
                for (int c = 0; c < 4; ++c) out[((size_t(y) + i / 4) * width + x + i % 4) * 4 + c] = u8(p[i][c]);
        }
    return out;
}
