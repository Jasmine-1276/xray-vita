// level.cform -> level.xcol
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <future>
#include <random>
#include <unordered_map>

#include "common.h"
#include "xcook_format.h"

using namespace xcook;

namespace {

constexpr float kStep = 1.0f / 512;       // 2 mm grid, shared by all normal clusters
constexpr float kMaxExtent = 127.9f;      // what 16 bits can span at kStep
constexpr float kLargeTriangle = 64.0f;   // kept apart, so they do not coarsen others
constexpr size_t kClusterTris = 32768;
constexpr int kLeafTris = 4, kBins = 16;

struct Vec {
    float v[3];
    float operator[](int a) const { return v[a]; }
    float& operator[](int a) { return v[a]; }
};

struct Box {
    Vec lo{FLT_MAX, FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX, -FLT_MAX};
    void add(const Vec& p) {
        for (int a = 0; a < 3; ++a) lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
    }
    void add(const Box& b) { add(b.lo), add(b.hi); }
    float extent(int a) const { return hi[a] - lo[a]; }
    float longest() const { return std::max({extent(0), extent(1), extent(2)}); }
    float area() const {
        if (hi[0] < lo[0]) return 0;
        const float x = extent(0), y = extent(1), z = extent(2);
        return x * y + y * z + z * x;
    }
};

struct Ref {
    Box box;
    u32 tri;
    float center(int a) const { return box.lo[a] + box.hi[a]; }
};
using Refs = std::span<Ref>;

struct Source {  // CDB::TRI
    u32 v[3];
    u32 attr;
};

struct Input {
    std::vector<Vec> verts;
    std::vector<Source> tris;
    Box box;
};

Input read_cform(View data) {
    if (get<u32>(data, 0) != 4) throw std::runtime_error("unexpected level.cform version");
    const u32 nv = get<u32>(data, 4), nt = get<u32>(data, 8);
    if (data.size() != 36 + size_t(nv) * 12 + size_t(nt) * 16)
        throw std::runtime_error("level.cform has the wrong size");
    Input in;
    in.box.lo = get<Vec>(data, 12);
    in.box.hi = get<Vec>(data, 24);
    in.verts.resize(nv);
    in.tris.resize(nt);
    std::memcpy(in.verts.data(), &data[36], nv * sizeof(Vec));
    std::memcpy(in.tris.data(), &data[36 + size_t(nv) * 12], nt * sizeof(Source));
    for (const Source& t : in.tris)
        if (std::max({t.v[0], t.v[1], t.v[2]}) >= nv) throw std::runtime_error("bad collision index");
    return in;
}

// Reorders refs around a binned surface-area split and returns the middle.
size_t split(Refs refs) {
    Box centers;
    for (const Ref& r : refs) centers.add(Vec{r.center(0), r.center(1), r.center(2)});
    float best = FLT_MAX, bestPos = 0;
    int bestAxis = -1;
    for (int a = 0; a < 3; ++a) {
        const float size = centers.extent(a);
        if (!(size > 0)) continue;
        Box boxes[kBins];
        size_t counts[kBins] = {};
        const float scale = kBins / size;
        for (const Ref& r : refs) {
            const int b = std::min(int((r.center(a) - centers.lo[a]) * scale), kBins - 1);
            boxes[b].add(r.box);
            ++counts[b];
        }
        float right[kBins];
        Box sweep;
        size_t n = 0;
        for (int b = kBins - 1; b > 0; --b) {
            if (counts[b]) sweep.add(boxes[b]);
            n += counts[b];
            right[b] = sweep.area() * n;
        }
        sweep = {};
        n = 0;
        for (int b = 0; b + 1 < kBins; ++b) {
            if (counts[b]) sweep.add(boxes[b]);
            n += counts[b];
            if (n == 0 || n == refs.size()) continue;
            const float cost = sweep.area() * n + right[b + 1];
            if (cost < best) best = cost, bestAxis = a, bestPos = centers.lo[a] + (b + 1) / scale;
        }
    }
    if (bestAxis >= 0) {
        const auto mid = std::partition(refs.begin(), refs.end(), [&](const Ref& r) {
            return r.center(bestAxis) < bestPos;
        });
        const size_t m = mid - refs.begin();
        if (m && m < refs.size()) return m;
    }
    int axis = 0;
    for (int a = 1; a < 3; ++a)
        if (centers.extent(a) > centers.extent(axis)) axis = a;
    const size_t m = refs.size() / 2;
    std::nth_element(refs.begin(), refs.begin() + m, refs.end(), [&](const Ref& x, const Ref& y) {
        return x.center(axis) != y.center(axis) ? x.center(axis) < y.center(axis) : x.tri < y.tri;
    });
    return m;
}

bool fits(const Input& in, Refs refs, bool large) {
    if (refs.size() > kClusterTris) return false;
    if (!large) {
        Box box;
        for (const Ref& r : refs) box.add(r.box);
        if (box.longest() > kMaxExtent) return false;
    }
    if (refs.size() * 3 <= 65536) return true;
    std::vector<u32> used;
    used.reserve(refs.size() * 3);
    for (const Ref& r : refs) used.insert(used.end(), in.tris[r.tri].v, in.tris[r.tri].v + 3);
    std::sort(used.begin(), used.end());
    return std::unique(used.begin(), used.end()) - used.begin() <= 65536;
}

std::vector<Refs> make_clusters(const Input& in, Refs refs, bool large) {
    if (refs.empty()) return {};
    if (fits(in, refs, large)) return {refs};
    const size_t m = split(refs);
    std::vector<Refs> left, right;
    if (g_threads > 1 && refs.size() > 100000) {
        auto job = std::async(std::launch::async, [&] { return make_clusters(in, refs.first(m), large); });
        right = make_clusters(in, refs.subspan(m), large);
        left = job.get();
    } else {
        left = make_clusters(in, refs.first(m), large);
        right = make_clusters(in, refs.subspan(m), large);
    }
    left.insert(left.end(), right.begin(), right.end());
    return left;
}

struct Binary {
    Box box;
    int left = -1, right = -1;
    u32 first = 0, count = 0;
};

struct Cluster {
    ColCluster info{};
    std::vector<ColNode> nodes;
    std::vector<ColTri> tris;
    std::vector<ColVert> verts;
    size_t dropped = 0;
};

class ClusterBuilder {
    const Input& in;
    const std::unordered_map<u32, u16>& attrs;
    std::vector<Ref> refs;
    std::vector<Binary> tree;
    std::vector<std::array<std::array<u16, 3>, 3>> corners;  // per input ref
    std::vector<u32> sources;
    Cluster out;

