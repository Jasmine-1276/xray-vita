// A small software renderer with the shaders' formulas. It samples the textures from the
// same memory layout that the GPU gets and uses the same constants.
#include "soft_render.h"

#include <thread>
#include <vector>

#include "../../cordon_converter/src/pvrtc2.h"

struct Texel {
    u8 r, g, b, a;
};

typedef float V4[4];

struct Sampler {
    u32 w, h;
    std::vector<Texel> texels;
    void fetch(float u, float v, V4 o) const {
        u -= floorf(u), v -= floorf(v);
        const float x = u * w - .5f, y = v * h - .5f;
        const int x0 = (int)floorf(x), y0 = (int)floorf(y);
        const float fx = x - x0, fy = y - y0;
        o[0] = o[1] = o[2] = o[3] = 0;
        for (int k = 0; k < 4; ++k) {
            const Texel& t = texels[((y0 + (k >> 1)) & (h - 1)) * w + ((x0 + (k & 1)) & (w - 1))];
            const float f = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy) / 255;
            o[0] += t.r * f, o[1] += t.g * f, o[2] += t.b * f, o[3] += t.a * f;
        }
    }
};

// Textures ----------------------------------------------------------------------

static Texel c565(u32 c) { return Texel{u8((c >> 11) * 255 / 31), u8((c >> 5 & 63) * 255 / 63), u8((c & 31) * 255 / 31), 255}; }

static void ramp(const u8* b, u32 out[16]) {
    u32 p[8] = {b[0], b[1]};
    for (int i = 1; i < 7; ++i)
        p[i + 1] = b[0] > b[1] ? ((7 - i) * b[0] + i * b[1]) / 7 : i < 5 ? ((5 - i) * b[0] + i * b[1]) / 5 : i == 5 ? 0 : 255;
    u64 bits = 0;
    for (int i = 0; i < 6; ++i) bits |= u64(b[2 + i]) << 8 * i;
    for (int i = 0; i < 16; ++i) out[i] = p[bits >> 3 * i & 7];
}

static void color_block(const u8* b, Texel px[16], bool dxt1) {
    const u32 a = b[0] | b[1] << 8, c = b[2] | b[3] << 8;
    Texel p[4] = {c565(a), c565(c)};
    const bool four = !dxt1 || a > c;
    for (int k = 0; k < 3; ++k) {
        const u32 x = (&p[0].r)[k], y = (&p[1].r)[k];
        (&p[2].r)[k] = four ? (2 * x + y) / 3 : (x + y) / 2;
        (&p[3].r)[k] = four ? (x + 2 * y) / 3 : 0;
    }
    p[2].a = 255, p[3].a = four ? 255 : 0;
    const u32 bits = b[4] | b[5] << 8 | b[6] << 16 | u32(b[7]) << 24;
    for (int i = 0; i < 16; ++i) px[i] = p[bits >> 2 * i & 3];
}

static void decode(const TexInfo& t, const u8* data, u32 skip, Sampler& s) {
    for (u32 m = 0; m < skip; ++m)
        data += (_max(t.width >> m, 1u) + 3) / 4 * ((_max(t.height >> m, 1u) + 3) / 4) * block_bytes(t.format);
    s.w = _max(t.width >> skip, 1u), s.h = _max(t.height >> skip, 1u);
    s.texels.resize(s.w * s.h);
    const u32 bw = (s.w + 3) / 4, bh = (s.h + 3) / 4;
    for (u32 y = 0; y < bh; ++y)
        for (u32 x = 0; x < bw; ++x) {
            const u8* b = data + morton_index(x, y, bw, bh) * block_bytes(t.format);
            Texel px[16];
            u32 values[16];
            if (t.format == tfDXT1)
                color_block(b, px, true);
            else if (t.format == tfDXT5) {
                color_block(b + 8, px, false);
                ramp(b, values);
                for (int i = 0; i < 16; ++i) px[i].a = u8(values[i]);
            } else if (t.format == tfBC4) {
                ramp(b, values);
                for (int i = 0; i < 16; ++i) px[i].r = px[i].g = px[i].b = px[i].a = u8(values[i]);
            } else {
                uint64_t block;
                memcpy(&block, b, 8);
                Rgba wide[16];
                pvrtc2_decode(block, wide);
                for (int i = 0; i < 16; ++i) px[i] = Texel{u8(wide[i][0]), u8(wide[i][1]), u8(wide[i][2]), u8(wide[i][3])};
            }
            for (u32 i = 0; i < 16; ++i)
                if (x * 4 + i % 4 < s.w && y * 4 + i / 4 < s.h) s.texels[(y * 4 + i / 4) * s.w + x * 4 + i % 4] = px[i];
        }
}

// Pixels ------------------------------------------------------------------------

