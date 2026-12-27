#include "level.h"

#include <algorithm>

#include "memory.h"

// From xr_3da/fmesh.h and xrLevel.h
enum { MT_NORMAL = 0, MT_HIERARCHY = 1, MT_PROGRESSIVE = 2, MT_LOD = 6, MT_TREE_ST = 7, MT_TREE_PM = 11 };
enum {
    OGF_HEADER = 1,
    OGF_SWIDATA = 6,
    OGF_CHILDREN_L = 10,
    OGF_LODDEF2 = 11,
    OGF_TREEDEF2 = 12,
    OGF_SWICONTAINER = 20,
    OGF_GCONTAINER = 21,
};
enum { fsL_HEADER = 1, fsL_SHADERS = 2, fsL_VISUALS = 3, fsL_PORTALS = 4, fsL_SECTORS = 8, fsL_VB = 9, fsL_IB = 10, fsL_SWIS = 11 };
enum { fsP_Portals = 1, fsP_Root = 2 };

struct OgfHeader {
    u8 version, type;
    u16 shader;
    Fbox box;
    Fvector center;
    float radius;
};

void View::build() {
    Fvector up;
    up.set(0, 1, 0);
    view.build_camera_dir(position, direction, up);
    project.build_projection(deg2rad(fov), float(height) / float(width), near_plane, far_plane);
    full.mul(project, view);
}

// Loading -----------------------------------------------------------------------

void Level::load(LPCSTR level_name) {
    strcpy_s(name, level_name);
    quality = 1;
    CTimer timer;
    timer.Start();

    load_geometry();
    load_collision();

    string_path fn;
    strconcat(sizeof fn, fn, "levels\\", name, "\\level");
    IReader* fs = FS.r_open("$game_data$", fn);
    R_ASSERT3(fs, "Cannot open the level", fn);
    IReader* header = fs->open_chunk(fsL_HEADER);
    R_ASSERT2(header && header->r_u16() == xcook::kLevelVersion, "This is not a converted level");
    header->close();
    load_materials(fs);
    load_visuals(fs);
    load_sectors(fs);
    FS.r_close(fs);
    Msg("* Level '%s' loaded in %.2f s: %u visuals, %u trees, %u billboards, %u sectors, %u materials, %u textures", name,
        timer.GetElapsed_sec(), visuals.size(), trees.size(), lods.size(), sectors.size(), materials.size(), textures.size());
}

// The index and vertex data goes straight from the file into GPU memory.
void Level::load_geometry() {
    string_path fn;
    strconcat(sizeof fn, fn, "levels\\", name, "\\level.geom");
    CStreamReader* fs = FS.rs_open("$game_data$", fn);
    R_ASSERT3(fs, "Cannot open the level's geometry", fn);

    const u32 vb_chunk = fs->find_chunk(fsL_VB);
    R_ASSERT(vb_chunk);
    vertex_data = (u8*)mem::alloc(mem::Main, "vertices", vb_chunk);
    vertex_bytes = 0;
    vertex_buffers.resize(fs->r_u32());
    for (u32 i = 0; i < vertex_buffers.size(); ++i) {
        struct Element { u16 stream, offset; u8 type, method, usage, index; } e;
        u32 elements = 0;
        for (;; ++elements) {
            fs->r(&e, sizeof e);
            if (e.stream == 0xff) break;
            // Same for every buffer the converter writes: 20 bytes, normal at 8
            R_ASSERT2(elements || (e.offset == 0 && e.type == 7), "Unexpected vertex layout");
        }
        Buffer& b = vertex_buffers[i];
        b.offset = vertex_bytes;
        b.count = fs->r_u32();
        b.stride = kVertexStride;
        R_ASSERT(b.offset + b.count * b.stride <= vb_chunk);
        fs->r(vertex_data + b.offset, b.count * b.stride);
        vertex_bytes += b.count * b.stride;
    }

    const u32 ib_chunk = fs->find_chunk(fsL_IB);
    R_ASSERT(ib_chunk);
    index_data = (u16*)mem::alloc(mem::Main, "indices", ib_chunk);
    index_bytes = 0;
    index_buffers.resize(fs->r_u32());
    for (u32 i = 0; i < index_buffers.size(); ++i) {
        Buffer& b = index_buffers[i];
        b.offset = index_bytes;
        b.count = fs->r_u32();
        b.stride = 2;
        R_ASSERT(b.offset + b.count * 2 <= ib_chunk);
        fs->r((u8*)index_data + b.offset, b.count * 2);
        index_bytes += b.count * 2;
    }

    R_ASSERT(fs->find_chunk(fsL_SWIS));
    swis.resize(fs->r_u32());
    for (u32 i = 0; i < swis.size(); ++i) {
        u32 reserved[4];
        fs->r(reserved, sizeof reserved);
        swis[i].first = windows.size();
        swis[i].count = fs->r_u32();
        windows.resize(windows.size() + swis[i].count);
        fs->r(&windows[swis[i].first], swis[i].count * sizeof(SwiWindow));
    }
    FS.r_close(fs);
}