    int build(size_t first, size_t count) {
        const int index = int(tree.size());
        tree.emplace_back();
        Box box;
        for (size_t i = first; i < first + count; ++i) box.add(refs[i].box);
        tree[index].box = box;
        if (count <= kLeafTris) {
            tree[index].first = u32(first);
            tree[index].count = u32(count);
            return index;
        }
        const size_t m = split(Refs(refs).subspan(first, count));
        const int l = build(first, m), r = build(first + m, count - m);
        tree[index].left = l;
        tree[index].right = r;
        return index;
    }

    // Folds the binary tree into nodes of up to four children.
    u16 emit(int root, u32 depth) {
        if (depth >= kMaxDepth) throw std::runtime_error("collision tree is too deep");
        std::vector<int> kids{root};
        while (kids.size() < 4) {
            int pick = -1;
            for (size_t i = 0; i < kids.size(); ++i)
                if (tree[kids[i]].left >= 0 &&
                    (pick < 0 || tree[kids[i]].box.area() > tree[kids[pick]].box.area()))
                    pick = int(i);
            if (pick < 0) break;
            const Binary& b = tree[kids[pick]];
            kids[pick] = b.left;
            kids.insert(kids.begin() + pick + 1, b.right);
        }
        ColNode n{};
        const Box& box = tree[root].box;
        for (int a = 0; a < 3; ++a) {
            const u32 lo = u32(box.lo[a]), size = u32(box.hi[a]) - lo;
            n.org[a] = u16(lo);
            while ((255u << n.exp[a]) < size) ++n.exp[a];
            const u32 round = (1u << n.exp[a]) - 1;
            for (size_t i = 0; i < kids.size(); ++i) {
                n.lo[a][i] = u8((u32(tree[kids[i]].box.lo[a]) - lo) >> n.exp[a]);
                n.hi[a][i] = u8((u32(tree[kids[i]].box.hi[a]) - lo + round) >> n.exp[a]);
            }
        }
        n.childCount = u8(kids.size());
        const size_t index = out.nodes.size();
        if (index > 0xFFFF) throw std::runtime_error("too many collision nodes");
        out.nodes.emplace_back();
        for (size_t i = 0; i < kids.size(); ++i) {
            const Binary& b = tree[kids[i]];
            if (b.left < 0) {
                n.leafMask |= u8(1 << i);
                n.leafCounts |= u8((b.count - 1) << i * 2);
                n.child[i] = u16(b.first);
            } else {
                n.child[i] = emit(kids[i], depth + 1);
            }
        }
        out.nodes[index] = n;
        return u16(index);
    }

public:
    ClusterBuilder(const Input& input, const std::unordered_map<u32, u16>& attrTable)
        : in(input), attrs(attrTable) {}

