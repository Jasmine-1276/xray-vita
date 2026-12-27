// Values the shaders need, worked out on the CPU. Shared by the Vita renderer and the
// PC test's software renderer, so that both check the same numbers.
#pragma once
#include "level.h"

struct Environment {
    Fvector sun_direction;  // towards the sun
    Fvector sun, hemi, ambient, fog;
    float fog_near, fog_far;
};

// A clear afternoon. The game's weather files are not converted yet.
inline Environment afternoon() {
    Environment e;
    e.sun_direction.set(.45f, .72f, -.53f).normalize();
    e.sun.set(.85f, .78f, .62f);
    e.hemi.set(.48f, .50f, .55f);
    e.ambient.set(.04f, .04f, .05f);
    e.fog.set(.62f, .68f, .74f);
    e.fog_near = 60, e.fog_far = 600;
    return e;
}

typedef float Vec4[4];

struct MeshConstants {
    Vec4 wvp[4];  // rows, for GL-style clip space (-w <= z <= w)
    Vec4 sun;     // in the mesh's space
};

inline void mesh_constants(const Level& level, const Visual& v, const View& view, const Environment& env, MeshConstants& out) {
    Fmatrix local, world, full;  // position = origin + xyz * step
    local.identity();
    local._11 = local._22 = local._33 = v.quant.step;
    local.c.set(v.quant.origin[0], v.quant.origin[1], v.quant.origin[2]);
    Fvector sun = env.sun_direction;
    if (v.type == 7 || v.type == 11) {
        const Fmatrix& x = level.trees[v.extra].xform;
        world.mul_43(x, local);
        // dot(n * M, s) = dot(n, M * s), and the trees are scaled, so normalise
        const Fvector s = sun;
        sun.set(x.i.dotproduct(s), x.j.dotproduct(s), x.k.dotproduct(s));
        sun.normalize_safe();
    } else
        world = local;
    full.mul(view.full, world);
    const float* m = &full._11;
    for (int c = 0; c < 4; ++c) {
        out.wvp[0][c] = m[c * 4 + 0];
        out.wvp[1][c] = m[c * 4 + 1];
        out.wvp[2][c] = 2 * m[c * 4 + 2] - m[c * 4 + 3];
        out.wvp[3][c] = m[c * 4 + 3];
    }
    out.sun[0] = sun.x, out.sun[1] = sun.y, out.sun[2] = sun.z, out.sun[3] = 0;
}

struct BillboardVertex {
    Fvector position;
    float texcoord[4];
    u8 color[4];    // rgb light, sky light
    u8 factors[4];  // blend between the two views, sun, opacity
};

// Four vertices, as R_dsgraph_structure::r_dsgraph_render_lods()
inline void build_billboard(const Level& level, const LodItem& item, const DrawList& list, const Fvector& eye, BillboardVertex* out) {
    const Visual& v = level.visuals[item.visual];
    const Lod& lod = level.lods[item.lod];
    Fvector dir, shift;
    dir.sub(v.center, eye).normalize();
    shift.mul(dir, -.5f * v.radius);
    float dots[3] = {-2, -2, -2};
    int best[3] = {0, 0, 0};
    for (int f = 0; f < 8; ++f) {
        const float d = dir.dotproduct(lod.facets[f].normal);
        int at = 3;
        while (at > 0 && d > dots[at - 1]) --at;
        for (int k = 2; k > at; --k) dots[k] = dots[k - 1], best[k] = best[k - 1];
        if (at < 3) dots[at] = d, best[at] = f;
    }
    const float range = _max(dots[0] - dots[2], EPS_S);
    const float alpha = clampr(.5f + .5f * (1 - (dots[1] - dots[2]) / range), 0.f, 1.f);
    const float fade = clampr(1 - (item.ssa - list.lod_fade_end) / _max(list.lod_fade_start - list.lod_fade_end, EPS_S * EPS_S), 0.f, 1.f);
    const LodFacet &a = lod.facets[best[0]], &b = lod.facets[best[1]];
    for (int k = 0; k < 4; ++k) {
        const LodVertex &p = b.v[k], &q = a.v[k];
        BillboardVertex& o = out[k];
        o.position.lerp(p.position, q.position, alpha);
        o.position.add(shift);
        o.texcoord[0] = p.u, o.texcoord[1] = p.v, o.texcoord[2] = q.u, o.texcoord[3] = q.v;
        const u8 *c = (const u8*)&p.rgb_hemi, *d = (const u8*)&q.rgb_hemi;  // BGRA
        for (int i = 0; i < 4; ++i) {
            const int from = i == 3 ? 3 : 2 - i;
            o.color[i] = u8(c[from] + (d[from] - c[from]) * alpha);
        }
        o.factors[0] = u8(alpha * 255);
        o.factors[1] = u8(p.sun + (q.sun - p.sun) * alpha);
        o.factors[2] = u8(fade * 255);
        o.factors[3] = 255;
    }
}

// One triangle that covers the screen at the far end of the depth range.
struct SkyVertex {
    float position[4];
    Fvector direction;
};
inline void build_sky(const View& view, SkyVertex out[3]) {
    static const float corners[3][2] = {{-1, -1}, {-1, 3}, {3, -1}};
    const Fmatrix& m = view.view;
    for (int i = 0; i < 3; ++i) {
        const float x = corners[i][0], y = corners[i][1];
        const float rx = x / view.project._11, ry = y / view.project._22;
        out[i].position[0] = x, out[i].position[1] = y, out[i].position[2] = .99999f, out[i].position[3] = 1;
        out[i].direction.set(m._11 * rx + m._12 * ry + m._13, m._21 * rx + m._22 * ry + m._23, m._31 * rx + m._32 * ry + m._33);
    }
}