void Level::load_collision() {
    string_path fn;
    strconcat(sizeof fn, fn, "levels\\", name, "\\level.xcol");
    CStreamReader* fs = FS.rs_open("$game_data$", fn);
    R_ASSERT3(fs, "Cannot open the level's collision", fn);
    const u32 size = fs->length();
    void* data = mem::alloc(mem::Main, "collision", size);
    fs->r(data, size);
    FS.r_close(fs);
    R_ASSERT3(xcook::open_collision(data, size, collision), "Bad collision file", fn);
}

// R1's blenders, reduced to what the prototype draws. The cutoffs are in shaders.h.
static void classify(LPCSTR shader, int texture_count, Material& m) {
    m.pass = strstr(shader, "_aref") ? paCutout : paOpaque;
    m.program = texture_count >= 3 ? prLightmap : prVertex;
    if (strstr(shader, "def_trans") || strstr(shader, "wallmark")) m.pass = paBlend;
    if (strstr(shader, "lightplanes")) m.program = prUnlit, m.pass = paAdd;
    if (strstr(shader, "selflight")) m.program = prUnlit;
    if (strstr(shader, "levels\\")) m.program = prTerrain;
    if (strstr(shader, "leaf_wave")) m.pass = paCutout;
    if (strstr(shader, "details\\lod")) m.program = prLod, m.pass = paLods;
}

void Level::load_materials(IReader* fs) {
    IReader* list = fs->open_chunk(fsL_SHADERS);
    R_ASSERT(list);
    const u32 count = list->r_u32();
    materials.resize(count);
    xr_vector<shared_str> names;
    xr_vector<s16> ids;
    for (u32 i = 0; i < count; ++i) {
        string512 line;
        list->r_stringZ(line, sizeof line);
        Material& m = materials[i];
        m.program = prVertex, m.pass = paOpaque;
        for (int t = 0; t < 3; ++t) m.textures[t] = -1;
        LPSTR texture_list = strchr(line, '/');
        if (!texture_list) continue;  // entry 0 is empty
        *texture_list++ = 0;
        xr_strlwr(line);
        // Particle and glow materials stay in the list but nothing here draws them.
        if (strstr(line, "effects\\glow")) continue;
        const int n = _GetItemCount(texture_list);
        classify(line, n, m);
        for (int t = 0; t < _min(n, 3); ++t) {
            string_path texture;
            _GetItem(texture_list, t, texture);
            xr_strlwr(texture);
            u32 k = 0;
            while (k < names.size() && 0 != xr_strcmp(*names[k], texture)) ++k;
            if (k == names.size()) {
                names.push_back(texture);
                TexInfo info;
                if (find_texture(name, texture, info)) {
                    ids.push_back(s16(textures.size()));
                    textures.push_back(info);
                } else {
                    Msg("! Missing texture '%s'", texture);
                    ids.push_back(-1);
                }
            }
            m.textures[t] = ids[k];
        }
    }
    list->close();

    // Billboards use two textures that are not in the list: colour and sky light.
    TexInfo info;
    s16 lod_textures[2] = {-1, -1};
    LPCSTR lod_names[2] = {"level_lods", "level_lods_nm"};
    for (int i = 0; i < 2; ++i) {
        R_ASSERT3(find_texture(name, lod_names[i], info), "Missing texture", lod_names[i]);
        lod_textures[i] = s16(textures.size());
        textures.push_back(info);
    }
    for (u32 i = 0; i < count; ++i)
        if (materials[i].program == prLod) materials[i].textures[0] = lod_textures[0], materials[i].textures[1] = lod_textures[1];
}

