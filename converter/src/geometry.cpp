// level + level.geom -> the same files with 20-byte vertices
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <unordered_map>

#include "common.h"
#include "xcook_format.h"

using xcook::MeshQuant;

namespace {

enum : u32 { kHeaderChunk = 1, kVisualsChunk = 3, kVertexChunk = 9, kGeometryContainer = 21 };
enum : u8 { kFloat3 = 2, kColor = 4, kShort2 = 6, kShort4 = 7, kUByte4N = 8 };
enum : u8 { kPosition = 0, kTexcoord = 5, kTangent = 6, kBinormal = 7 };

constexpr double kStaticStep = 1.0 / 512;  // one grid for all world meshes, so seams stay closed
constexpr int kMaxGrid = 32700;            // leaves room to snap to a coarser grid at seams
constexpr double kTreeStep = 1.0 / 4096;   // trees have their own space, so finer is safe

struct Element {  // D3DVERTEXELEMENT9
    u16 stream, offset;
    u8 type, method, usage, index;
};
static_assert(sizeof(Element) == 8);

struct Buffer {
    std::vector<Element> decl;
    u32 stride = 0, count = 0;
    size_t start = 0;  // of the vertices, in the chunk
};

u32 type_size(u8 type) {
    switch (type) {
    case kFloat3: return 12;
    case kColor: case kShort2: case kUByte4N: return 4;
    case kShort4: return 8;
    }
    throw std::runtime_error("unexpected vertex element type " + std::to_string(type));
}

std::vector<Buffer> read_buffers(View chunk) {
    std::vector<Buffer> out(get<u32>(chunk, 0));
    size_t pos = 4;
    for (Buffer& b : out) {
        for (;; pos += 8) {
            const Element e = get<Element>(chunk, pos);
            if (e.stream == 0xFF) break;
            b.decl.push_back(e);
            b.stride = std::max(b.stride, e.offset + type_size(e.type));
        }
        b.count = get<u32>(chunk, pos + 8);
        b.start = pos + 12;
        pos = b.start + size_t(b.count) * b.stride;
        if (pos > chunk.size()) throw std::runtime_error("vertex buffer is cut short");
    }
    return out;
}

struct Range {
    u32 buffer, first, count;
    auto operator<=>(const Range&) const = default;
};

// The vertices each visual uses
std::map<u32, Range> visual_ranges(View visuals, std::map<Range, bool>* onlyTrees = nullptr) {
    std::map<u32, Range> out;
    for (const Chunk& v : read_chunks(visuals)) {
        u8 type = 0;
        for (const Chunk& c : read_chunks(v.body)) {
            if (c.id == kHeaderChunk) type = get<u8>(c.body, 1);
            if (c.id != kGeometryContainer) continue;
            const Range r = get<Range>(c.body, 0);
            out[v.id] = r;
            if (onlyTrees) {
                const bool tree = type == 7 || type == 11;
                const auto [it, added] = onlyTrees->try_emplace(r, tree);
                it->second &= tree;
            }
        }
    }
    return out;
}

MeshQuant choose_quant(View verts, u32 stride, u32 count, double step) {
    float lo[3] = {FLT_MAX, FLT_MAX, FLT_MAX}, hi[3] = {-FLT_MAX, -FLT_MAX, -FLT_MAX};
    for (u32 i = 0; i < count; ++i)
        for (int a = 0; a < 3; ++a) {
            const float p = get<float>(verts, size_t(i) * stride + a * 4);
            if (!std::isfinite(p)) throw std::runtime_error("bad vertex position");
            lo[a] = std::min(lo[a], p);
            hi[a] = std::max(hi[a], p);
        }
    MeshQuant q{};
    for (;; step *= 2) {
        bool ok = true;
        for (int a = 0; a < 3; ++a) {
            const double mid = std::floor((double(lo[a]) + hi[a]) / 2 / step + 0.5);
            ok &= lo[a] / step - mid >= -kMaxGrid && hi[a] / step - mid <= kMaxGrid;
            q.origin[a] = float(mid * step);
        }
        if (ok) break;
    }
    q.step = float(step);
    return q;
}

struct Point {
    float v[3];
    bool operator==(const Point&) const = default;
};
struct PointHash {
    size_t operator()(const Point& p) const {
        u32 b[3];
        std::memcpy(b, p.v, 12);
        return b[0] * 73856093u ^ b[1] * 19349663u ^ b[2] * 83492791u;
    }
};
template <class T>
using PointMap = std::unordered_map<Point, T, PointHash>;

Point read_point(View data, size_t pos) {
    Point p = get<Point>(data, pos);
    for (float& v : p.v) v += 0.0f;  // turns -0 into 0, so that equal points hash the same
    return p;
}

struct Layout {
    std::vector<Element> decl;                     // new declaration, with its end marker
    std::vector<std::pair<u32, u32>> copies;       // old offset -> size, in output order
    u32 tangent = 0, binormal = 0, stride = 8;
};

Layout make_layout(const Buffer& b) {
    Layout l;
    bool position = false;
    l.decl = {{0, 0, kShort4, 0, kPosition, 0}, {0, 4, kUByte4N, 0, kTexcoord, 7}};
    for (const Element& e : b.decl) {
        if (e.usage == kPosition && e.type == kFloat3 && e.offset == 0) {
            position = true;
        } else if (e.usage == kTangent && e.type == kColor) {
            l.tangent = e.offset;
        } else if (e.usage == kBinormal && e.type == kColor) {
            l.binormal = e.offset;
        } else {
            Element n = e;
            n.offset = u16(l.stride);
            l.decl.push_back(n);
            l.copies.push_back({e.offset, type_size(e.type)});
            l.stride += type_size(e.type);
        }
    }
    if (!position || !l.tangent || !l.binormal) throw std::runtime_error("unexpected vertex layout");
    l.decl.push_back({0xFF, 0, 17, 0, 0, 0});
    return l;
}

}  // namespace