    Cluster run(Refs source) {
        Box box;
        for (const Ref& r : source) box.add(r.box);
        // Every step is a power of two and every origin a multiple of it, so equal
        // points in neighbouring clusters stay equal.
        double step = kStep;
        double origin[3];
        for (;; step *= 2) {
            bool ok = true;
            for (int a = 0; a < 3; ++a) {
                origin[a] = std::floor(box.lo[a] / step);
                ok &= std::floor(box.hi[a] / step + 0.5) - origin[a] <= 65535;
            }
            if (ok) break;
        }
        ColCluster& info = out.info;
        info.step = float(step);
        for (int a = 0; a < 3; ++a) info.origin[a] = float(origin[a] * step);

        for (const Ref& r : source) {
            std::array<std::array<u16, 3>, 3> c;
            Ref q;
            q.tri = u32(corners.size());
            for (int i = 0; i < 3; ++i) {
                Vec p;
                for (int a = 0; a < 3; ++a) {
                    const double grid = std::floor(in.verts[in.tris[r.tri].v[i]][a] / step + 0.5);
                    c[i][a] = u16(grid - origin[a]);
                    p[a] = c[i][a];
                }
                q.box.add(p);
            }
            if (c[0] == c[1] || c[1] == c[2] || c[0] == c[2]) {
                ++out.dropped;  // smaller than the grid
                continue;
            }
            corners.push_back(c);
            sources.push_back(r.tri);
            refs.push_back(q);
        }
        if (refs.empty()) return std::move(out);
        emit(build(0, refs.size()), 0);

        std::unordered_map<u64, u16> seen;
        Box world;
        for (const Ref& r : refs) {
            ColTri t;
            for (int i = 0; i < 3; ++i) {
                const auto& p = corners[r.tri][i];
                const u64 key = p[0] | u64(p[1]) << 16 | u64(p[2]) << 32;
                const auto [it, added] = seen.try_emplace(key, u16(out.verts.size()));
                if (added) {
                    if (out.verts.size() > 0xFFFF) throw std::runtime_error("too many collision vertices");
                    out.verts.push_back({{p[0], p[1], p[2]}});
                    Vec w;
                    for (int a = 0; a < 3; ++a) w[a] = info.origin[a] + p[a] * info.step;
                    world.add(w);
                }
                t.v[i] = it->second;
            }
            t.attr = attrs.at(in.tris[sources[r.tri]].attr);
            out.tris.push_back(t);
        }
        for (int a = 0; a < 3; ++a) info.lo[a] = world.lo[a], info.hi[a] = world.hi[a];
        return std::move(out);
    }
};

template <class T>
u32 append(Bytes& file, const std::vector<T>& items) {
    file.resize((file.size() + 15) & ~size_t(15));
    const u32 offset = u32(file.size());
    const u8* p = reinterpret_cast<const u8*>(items.data());
    file.insert(file.end(), p, p + items.size() * sizeof(T));
    return offset;
}

}  // namespace