void Level::load_visuals(IReader* fs) {
    IReader* list = fs->open_chunk(fsL_VISUALS);
    R_ASSERT(list);
    // open_chunk(i) searches from the start every time: slow with 11,538 of them.
    u32 count = 0;
    for (; !list->eof(); ++count) {
        R_ASSERT2(list->r_u32() == count, "Visuals are out of order");
        list->advance(list->r_u32());
    }
    list->rewind();
    visuals.resize(count);
    for (u32 i = 0; i < count; ++i) {
        list->r_u32();
        const u32 size = list->r_u32();
        IReader chunk(list->pointer(), size), *data = &chunk;
        list->advance(size);
        Visual& v = visuals[i];
        ZeroMemory(&v, sizeof v);
        v.swi = v.extra = -1;
        OgfHeader h;
        R_ASSERT(data->find_chunk(OGF_HEADER));
        data->r(&h, sizeof h);
        v.box = h.box, v.center = h.center, v.radius = h.radius;
        v.type = h.type;
        v.material = h.shader;
        R_ASSERT(h.shader < materials.size());

        if (data->find_chunk(OGF_CHILDREN_L)) {
            v.first_child = children.size();
            v.child_count = data->r_u32();
            for (u32 c = 0; c < v.child_count; ++c) children.push_back(data->r_u32());
        }
        if (data->find_chunk(OGF_GCONTAINER)) {
            const u32 vb = data->r_u32(), vbase = data->r_u32(), vcount = data->r_u32();
            const u32 ib = data->r_u32(), ibase = data->r_u32(), icount = data->r_u32();
            R_ASSERT(vb < vertex_buffers.size() && vbase + vcount <= vertex_buffers[vb].count);
            R_ASSERT(ib < index_buffers.size() && ibase + icount <= index_buffers[ib].count);
            R_ASSERT2(vcount <= kMaxIndex, "Mesh has more vertices than the GPU can index");
            v.vertices = vertex_data + vertex_buffers[vb].offset + vbase * kVertexStride;
            v.indices = index_data + index_buffers[ib].offset / 2 + ibase;
            v.vertex_count = vcount, v.index_count = icount;
            R_ASSERT(data->find_chunk(xcook::kOgfQuantChunk));
            data->r(&v.quant, sizeof v.quant);
        }
        if (data->find_chunk(OGF_SWICONTAINER)) {
            v.swi = data->r_u32();
            R_ASSERT(u32(v.swi) < swis.size());
            v.swi_shared = true;
        } else if (data->find_chunk(OGF_SWIDATA)) {
            u32 reserved[4];
            data->r(reserved, sizeof reserved);
            Swi s;
            s.first = windows.size(), s.count = data->r_u32();
            windows.resize(windows.size() + s.count);
            data->r(&windows[s.first], s.count * sizeof(SwiWindow));
            v.swi = swis.size();
            swis.push_back(s);
        }
        if (data->find_chunk(OGF_TREEDEF2)) {
            // As FTreeVisual::Load and Render: the file's colours are halved, scaled by
            // ps_r__Tree_SBC = 1.5, and the shader doubles them.
            Tree t;
            float c[10];
            data->r(&t.xform, sizeof t.xform);
            data->r(c, sizeof c);
            for (int k = 0; k < 4; ++k) t.scale[k] = c[k] * .75f, t.bias[k] = c[5 + k] * .75f;
            t.sun_scale = c[4] * .75f, t.sun_bias = c[9] * .75f;
            v.extra = trees.size();
            trees.push_back(t);
            materials[v.material].program = prTree;
        }
        if (data->find_chunk(OGF_LODDEF2)) {
            lods.push_back(Lod());
            Lod& lod = lods.back();
            for (int f = 0; f < 8; ++f) {
                LodFacet& facet = lod.facets[f];
                data->r(facet.v, sizeof facet.v);
                Fvector sum, n;
                sum.set(0, 0, 0);
                for (int k = 0; k < 4; ++k) {
                    n.mknormal(facet.v[k].position, facet.v[(k + 1) & 3].position, facet.v[(k + 2) & 3].position);
                    sum.add(n);
                }
                facet.normal.normalize(sum);
                facet.normal.invert();
            }
            // FLOD::Load: how much of the bounding sphere the object really covers
            Fvector s;
            v.box.getradius(s);
            const float r = v.radius;
            std::sort(&s.x, &s.x + 3);
            const float a = _min(s.y, r);
            lod.factor = 4.f * (.5f * (r * r * asinf(a / r) + a * _sqrt(r * r - a * a))) / (M_PI * r * r);
            v.extra = lods.size() - 1;
        }
    }
    list->close();
    for (u32 i = 0; i < children.size(); ++i) R_ASSERT(children[i] < visuals.size());
}

void Level::load_sectors(IReader* fs) {
    IReader* p = fs->open_chunk(fsL_PORTALS);
    R_ASSERT(p);
    struct FilePortal {
        u16 front, back;
        Fvector vertices[6];
        u32 count;
    } file;
    portals.resize(p->length() / sizeof file);
    for (u32 i = 0; i < portals.size(); ++i) {
        p->r(&file, sizeof file);
        portals[i].box.invalidate();
        for (u32 k = 0; k < file.count; ++k) portals[i].box.modify(file.vertices[k]);
    }
    p->close();
    IReader* list = fs->open_chunk(fsL_SECTORS);
    R_ASSERT(list);
    for (u32 i = 0;; ++i) {
        IReader* s = list->open_chunk(i);
        if (!s) break;
        sectors.push_back(Sector());
        Sector& sector = sectors.back();
        R_ASSERT(s->find_chunk(fsP_Root));
        sector.root = s->r_u32();
        R_ASSERT(sector.root < visuals.size());
        const u32 bytes = s->find_chunk(fsP_Portals);
        sector.portals.resize(bytes / 2);
        if (bytes) s->r(&sector.portals[0], bytes);
        s->close();
    }
    list->close();
}