struct Vertex {
    float p[4];  // clip space
    float a[10];  // interpolated, except the last
};

struct Shader {
    const Environment& env;
    int program, pass;
    const Sampler* t[3][4];  // each texture at four sizes
};

static float dot4(const float* r, float x, float y, float z) { return r[0] * x + r[1] * y + r[2] * z + r[3]; }

// False: discarded.
static bool shade(const Shader& s, const float* a, int mip, float o[4]) {
    const Environment& e = s.env;
    V4 base, lamp, sky;
    Fvector light;
    light.set(0, 0, 0);
    float fog = 0;
    s.t[0][mip]->fetch(a[0], a[1], base);
    if (s.program == prLightmap) {
        s.t[1][mip]->fetch(a[2], a[3], lamp);
        s.t[2][mip]->fetch(a[2], a[3], sky);
        for (int k = 0; k < 3; ++k)
            light[k] = e.ambient[k] + lamp[k] + e.sun[k] * a[4] * lamp[3] + e.hemi[k] * (sky[0] + sky[1] + sky[2]) / 3;
        fog = a[5];
    } else if (s.program == prTerrain) {
        s.t[1][mip]->fetch(a[0], a[1], lamp);
        for (int k = 0; k < 3; ++k) light[k] = e.ambient[k] + lamp[k] + e.sun[k] * a[4] * lamp[3] + e.hemi[k] * base[3];
        base[3] = 1;
        fog = a[5];
    } else if (s.program == prLod) {
        V4 second, sky2;
        s.t[0][mip]->fetch(a[2], a[3], second);
        s.t[1][mip]->fetch(a[0], a[1], sky);
        s.t[1][mip]->fetch(a[2], a[3], sky2);
        const u8* f = (const u8*)&a[9];
        fog = a[8];
        const float blend = f[0] / 255.f;
        for (int k = 0; k < 4; ++k) base[k] += (second[k] - base[k]) * blend;
        base[3] *= f[2] / 255.f;
        const float h = sky[0] + (sky2[0] - sky[0]) * blend;
        for (int k = 0; k < 3; ++k) light[k] = (a[4 + k] + e.hemi[k] * a[7] * h + e.sun[k] * .7f * f[1] / 255.f + e.ambient[k]) * .775f;
    } else {
        light.set(a[2], a[3], a[4]);
        fog = a[5];
        if (s.program == prUnlit) light.set(.5f, .5f, .5f);
    }
    if ((s.pass == paCutout || s.pass == paLods) && base[3] < .5f) return false;
    for (int k = 0; k < 3; ++k) {
        const float c = light[k] * base[k] * 2;
        o[k] = s.pass == paAdd ? base[k] * .4f * (1 - fog) : _min(c + (e.fog[k] - c) * fog, 1.f);
    }
    o[3] = base[3];
    return true;
}

struct Target {
    u32 w, h;
    std::vector<float> depth, color;
};