CollisionResult convert_collision(View cform) {
    const Input in = read_cform(cform);

    std::vector<u32> attrs;
    std::unordered_map<u32, u16> attrIndex;
    for (const Source& t : in.tris)
        if (attrIndex.try_emplace(t.attr, u16(attrs.size())).second) attrs.push_back(t.attr);
    if (attrs.size() > 65536) throw std::runtime_error("too many collision materials");

    std::vector<Ref> refs(in.tris.size());
    parallel_for((refs.size() + 65535) / 65536, [&](size_t block) {
        for (size_t i = block * 65536; i < std::min(refs.size(), (block + 1) * 65536); ++i) {
            refs[i].tri = u32(i);
            for (u32 v : in.tris[i].v) refs[i].box.add(in.verts[v]);
        }
    });
    const auto large = std::stable_partition(refs.begin(), refs.end(), [](const Ref& r) {
        return r.box.longest() <= kLargeTriangle;
    });
    std::vector<Refs> groups = make_clusters(in, Refs(refs.begin(), large), false);
    const std::vector<Refs> more = make_clusters(in, Refs(large, refs.end()), true);
    groups.insert(groups.end(), more.begin(), more.end());

    std::vector<Cluster> clusters(groups.size());
    parallel_for(groups.size(), [&](size_t i) {
        clusters[i] = ClusterBuilder(in, attrIndex).run(groups[i]);
    });

    CollisionResult result{};
    std::vector<ColCluster> infos;
    std::vector<ColNode> nodes;
    std::vector<ColTri> tris;
    std::vector<ColVert> verts;
    ColHeader h{kColMagic, kColVersion};
    for (Cluster& c : clusters) {
        result.dropped += c.dropped;
        if (c.tris.empty()) continue;
        c.info.nodeStart = u32(nodes.size());
        c.info.triStart = u32(tris.size());
        c.info.vertStart = u32(verts.size());
        c.info.nodeCount = u32(c.nodes.size());
        c.info.triCount = u32(c.tris.size());
        c.info.vertCount = u32(c.verts.size());
        result.coarse += c.info.step > kStep;
        result.maxStep = std::max(result.maxStep, c.info.step);
        infos.push_back(c.info);
        nodes.insert(nodes.end(), c.nodes.begin(), c.nodes.end());
        tris.insert(tris.end(), c.tris.begin(), c.tris.end());
        verts.insert(verts.end(), c.verts.begin(), c.verts.end());
    }
    if (infos.size() > kMaxClusters) throw std::runtime_error("too many collision clusters");
    for (int a = 0; a < 3; ++a) h.lo[a] = in.box.lo[a], h.hi[a] = in.box.hi[a];
    h.clusterCount = u32(infos.size());
    h.attrCount = u32(attrs.size());
    h.nodeCount = u32(nodes.size());
    h.triCount = u32(tris.size());
    h.vertCount = u32(verts.size());
    Bytes& file = result.file;
    file.resize(sizeof h);
    h.clusterOffset = append(file, infos);
    h.attrOffset = append(file, attrs);
    h.nodeOffset = append(file, nodes);
    h.triOffset = append(file, tris);
    h.vertOffset = append(file, verts);
    h.fileSize = u32(file.size());
    std::memcpy(file.data(), &h, sizeof h);
    result.clusters = infos.size();
    return result;
}