// Visibility --------------------------------------------------------------------

struct Level::Visit {
    CFrustum frustum;
    Fvector eye;
    float discard, lod_a, lod_b, glod_start, glod_end;
    DrawList* out;
};

static bool by_order(const DrawItem& a, const DrawItem& b) {
    if (a.key != b.key) return a.key < b.key;
    return a.distance < b.distance;
}

void Level::visit(u32 id, u32 mask, Visit& v) {
    Visual& m = visuals[id];
    ++v.out->visited;
    if (mask && v.frustum.testSAABB(m.center, m.radius, m.box.data(), mask) == fcvNone) return;

    if (m.type == MT_HIERARCHY) {
        for (u32 i = 0; i < m.child_count; ++i) visit(children[m.first_child + i], mask, v);
        return;
    }
    const float distance2 = v.eye.distance_to_sqr(m.center) + EPS;
    float ssa = m.radius / distance2;  // as CalcSSA() in r__dsgraph_build.cpp
    if (m.type == MT_LOD) {
        ssa *= lods[m.extra].factor;
        if (ssa < v.lod_a) {
            if (ssa < v.discard) return;
            LodItem item = {u32(m.extra), id, ssa};
            v.out->lods.push_back(item);
        }
        if (ssa > v.lod_b)
            for (u32 i = 0; i < m.child_count; ++i) visit(children[m.first_child + i], mask, v);
        return;
    }
    if (ssa <= v.discard || !m.index_count) return;

    const Material& material = materials[m.material];
    DrawItem item;
    item.visual = id;
    item.first_index = 0;
    item.index_count = m.index_count;
    item.distance = distance2;
    item.key = u32(material.pass) << 24 | u32(material.program) << 16 | m.material;
    if (m.swi >= 0) {
        // calcLOD() and FProgressive::Render()
        const Swi& s = swis[m.swi];
        const float lod = _sqrt(clampr((ssa - v.glod_end) / (v.glod_start - v.glod_end), 0.f, 1.f));
        const u32 k = u32(iFloor((1.f - lod) * float(s.count - 1) + .5f));
        const SwiWindow& w = windows[s.first + k];
        item.first_index = w.offset;
        item.index_count = w.tris * 3;
    }
    v.out->triangles += item.index_count / 3;
    v.out->items.push_back(item);
}

void Level::collect(const View& view, DrawList& out) {
    out.items.clear_not_free();
    out.lods.clear_not_free();
    out.triangles = out.visited = 0;

    Visit v;
    Fmatrix full = view.full;
    v.frustum.CreateFromMatrix(full, FRUSTUM_P_ALL);
    v.eye = view.position;
    v.out = &out;
    // CRender::Calculate() with the PC's default settings, for this screen size
    const float fov_factor = _sqr(90.f / view.fov);
    const float screen = float(view.width * view.height) * fov_factor * (EPS_S + .75f) * _max(quality, .05f);
    v.discard = _sqr(3.5f) / screen;
    v.lod_a = _sqr(64.f / 3) / screen;
    v.lod_b = _sqr(48.f / 3) / screen;
    v.glod_start = _sqr(256.f / 3) / screen;
    v.glod_end = _sqr(64.f / 3) / screen;
    out.lod_fade_start = v.lod_a, out.lod_fade_end = v.lod_b;

    // The engine walks from sector to sector through portals. This draws a sector if
    // the camera is in its box or one of its portals is on screen, which never misses
    // one but can draw too much.
    for (u32 i = 0; i < sectors.size(); ++i) {
        const Sector& s = sectors[i];
        bool seen = !!visuals[s.root].box.contains(view.position);
        for (u32 p = 0; p < s.portals.size() && !seen; ++p) {
            u32 mask = v.frustum.getMask();
            seen = v.frustum.testAABB(portals[s.portals[p]].box.data(), mask) != fcvNone;
        }
        if (seen) visit(s.root, v.frustum.getMask(), v);
    }

    std::sort(out.items.begin(), out.items.end(), by_order);
    // Blended surfaces go last, furthest first.
    u32 first = 0;
    while (first < out.items.size() && out.items[first].key >> 24 < paBlend) ++first;
    std::sort(out.items.begin() + first, out.items.end(),
              [](const DrawItem& a, const DrawItem& b) { return a.distance > b.distance; });
    std::sort(out.lods.begin(), out.lods.end(), [](const LodItem& a, const LodItem& b) { return a.ssa < b.ssa; });
}