GeometryResult convert_geometry(View level, View geom) {
    const View visuals = find_chunk(level, kVisualsChunk);
    const View vertexChunk = find_chunk(geom, kVertexChunk);
    const std::vector<Buffer> buffers = read_buffers(vertexChunk);
    std::map<Range, bool> trees;
    const std::map<u32, Range> used = visual_ranges(visuals, &trees);

    // Every vertex must belong to exactly one range, or it would be scaled wrongly
    std::vector<u32> end(buffers.size());
    for (const auto& [r, tree] : trees) {
        if (r.buffer >= buffers.size() || r.first != end[r.buffer])
            throw std::runtime_error("mesh vertex ranges overlap or leave gaps");
        end[r.buffer] = r.first + r.count;
    }
    for (size_t i = 0; i < buffers.size(); ++i)
        if (end[i] != buffers[i].count) throw std::runtime_error("unused vertices in level.geom");

    GeometryResult result{};
    std::vector<Layout> layouts;
    std::vector<size_t> starts;
    Bytes chunk;
    put(chunk, u32(buffers.size()));
    for (const Buffer& b : buffers) {
        layouts.push_back(make_layout(b));
        for (const Element& e : layouts.back().decl) put(chunk, e);
        put(chunk, b.count);
        starts.push_back(chunk.size());
        chunk.resize(chunk.size() + size_t(b.count) * layouts.back().stride);
        result.vertices += b.count;
    }

    const std::vector<std::pair<Range, bool>> jobs(trees.begin(), trees.end());
    std::vector<MeshQuant> quants(jobs.size());
    auto vertices_of = [&](const Range& r) {
        const Buffer& b = buffers[r.buffer];
        return vertexChunk.subspan(b.start + size_t(r.first) * b.stride, size_t(r.count) * b.stride);
    };
    parallel_for(jobs.size(), [&](size_t i) {
        const auto& [r, tree] = jobs[i];
        quants[i] = choose_quant(vertices_of(r), buffers[r.buffer].stride, r.count, tree ? kTreeStep : kStaticStep);
    });
    // Very large meshes need a coarser grid. Their neighbours must use it too where
    // they touch, or gaps would open. Any coarse grid point is also on the finer grids.
    PointMap<float> coarse;
    for (size_t i = 0; i < jobs.size(); ++i) {
        const auto& [r, tree] = jobs[i];
        if (tree || quants[i].step <= kStaticStep) continue;
        const View src = vertices_of(r);
        for (u32 v = 0; v < r.count; ++v) {
            float& step = coarse[read_point(src, size_t(v) * buffers[r.buffer].stride)];
            step = std::max(step, quants[i].step);
        }
    }
    parallel_for(jobs.size(), [&](size_t i) {
        const auto& [r, tree] = jobs[i];
        const Buffer& b = buffers[r.buffer];
        const Layout& l = layouts[r.buffer];
        const View src = vertices_of(r);
        const MeshQuant q = quants[i];
        u8* dst = chunk.data() + starts[r.buffer] + size_t(r.first) * l.stride;
        for (u32 v = 0; v < r.count; ++v, dst += l.stride) {
            const u8* s = &src[size_t(v) * b.stride];
            const Point p = read_point(src, size_t(v) * b.stride);
            double step = q.step;
            if (!tree)
                if (const auto it = coarse.find(p); it != coarse.end()) step = it->second;
            for (int a = 0; a < 3; ++a) {
                const double grid = (std::floor(p.v[a] / step + 0.5) * step - q.origin[a]) / q.step;
                if (std::fabs(grid) > 32767) throw std::runtime_error("vertex is outside its mesh's range");
                const int16_t packed = int16_t(std::lround(grid));
                std::memcpy(dst + a * 2, &packed, 2);
            }
            dst[6] = s[l.tangent + 3];  // the bytes the shaders read as T.w and B.w
            dst[7] = s[l.binormal + 3];
            u8* o = dst + 8;
            for (const auto& [offset, size] : l.copies) {
                std::memcpy(o, s + offset, size);
                o += size;
            }
        }
    });
    std::map<Range, MeshQuant> byRange;
    for (size_t i = 0; i < jobs.size(); ++i) {
        byRange[jobs[i].first] = quants[i];
        result.coarse += quants[i].step > kStaticStep;
        result.maxStep = std::max(result.maxStep, quants[i].step);
    }
    result.meshes = jobs.size();

    for (const Chunk& c : read_chunks(geom)) put_chunk(result.geom, c.id, c.id == kVertexChunk ? View(chunk) : c.body);
    for (const Chunk& c : read_chunks(level)) {
        Bytes body(c.body.begin(), c.body.end());
        if (c.id == kHeaderChunk) {
            if (get<u16>(body, 0) != 14) throw std::runtime_error("unexpected level version");
            std::memcpy(body.data(), &xcook::kLevelVersion, 2);
        } else if (c.id == kVisualsChunk) {
            body.clear();
            for (const Chunk& v : read_chunks(c.body)) {
                Bytes visual(v.body.begin(), v.body.end());
                if (const auto it = used.find(v.id); it != used.end()) {
                    const MeshQuant& q = byRange.at(it->second);
                    put_chunk(visual, xcook::kOgfQuantChunk, View(reinterpret_cast<const u8*>(&q), sizeof q));
                }
                put_chunk(body, v.id, visual);
            }
        }
        put_chunk(result.level, c.id, body);
    }
    return result;
}

