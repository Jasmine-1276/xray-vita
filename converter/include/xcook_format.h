// Formats written by the Cordon converter, plus the runtime collision queries.
// Shared by the converter (PC) and the engine (Vita): C++11, little-endian, no
// dependencies. Files can be used in place once read into 4-byte aligned memory.
//
// level.xcol   replaces level.cform (see below)
// level.geom   same chunks, counts and order as the original. Vertices are 20
//              bytes, described by the declaration in the file as before:
//                SHORT4   @0  POSITION0   xyz; w is the two bytes below
//                UBYTE4N  @4  TEXCOORD7   zw = du, dv (were TANGENT.w, BINORMAL.w)
//                D3DCOLOR @8  NORMAL0     unchanged
//                ...          COLOR0 / TEXCOORD0 / TEXCOORD1, unchanged
//              On the Vita, bind S16 x3 at 0 and U8N x2 at 6 instead.
// level        same chunks, but XRLC_version is kLevelVersion so that an engine
//              without support refuses it. Each visual that has vertices gains a
//              kOgfQuantChunk holding a MeshQuant:
//                position = origin + short3 * step   (before any tree transform)
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace xcook {

const uint16_t kLevelVersion = 1014;  // the original files say 14
const uint32_t kOgfQuantChunk = 0x58;
const uint32_t kColMagic = 0x4C4F4358;  // "XCOL"
const uint32_t kColVersion = 1;
const uint32_t kMaxClusters = 1024;
const uint32_t kMaxDepth = 32;

struct MeshQuant {
    float origin[3];
    float step;
};

// Collision is split into clusters, each with its own 4-wide BVH, so that every
// index inside one fits in 16 bits. Clusters can also be streamed one by one.
struct ColHeader {
    uint32_t magic, version;
    uint32_t clusterCount, attrCount, nodeCount, triCount, vertCount;
    float lo[3], hi[3];
    uint32_t clusterOffset, attrOffset, nodeOffset, triOffset, vertOffset, fileSize;
};

struct ColCluster {
    float lo[3], hi[3];
    float origin[3];
    float step;  // world = origin + vertex * step
    uint32_t nodeStart, triStart, vertStart;
    uint32_t nodeCount, triCount, vertCount;
};

// Child box on one axis, in vertex units: org + (lo << exp) to org + (hi << exp)
struct ColNode {
    uint16_t org[3];
    uint8_t exp[3];
    uint8_t leafMask;  // bit i: child i is a leaf
    uint8_t lo[3][4], hi[3][4];
    uint16_t child[4];   // node index, or first triangle of a leaf
    uint8_t leafCounts;  // 2 bits per child: triangles - 1
    uint8_t childCount;
};

struct ColTri {
    uint16_t v[3];
    uint16_t attr;  // index into the attribute table
};

struct ColVert {
    uint16_t p[3];
};

static_assert(sizeof(ColNode) == 44, "ColNode layout");
static_assert(sizeof(ColTri) == 8, "ColTri layout");
static_assert(sizeof(ColVert) == 6, "ColVert layout");

struct Collision {
    const ColHeader* header;
    const ColCluster* clusters;
    // One per distinct CDB::TRI::dummy (material, flags, sector). Run the
    // engine's material remap over this table instead of over every triangle.
    const uint32_t* attrs;
    const ColNode* nodes;
    const ColTri* tris;
    const ColVert* verts;
};

struct Hit {
    float t, u, v;
    uint32_t id;  // cluster << 16 | triangle
    uint32_t attr;
};

inline bool open_collision(const void* data, size_t size, Collision& out) {
    const uint8_t* base = static_cast<const uint8_t*>(data);
    const ColHeader* h = static_cast<const ColHeader*>(data);
    if (size < sizeof(ColHeader) || h->magic != kColMagic || h->version != kColVersion ||
        h->fileSize != size || h->clusterCount > kMaxClusters)
        return false;
    out.header = h;
    out.clusters = reinterpret_cast<const ColCluster*>(base + h->clusterOffset);
    out.attrs = reinterpret_cast<const uint32_t*>(base + h->attrOffset);
    out.nodes = reinterpret_cast<const ColNode*>(base + h->nodeOffset);
    out.tris = reinterpret_cast<const ColTri*>(base + h->triOffset);
    out.verts = reinterpret_cast<const ColVert*>(base + h->vertOffset);
    return true;
}

// World-space corners and attribute of a triangle id.
inline uint32_t get_triangle(const Collision& c, uint32_t id, float out[3][3]) {
    const ColCluster& k = c.clusters[id >> 16];
    const ColTri& t = c.tris[k.triStart + (id & 0xFFFF)];
    for (int i = 0; i < 3; ++i)
        for (int a = 0; a < 3; ++a)
            out[i][a] = k.origin[a] + c.verts[k.vertStart + t.v[i]].p[a] * k.step;
    return c.attrs[t.attr];
}

namespace detail {

inline float safe_inverse(float d) {
    return 1.0f / (std::fabs(d) > 1e-20f ? d : (d < 0 ? -1e-20f : 1e-20f));
}

// Widened slightly, so that rounding can never lose a hit on a box edge.
inline bool slab(const float lo[3], const float hi[3], const float o[3], const float inv[3],
                 float tmax, float& tnear) {
    float t0 = 0, t1 = tmax;
    for (int a = 0; a < 3; ++a) {
        const float p = (lo[a] - o[a]) * inv[a], q = (hi[a] - o[a]) * inv[a];
        t0 = std::max(t0, std::min(p, q));
        t1 = std::min(t1, std::max(p, q));
    }
    tnear = t0;
    return t0 <= t1 * 1.000002f + 1e-6f;
}

inline void child_box(const ColNode& n, int i, float lo[3], float hi[3]) {
    for (int a = 0; a < 3; ++a) {
        lo[a] = float(n.org[a] + (uint32_t(n.lo[a][i]) << n.exp[a]));
        hi[a] = float(n.org[a] + (uint32_t(n.hi[a][i]) << n.exp[a]));
    }
}

}  // namespace detail

// Nearest hit within tmax (or any hit, when `any` is set). `cull` skips back
// faces, like CDB::OPT_CULL. t is in units of d.
inline bool raycast(const Collision& c, const float o[3], const float d[3], float tmax, bool cull,
                    bool any, Hit& hit) {
    struct Near {
        float t;
        uint32_t i;
        bool operator<(const Near& r) const { return t < r.t; }
    };
    Near order[kMaxClusters];
    uint32_t count = 0;
    float inv[3];
    for (int a = 0; a < 3; ++a) inv[a] = detail::safe_inverse(d[a]);
    for (uint32_t i = 0; i < c.header->clusterCount; ++i) {
        float t;
        if (detail::slab(c.clusters[i].lo, c.clusters[i].hi, o, inv, tmax, t)) {
            order[count].t = t;
            order[count++].i = i;
        }
    }
    std::sort(order, order + count);

    float best = tmax;
    bool found = false;
    for (uint32_t k = 0; k < count && order[k].t <= best; ++k) {
        const ColCluster& cl = c.clusters[order[k].i];
        const ColNode* nodes = c.nodes + cl.nodeStart;
        const ColTri* tris = c.tris + cl.triStart;
        const ColVert* verts = c.verts + cl.vertStart;
        // Move the ray into vertex units. t does not change.
        const float scale = 1.0f / cl.step;
        float lo[3], ld[3], li[3];
        for (int a = 0; a < 3; ++a) {
            lo[a] = (o[a] - cl.origin[a]) * scale;
            ld[a] = d[a] * scale;
            li[a] = detail::safe_inverse(ld[a]);
        }
        struct Todo {
            float t;
            uint16_t node;
        } stack[kMaxDepth * 3 + 1];
        int top = 0;
        stack[top].t = 0;
        stack[top++].node = 0;
        while (top) {
            const Todo todo = stack[--top];
            if (todo.t > best) continue;
            const ColNode& n = nodes[todo.node];
            Todo next[4];
            int nexts = 0;
            for (int i = 0; i < n.childCount; ++i) {
                float bl[3], bh[3], t;
                detail::child_box(n, i, bl, bh);
                if (!detail::slab(bl, bh, lo, li, best, t)) continue;
                if (!(n.leafMask >> i & 1)) {
                    int j = nexts++;  // keep the farthest first
                    for (; j > 0 && next[j - 1].t < t; --j) next[j] = next[j - 1];
                    next[j].t = t;
                    next[j].node = n.child[i];
                    continue;
                }
                const uint32_t first = n.child[i], last = first + (n.leafCounts >> i * 2 & 3);
                for (uint32_t ti = first; ti <= last; ++ti) {
                    const ColTri& tri = tris[ti];
                    const uint16_t *p0 = verts[tri.v[0]].p, *p1 = verts[tri.v[1]].p,
                                   *p2 = verts[tri.v[2]].p;
                    const float e1[3] = {float(p1[0] - p0[0]), float(p1[1] - p0[1]),
                                         float(p1[2] - p0[2])};
                    const float e2[3] = {float(p2[0] - p0[0]), float(p2[1] - p0[1]),
                                         float(p2[2] - p0[2])};
                    const float pv[3] = {ld[1] * e2[2] - ld[2] * e2[1],
                                         ld[2] * e2[0] - ld[0] * e2[2],
                                         ld[0] * e2[1] - ld[1] * e2[0]};
                    const float det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
                    if (det == 0 || (cull && det < 0)) continue;
                    const float id = 1.0f / det;
                    const float tv[3] = {lo[0] - p0[0], lo[1] - p0[1], lo[2] - p0[2]};
                    const float u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * id;
                    if (!(u >= 0 && u <= 1)) continue;
                    const float qv[3] = {tv[1] * e1[2] - tv[2] * e1[1],
                                         tv[2] * e1[0] - tv[0] * e1[2],
                                         tv[0] * e1[1] - tv[1] * e1[0]};
                    const float v = (ld[0] * qv[0] + ld[1] * qv[1] + ld[2] * qv[2]) * id;
                    if (!(v >= 0 && u + v <= 1)) continue;
                    const float tt = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * id;
                    if (!(tt >= 0 && tt <= best)) continue;
                    best = tt;
                    found = true;
                    hit.t = tt;
                    hit.u = u;
                    hit.v = v;
                    hit.id = order[k].i << 16 | ti;
                    hit.attr = c.attrs[tri.attr];
                    if (any) return true;
                }
            }
            for (int i = 0; i < nexts; ++i) stack[top++] = next[i];
        }
    }
    return found;
}

// Calls fn(id) for each triangle whose bounding box touches [lo, hi]. Follow it
// with the engine's exact triangle test, as COLLIDER::box_query does.
template <class Fn>
inline void box_query(const Collision& c, const float lo[3], const float hi[3], Fn fn) {
    for (uint32_t ci = 0; ci < c.header->clusterCount; ++ci) {
        const ColCluster& cl = c.clusters[ci];
        float ql[3], qh[3];
        bool outside = false;
        for (int a = 0; a < 3; ++a) {
            outside |= lo[a] > cl.hi[a] || hi[a] < cl.lo[a];
            ql[a] = (lo[a] - cl.origin[a]) / cl.step - 0.01f;
            qh[a] = (hi[a] - cl.origin[a]) / cl.step + 0.01f;
        }
        if (outside) continue;
        const ColNode* nodes = c.nodes + cl.nodeStart;
        const ColTri* tris = c.tris + cl.triStart;
        const ColVert* verts = c.verts + cl.vertStart;
        uint16_t stack[kMaxDepth * 3 + 1];
        int top = 0;
        stack[top++] = 0;
        while (top) {
            const ColNode& n = nodes[stack[--top]];
            for (int i = 0; i < n.childCount; ++i) {
                float bl[3], bh[3];
                detail::child_box(n, i, bl, bh);
                if (bl[0] > qh[0] || bh[0] < ql[0] || bl[1] > qh[1] || bh[1] < ql[1] ||
                    bl[2] > qh[2] || bh[2] < ql[2])
                    continue;
                if (!(n.leafMask >> i & 1)) {
                    stack[top++] = n.child[i];
                    continue;
                }
                const uint32_t first = n.child[i], last = first + (n.leafCounts >> i * 2 & 3);
                for (uint32_t ti = first; ti <= last; ++ti) {
                    bool touch = true;
                    for (int a = 0; a < 3; ++a) {
                        const float x = verts[tris[ti].v[0]].p[a], y = verts[tris[ti].v[1]].p[a],
                                    z = verts[tris[ti].v[2]].p[a];
                        touch &= std::min(x, std::min(y, z)) <= qh[a] &&
                                 std::max(x, std::max(y, z)) >= ql[a];
                    }
                    if (touch) fn(ci << 16 | ti);
                }
            }
        }
    }
}

}  // namespace xcook