static void raster(Target& rt, const Shader& s, const Vertex* in, u32 y0, u32 y1) {
    // Clip against the near plane only
    Vertex poly[4];
    int n = 0;
    for (int i = 0; i < 3; ++i) {
        const Vertex &a = in[i], &b = in[(i + 1) % 3];
        const float da = a.p[2] + a.p[3], db = b.p[2] + b.p[3];
        if (da >= 0) poly[n++] = a;
        if ((da >= 0) != (db >= 0)) {
            const float f = da / (da - db);
            Vertex& c = poly[n++];
            for (int k = 0; k < 4; ++k) c.p[k] = a.p[k] + (b.p[k] - a.p[k]) * f;
            for (int k = 0; k < 9; ++k) c.a[k] = a.a[k] + (b.a[k] - a.a[k]) * f;
            c.a[9] = a.a[9];
        }
    }
    for (int tri = 2; tri < n; ++tri) {
        const Vertex* v[3] = {&poly[0], &poly[tri - 1], &poly[tri]};
        float x[3], y[3], z[3], iw[3];
        for (int i = 0; i < 3; ++i) {
            iw[i] = 1 / v[i]->p[3];
            x[i] = (v[i]->p[0] * iw[i] * .5f + .5f) * rt.w;
            y[i] = (.5f - v[i]->p[1] * iw[i] * .5f) * rt.h;
            z[i] = v[i]->p[2] * iw[i];
        }
        const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        // y points down, so clockwise on screen is positive. The GPU culls the others.
        if (area == 0 || (area < 0 && s.program != prLod)) continue;
        const int lx = (int)_max(0.f, floorf(_min(x[0], _min(x[1], x[2])))), hx = (int)_min(rt.w - 1.f, ceilf(_max(x[0], _max(x[1], x[2]))));
        const int ly = (int)_max((float)y0, floorf(_min(y[0], _min(y[1], y[2])))), hy = (int)_min(y1 - 1.f, ceilf(_max(y[0], _max(y[1], y[2]))));
        if (lx > hx || ly > hy) continue;
        // One mip for the whole triangle, from the area it has in the texture
        const float* ta[3] = {v[0]->a, v[1]->a, v[2]->a};
        const float ua = (ta[1][0] - ta[0][0]) * (ta[2][1] - ta[0][1]) - (ta[2][0] - ta[0][0]) * (ta[1][1] - ta[0][1]);
        const float texels = _abs(ua) * s.t[0][0]->w * s.t[0][0]->h / _max(_abs(area), 1e-3f);
        const int mip = texels > 200 ? 3 : texels > 12 ? 2 : texels > 3 ? 1 : 0;
        for (int py = ly; py <= hy; ++py)
            for (int px = lx; px <= hx; ++px) {
                const float cx = px + .5f, cy = py + .5f;
                const float w0 = ((x[1] - cx) * (y[2] - cy) - (x[2] - cx) * (y[1] - cy)) / area;
                const float w1 = ((x[2] - cx) * (y[0] - cy) - (x[0] - cx) * (y[2] - cy)) / area, w2 = 1 - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                const float d = z[0] * w0 + z[1] * w1 + z[2] * w2;
                float& stored = rt.depth[py * rt.w + px];
                if (d > stored || d > 1) continue;
                const float q0 = w0 * iw[0], q1 = w1 * iw[1], q2 = w2 * iw[2], q = 1 / (q0 + q1 + q2);
                float a[10], o[4];
                for (int k = 0; k < 9; ++k) a[k] = (ta[0][k] * q0 + ta[1][k] * q1 + ta[2][k] * q2) * q;
                a[9] = ta[0][9];
                if (!shade(s, a, mip, o)) continue;
                float* c = &rt.color[(py * rt.w + px) * 3];
                for (int k = 0; k < 3; ++k) c[k] = s.pass == paAdd ? c[k] + o[k] : s.pass == paBlend ? c[k] + (o[k] - c[k]) * o[3] : o[k];
                if (s.pass < paBlend) stored = d;
            }
    }
}

// Vertices ----------------------------------------------------------------------

static void transform(const Level& level, const Visual& vis, int program, const MeshConstants& c, const Environment& env, u32 index, Vertex& o) {
    const u8* p = vis.vertices + index * kVertexStride;
    const s16* w = (const s16*)p;
    const float fog_scale = 1 / (env.fog_far - env.fog_near), k = 32 / 32768.f;
    for (int r = 0; r < 4; ++r) o.p[r] = dot4(c.wvp[r], w[0], w[1], w[2]);
    Fvector n;
    n.set(p[10] / 127.5f - 1, p[9] / 127.5f - 1, p[8] / 127.5f - 1);
    const float nl = n.x * c.sun[0] + n.y * c.sun[1] + n.z * c.sun[2], hemi = p[11] / 255.f;
    ZeroMemory(o.a, sizeof o.a);
    const bool tree = program == prTree;
    const s16* tc = w + (program == prVertex || program == prUnlit ? 8 : 6);
    o.a[0] = (tc[0] + (tree ? 0 : p[6] / 255.f)) * k, o.a[1] = (tc[1] + (tree ? 0 : p[7] / 255.f)) * k;
    o.a[5] = clampr((o.p[3] - env.fog_near) * fog_scale, 0.f, 1.f);
    if (program == prLightmap || program == prTerrain) {
        o.a[2] = w[8] / 32768.f, o.a[3] = w[9] / 32768.f;
        o.a[4] = _max(nl, 0.f);
    } else if (tree) {
        const Tree& t = level.trees[vis.extra];
        for (int q = 0; q < 3; ++q)
            o.a[2 + q] = t.scale[q] * hemi + t.bias[q] + env.ambient[q] + env.hemi[q] * (t.scale[3] * hemi + t.bias[3]) +
                         env.sun[q] * _max(.25f + .75f * nl, 0.f) * (hemi * t.sun_scale + t.sun_bias);
    } else
        for (int q = 0; q < 3; ++q)
            o.a[2 + q] = p[14 - q] / 255.f + env.hemi[q] * hemi + env.sun[q] * _max(nl, 0.f) * p[15] / 255.f + env.ambient[q];
}