// Decodes every vertex the way the engine will and compares it with the original.
std::string verify_geometry(View level, View geom, View newLevel, View newGeom, bool& ok) {
    const View oldChunk = find_chunk(geom, kVertexChunk), newChunk = find_chunk(newGeom, kVertexChunk);
    const auto oldBuffers = read_buffers(oldChunk), newBuffers = read_buffers(newChunk);
    const View newVisuals = find_chunk(newLevel, kVisualsChunk);
    std::map<Range, bool> trees;
    const auto ranges = visual_ranges(find_chunk(level, kVisualsChunk), &trees);
    if (ranges != visual_ranges(newVisuals) || oldBuffers.size() != newBuffers.size())
        throw std::runtime_error("the new level refers to different meshes");
    std::vector<std::pair<u32, Range>> jobs(ranges.begin(), ranges.end());
    std::map<u32, View> visuals;
    for (const Chunk& c : read_chunks(newVisuals)) visuals[c.id] = c.body;

    struct Outcome {
        double metres = 0;
        size_t vertices = 0, changed = 0, tooFar = 0;
    };
    std::vector<Outcome> outcomes(jobs.size());
    parallel_for(jobs.size(), [&](size_t i) {
        const auto& [id, r] = jobs[i];
        const MeshQuant q = get<MeshQuant>(find_chunk(visuals.at(id), xcook::kOgfQuantChunk), 0);
        const Buffer &a = oldBuffers[r.buffer], &b = newBuffers[r.buffer];
        Outcome& out = outcomes[i];
        for (u32 v = r.first; v < r.first + r.count; ++v) {
            const size_t s = a.start + size_t(v) * a.stride, d = b.start + size_t(v) * b.stride;
            for (int k = 0; k < 3; ++k) {
                const double p = double(q.origin[k]) + get<int16_t>(newChunk, d + k * 2) * double(q.step);
                const double e = std::fabs(p - get<float>(oldChunk, s + k * 4));
                out.metres = std::max(out.metres, e);
                if (trees.at(r)) out.tooFar += e > q.step * 0.501;
            }
            // Everything else must be byte for byte the same
            bool same = true;
            for (const Element& e : a.decl) {
                if (e.usage == kPosition) continue;
                if (e.usage == kTangent || e.usage == kBinormal) {
                    same &= oldChunk[s + e.offset + 3] == newChunk[d + (e.usage == kTangent ? 6 : 7)];
                    continue;
                }
                const auto n = std::find_if(b.decl.begin(), b.decl.end(), [&](const Element& x) {
                    return x.usage == e.usage && x.index == e.index && x.type == e.type;
                });
                same &= n != b.decl.end() &&
                        !std::memcmp(&oldChunk[s + e.offset], &newChunk[d + n->offset], type_size(e.type));
            }
            out.changed += !same;
            ++out.vertices;
        }
    });
    Outcome all;
    for (const Outcome& o : outcomes) {
        all.metres = std::max(all.metres, o.metres);
        all.vertices += o.vertices;
        all.changed += o.changed;
        all.tooFar += o.tooFar;
    }
    // World vertices that shared a position must still share one
    struct Place {
        double p[3];
        float step;
    };
    PointMap<Place> places;
    size_t shared = 0, apart = 0;
    auto each_world_vertex = [&](auto fn) {
        std::map<Range, MeshQuant> done;
        for (const auto& [id, r] : jobs)
            if (!trees.at(r)) done[r] = get<MeshQuant>(find_chunk(visuals.at(id), xcook::kOgfQuantChunk), 0);
        for (const auto& [r, q] : done)
            for (u32 v = r.first; v < r.first + r.count; ++v) {
                const Buffer &a = oldBuffers[r.buffer], &b = newBuffers[r.buffer];
                Place n{{}, q.step};
                for (int k = 0; k < 3; ++k)
                    n.p[k] = double(q.origin[k]) +
                             get<int16_t>(newChunk, b.start + size_t(v) * b.stride + k * 2) * double(q.step);
                fn(read_point(oldChunk, a.start + size_t(v) * a.stride), n);
            }
    };
    each_world_vertex([&](const Point& p, const Place& n) {
        const auto [it, added] = places.try_emplace(p, n);
        if (added) return;
        ++shared;
        apart += !std::equal(n.p, n.p + 3, it->second.p);
        it->second.step = std::max(it->second.step, n.step);
    });
    each_world_vertex([&](const Point& p, const Place& n) {
        for (int k = 0; k < 3; ++k) all.tooFar += std::fabs(n.p[k] - p.v[k]) > places.at(p).step * 0.501;
    });
    ok = all.tooFar == 0 && all.changed == 0 && apart == 0;
    char text[512];
    std::snprintf(text, sizeof text,
                  "geometry:  %zu mesh vertices, worst position error %.1f mm, %zu over half a grid step\n"
                  "           %zu with changed normals, colours or UVs\n"
                  "           %zu vertices shared between or within world meshes, %zu moved apart",
                  all.vertices, all.metres * 1000, all.tooFar, all.changed, shared, apart);
    return text;
}
