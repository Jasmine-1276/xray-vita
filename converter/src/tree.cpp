// The tree that the engine's collision queries walk, for each level's triangles: "level.cform_tree". The console would need minutes to build it.
// The same tree, bit for bit, as Opcode 1.3 (Pierre Terdiman; engine/xrCDB) builds for CDB::MODEL.
#include <algorithm>

#include "common.h"

namespace {

struct Point {
    float v[3];
};

class Builder {
    const Point* points;
    const u8* triangles;
    std::vector<Point> centers;
    std::vector<u32> order;
    u32 next = 1;

    const Point& corner(u32 triangle, int k) const {
        u32 n;
        std::memcpy(&n, triangles + size_t(triangle) * 16 + k * 4, 4);
        return points[n];
    }

    struct Box {
        Point center, extents;
    };
    Box box_of(const u32* list, u32 count) const {
        Point lo{{3.402823466e+38f, 3.402823466e+38f, 3.402823466e+38f}}, hi{{-3.402823466e+38f, -3.402823466e+38f, -3.402823466e+38f}};
        for (u32 i = 0; i < count; ++i)
            for (int k = 0; k < 3; ++k) {
                const Point& p = corner(list[i], k);
                for (int a = 0; a < 3; ++a) lo.v[a] = std::min(lo.v[a], p.v[a]), hi.v[a] = std::max(hi.v[a], p.v[a]);
            }
        Box b;
        for (int a = 0; a < 3; ++a) b.center.v[a] = (hi.v[a] + lo.v[a]) * .5f, b.extents.v[a] = (hi.v[a] - lo.v[a]) * .5f;
        return b;
    }

    // Along the axis on which the triangles lie furthest apart, in the middle of the box
    u32 split(u32* list, u32 count, const Box& box) const {
        float mean[3] = {}, spread[3] = {};
        for (u32 i = 0; i < count; ++i)
            for (int a = 0; a < 3; ++a) mean[a] += centers[list[i]].v[a];
        const float part = 1.f / float(count);
        for (float& m : mean) m *= part;
        for (u32 i = 0; i < count; ++i)
            for (int a = 0; a < 3; ++a) {
                const float d = centers[list[i]].v[a] - mean[a];
                spread[a] += d * d;
            }
        const float rest = 1.f / float(count - 1);
        for (float& s : spread) s *= rest;
        int axis = 0;
        if (spread[1] > spread[axis]) axis = 1;
        if (spread[2] > spread[axis]) axis = 2;
        u32 first = 0;
        for (u32 i = 0; i < count; ++i)
            if (centers[list[i]].v[axis] > box.center.v[axis]) std::swap(list[i], list[first++]);
        return first && first != count ? first : count >> 1;
    }

    void node(u32 at, u32* list, u32 count) {
        const Box box = box_of(list, count);
        std::memcpy(&nodes[size_t(at) * 8], &box, 24);
        const u32 first = split(list, count, box);
        const std::pair<u32*, u32> halves[2] = {{list, first}, {list + first, count - first}};
        for (int i = 0; i < 2; ++i) {
            const auto [part, n] = halves[i];
            // A link is triangle * 2 + 1 or node * 2
            if (n == 1) nodes[size_t(at) * 8 + 6 + i] = part[0] * 2 + 1;
            else {
                const u32 child = next++;
                nodes[size_t(at) * 8 + 6 + i] = child * 2;
                node(child, part, n);
            }
        }
    }

public:
    std::vector<u32> nodes;
    Builder(const Point* p, const u8* t, u32 count) : points(p), triangles(t), centers(count), order(count), nodes(size_t(count - 1) * 8) {
        for (u32 i = 0; i < count; ++i) {
            order[i] = i;
            for (int a = 0; a < 3; ++a) centers[i].v[a] = (corner(i, 0).v[a] + corner(i, 1).v[a] + corner(i, 2).v[a]) * 0.33333333333333333333f;
        }
        node(0, order.data(), count);
    }
};

}  // namespace

Bytes collision_tree(View cform) {
    // hdrCFORM: version, vertices, triangles, box; then points of 12 bytes and triangles of 16
    const u32 nv = get<u32>(cform, 4), nt = get<u32>(cform, 8);
    const size_t at = 36, tris = at + size_t(nv) * 12;
    if (nt < 2 || tris + size_t(nt) * 16 > cform.size()) throw std::runtime_error("level.cform is cut short");
    for (u32 i = 0; i < nt; ++i)
        for (int k = 0; k < 3; ++k)
            if (get<u32>(cform, tris + size_t(i) * 16 + k * 4) >= nv) throw std::runtime_error("level.cform is damaged");
    std::vector<Point> points(nv);
    std::memcpy(points.data(), &cform[at], size_t(nv) * 12);
    const Builder built(points.data(), &cform[tris], nt);
    Bytes out(built.nodes.size() * 4);
    std::memcpy(out.data(), built.nodes.data(), out.size());
    return out;
}