void soft_render(const Level& level, const xr_vector<xr_vector<u8> >& data, const View& view, const Environment& env,
                 const DrawList& list, Image& out) {
    static std::vector<Sampler> samplers[4];
    const u32 threads = 16;
    if (samplers[0].empty()) {
        for (int m = 0; m < 4; ++m) samplers[m].resize(level.textures.size());
        std::vector<std::thread> pool;
        for (u32 t = 0; t < threads; ++t)
            pool.emplace_back([&, t] {
                static const u32 skip[4] = {0, 1, 2, 4};
                for (u32 i = t; i < level.textures.size(); i += threads)
                    for (u32 m = 0; m < 4; ++m) decode(level.textures[i], &data[i][0], _min(skip[m], level.textures[i].mips - 1), samplers[m][i]);
            });
        for (auto& t : pool) t.join();
    }
    Target rt;
    rt.w = view.width, rt.h = view.height;
    rt.depth.assign(rt.w * rt.h, 1);
    rt.color.resize(rt.w * rt.h * 3);
    SkyVertex sky[3];
    build_sky(view, sky);
    for (u32 y = 0; y < rt.h; ++y)
        for (u32 x = 0; x < rt.w; ++x) {
            const float fx = (x + .5f) / rt.w / 2, fy = (1 - (y + .5f) / rt.h) / 2;  // weights of corners 2 and 1
            Fvector d;
            for (int k = 0; k < 3; ++k)
                d[k] = sky[0].direction[k] + (sky[2].direction[k] - sky[0].direction[k]) * fx + (sky[1].direction[k] - sky[0].direction[k]) * fy;
            d.normalize();
            const float h = clampr(d.y * 1.6f, 0.f, 1.f);
            static const float top[3] = {.30f, .43f, .62f};
            for (int k = 0; k < 3; ++k) rt.color[(y * rt.w + x) * 3 + k] = env.fog[k] + (top[k] - env.fog[k]) * h;
        }

    auto band = [&](u32 y0, u32 y1) {
        auto shader = [&](const Material& m, int program, int pass) {
            Shader s = {env, program, pass, {}};
            for (int t = 0; t < 3; ++t)
                for (int k = 0; k < 4; ++k) s.t[t][k] = m.textures[t] < 0 ? 0 : &samplers[k][m.textures[t]];
            return s;
        };
        auto billboards = [&] {
            for (u32 i = list.lods.size(); i-- > 0;) {
                BillboardVertex q[4];
                build_billboard(level, list.lods[i], list, view.position, q);
                const Shader s = shader(level.materials[level.visuals[list.lods[i].visual].material], prLod, paLods);
                Visual id;
                ZeroMemory(&id, sizeof id);
                id.quant.step = 1;
                MeshConstants c;
                mesh_constants(level, id, view, env, c);
                Vertex v[4];
                for (int k = 0; k < 4; ++k) {
                    for (int r = 0; r < 4; ++r) v[k].p[r] = dot4(c.wvp[r], VPUSH(q[k].position));
                    for (int j = 0; j < 4; ++j) v[k].a[j] = q[k].texcoord[j], v[k].a[4 + j] = q[k].color[j] / 255.f;
                    v[k].a[8] = clampr((v[k].p[3] - env.fog_near) / (env.fog_far - env.fog_near), 0.f, 1.f);
                    CopyMemory(&v[k].a[9], q[k].factors, 4);
                }
                const Vertex two[6] = {v[0], v[1], v[2], v[0], v[2], v[3]};
                raster(rt, s, two, y0, y1);
                raster(rt, s, two + 3, y0, y1);
            }
        };
        bool done = false;
        std::vector<Vertex> cache;
        std::vector<u8> ready;
        for (u32 i = 0; i < list.items.size(); ++i) {
            const DrawItem& item = list.items[i];
            const Visual& vis = level.visuals[item.visual];
            const Material& m = level.materials[vis.material];
            if (m.pass > paLods && !done) billboards(), done = true;
            if (m.textures[0] < 0) continue;
            const Shader s = shader(m, m.program, m.pass);
            MeshConstants c;
            mesh_constants(level, vis, view, env, c);
            cache.resize(vis.vertex_count);
            ready.assign(vis.vertex_count, 0);
            for (u32 k = 0; k + 2 < item.index_count; k += 3) {
                Vertex tri[3];
                for (int j = 0; j < 3; ++j) {
                    const u32 index = vis.indices[item.first_index + k + j];
                    if (!ready[index]) ready[index] = 1, transform(level, vis, m.program, c, env, index, cache[index]);
                    tri[j] = cache[index];
                }
                raster(rt, s, tri, y0, y1);
            }
        }
        if (!done) billboards();
    };
    std::vector<std::thread> pool;
    for (u32 t = 0; t < threads; ++t) pool.emplace_back(band, rt.h * t / threads, rt.h * (t + 1) / threads);
    for (auto& t : pool) t.join();
    out.width = rt.w, out.height = rt.h;
    out.rgb.resize(rt.w * rt.h * 3);
    for (u32 i = 0; i < out.rgb.size(); ++i) out.rgb[i] = u8(clampr(rt.color[i], 0.f, 1.f) * 255 + .5f);
}