// Compares queries on the new file with brute force over the original triangles.
std::string verify_collision(View cform, View ai, View xcol, bool& ok) {
    const Input in = read_cform(cform);
    Collision col;
    if (!open_collision(xcol.data(), xcol.size(), col)) throw std::runtime_error("level.xcol is unreadable");

    // Rays start at eye height above places a character can stand
    const u32 nodeCount = get<u32>(ai, 4);
    const float cell = get<float>(ai, 8), sizeY = get<float>(ai, 12);
    const Vec lo = get<Vec>(ai, 16), hi = get<Vec>(ai, 28);
    const u32 row = u32(std::floor((hi[2] - lo[2]) / cell + 1e-5f + 1.5f));

    constexpr size_t kRays = 4000, kBoxes = 400;
    struct Outcome {
        float error = 0;
        bool hit = false, missMismatch = false, far = false, attr = false;
        size_t boxExpected = 0, boxMissing = 0;
    };
    std::vector<Outcome> outcomes(kRays + kBoxes);
    parallel_for(outcomes.size(), [&](size_t i) {
        std::mt19937 rng(u32(i + 1));
        auto uniform = [&](float a, float b) { return a + (b - a) * (rng() / 4294967296.0f); };
        const size_t at = 56 + 21 * size_t(rng() % nodeCount) + 16;
        const u32 xz = get<u16>(ai, at) | u32(ai[at + 2]) << 16;
        const Vec o{lo[0] + (xz / row) * cell + uniform(-.3f, .3f),
                    lo[1] + get<u16>(ai, at + 3) / 65535.f * sizeY + uniform(.5f, 1.8f),
                    lo[2] + (xz % row) * cell + uniform(-.3f, .3f)};
        Outcome& out = outcomes[i];
        if (i >= kRays) {
            const float r = uniform(.2f, 5);
            const Vec bl{o[0] - r, o[1] - r, o[2] - r}, bh{o[0] + r, o[1] + r, o[2] + r};
            size_t found = 0;
            box_query(col, bl.v, bh.v, [&](u32) { ++found; });
            // Shrunk by the snapping error, so every one of these must be found
            for (const Source& t : in.tris) {
                Box b;
                for (u32 v : t.v) b.add(in.verts[v]);
                bool touch = true;
                for (int a = 0; a < 3; ++a)
                    touch &= b.lo[a] < bh[a] - .002f && b.hi[a] > bl[a] + .002f && b.longest() > .01f;
                out.boxExpected += touch;
            }
            out.boxMissing = out.boxExpected > found ? out.boxExpected - found : 0;
            return;
        }
        Vec d{uniform(-1, 1), uniform(-1, 1), uniform(-1, 1)};
        if (i % 4 == 0) d = {0, -1, 0};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (int a = 0; a < 3; ++a) d[a] /= len;
        const bool cull = i % 2;
        double best = 1000;
        u32 attr = 0;
        bool hit = false;
        for (const Source& t : in.tris) {
            const Vec &a = in.verts[t.v[0]], &b = in.verts[t.v[1]], &c = in.verts[t.v[2]];
            const double e1[3] = {double(b[0]) - a[0], double(b[1]) - a[1], double(b[2]) - a[2]};
            const double e2[3] = {double(c[0]) - a[0], double(c[1]) - a[1], double(c[2]) - a[2]};
            const double p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2],
                                 d[0] * e2[1] - d[1] * e2[0]};
            const double det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (std::fabs(det) < 1e-14 || (cull && det < 0)) continue;
            const double s[3] = {double(o[0]) - a[0], double(o[1]) - a[1], double(o[2]) - a[2]};
            const double u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
            if (u < 0 || u > 1) continue;
            const double q[3] = {s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2],
                                 s[0] * e1[1] - s[1] * e1[0]};
            const double v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
            if (v < 0 || u + v > 1) continue;
            const double w = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
            if (w >= 0 && w < best) best = w, attr = t.attr, hit = true;
        }
        Hit h;
        const bool mine = raycast(col, o.v, d.v, 1000, cull, false, h);
        out.hit = hit;
        out.missMismatch = mine != hit;
        if (mine && hit) {
            out.error = float(std::fabs(h.t - best));
            out.far = out.error > .05f;
            out.attr = !out.far && h.attr != attr;
        }
    });
    size_t hits = 0, miss = 0, far = 0, attr = 0, expected = 0, missing = 0;
    std::vector<float> errors;
    for (const Outcome& o : outcomes) {
        hits += o.hit, miss += o.missMismatch, far += o.far, attr += o.attr;
        expected += o.boxExpected, missing += o.boxMissing;
        if (o.hit && !o.missMismatch) errors.push_back(o.error);
    }
    std::sort(errors.begin(), errors.end());
    const size_t wrong = miss + far;
    ok = wrong * 200 <= kRays && missing == 0;  // allow 0.5% for rays that graze an edge
    char text[512];
    std::snprintf(text, sizeof text,
                  "collision: %zu rays (%zu hit), median error %.2f mm, 99%% within %.2f mm\n"
                  "           %zu differ (%zu hit/miss, %zu over 5 cm), %zu material ties\n"
                  "           %zu box queries, %zu triangles expected, %zu missing",
                  kRays, hits, errors.empty() ? 0 : errors[errors.size() / 2] * 1000,
                  errors.empty() ? 0 : errors[errors.size() * 99 / 100] * 1000, wrong, miss, far, attr,
                  kBoxes, expected, missing);
    return text;
}
