// Runs the Vita code that does not touch the GPU on a PC:
//   xray_test <folder with fsgame.ltx and gamedata> <output folder> [x y z yaw pitch]...
#include "../app/engine.h"
#include <sys/stat.h>

#include "lzhuf.h"
#include "xrCDB/xrCDB.h"
#include "../app/memory.h"
#include "../app/player.h"
#include "soft_render.h"

void FlushLog();
static int failures;
#define CHECK(x) do { if (!(x)) ++failures, printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } while (0)

static void write_ppm(const char* folder, int n, const Image& im) {
    char name[512];
    snprintf(name, sizeof name, "%s/view%d.ppm", folder, n);
    xr_base_path = "";
    FILE* f = fopen(name, "wb");
    R_ASSERT(f);
    fprintf(f, "P6 %u %u 255\n", im.width, im.height);
    fwrite(&im.rgb[0], 1, im.rgb.size(), f);
    fclose(f);
}

static void test_engine() {
    xr_vector<u32> v;
    for (u32 i = 0; i < 100000; ++i) v.push_back(i);
    CHECK(v.size() == 100000 && v[99999] == 99999);
    void* p = xr_malloc(10);
    memcpy(p, "123456789", 10);
    p = xr_realloc(p, 100000);
    CHECK(!strcmp((char*)p, "123456789"));
    xr_free(p);
    shared_str a = "wpn_ak74", b = "wpn_ak74";
    CHECK(a == b && a._get() == b._get());

    // x86 routines that became plain C++
    u8 from[777], to[777];
    for (u32 i = 0; i < sizeof from; ++i) from[i] = u8(i * 7);
    Memory.mem_copy(to, from, sizeof from);
    CHECK(!memcmp(from, to, sizeof from));
    u32 fill[33];
    Memory.mem_fill32(fill, 0xdeadbeef, 33);
    CHECK(fill[0] == 0xdeadbeef && fill[32] == 0xdeadbeef);
    CHECK(iFloor(-1.5f) == -2 && iFloor(1.5f) == 1 && iCeil(1.5f) == 2);

    // The engine's collision tree against brute force
    xr_vector<Fvector> verts;
    xr_vector<CDB::TRI> tris;
    CRandom random(1);
    for (u32 i = 0; i < 2000; ++i) {
        Fvector c, o;
        c.set(random.randF(-50, 50), random.randF(-50, 50), random.randF(-50, 50));
        CDB::TRI t;
        t.dummy = 0;
        for (u32 k = 0; k < 3; ++k) {
            o.set(random.randF(-4, 4), random.randF(-4, 4), random.randF(-4, 4));
            o.add(c);
            t.verts[k] = verts.size();
            verts.push_back(o);
        }
        tris.push_back(t);
    }
    CDB::MODEL model;
    model.build(&verts[0], verts.size(), &tris[0], tris.size());
    CDB::COLLIDER collider;
    u32 hits = 0, wrong = 0;
    for (u32 i = 0; i < 2000; ++i) {
        Fvector s, d;
        s.set(random.randF(-60, 60), random.randF(-60, 60), random.randF(-60, 60));
        d.set(random.randF(-1, 1), random.randF(-1, 1), random.randF(-1, 1));
        d.normalize_safe();
        float nearest = 1000;
        for (u32 t = 0; t < tris.size(); ++t) {
            Fvector e1, e2, pv, tv, qv;
            const Fvector* q = &verts[t * 3];
            e1.sub(q[1], q[0]), e2.sub(q[2], q[0]);
            pv.crossproduct(d, e2);
            const float det = e1.dotproduct(pv);
            if (_abs(det) < EPS) continue;
            tv.sub(s, q[0]);
            const float u = tv.dotproduct(pv) / det;
            qv.crossproduct(tv, e1);
            const float w = d.dotproduct(qv) / det, r = e2.dotproduct(qv) / det;
            if (u >= 0 && w >= 0 && u + w <= 1 && r > 0 && r < nearest) nearest = r;
        }
        collider.ray_options(CDB::OPT_ONLYNEAREST);
        collider.ray_query(&model, s, d, 1000);
        const float got = collider.r_count() ? collider.r_begin()->range : 1000;
        hits += nearest < 1000;
        wrong += _abs(got - nearest) > 1e-2f;
    }
    printf("engine collision: %u of 2000 rays hit, %u differ from brute force\n", hits, wrong);
    CHECK(hits > 200 && !wrong);

    // What the game's archives are packed with
    xr_vector<u8> text(50000);
    for (u32 i = 0; i < text.size(); ++i) text[i] = u8("the zone "[i % 9] + (i / 997) % 3);
    u8 *packed = 0, *unpacked = 0;
    unsigned packed_size = 0, unpacked_size = 0;
    _compressLZ(&packed, &packed_size, &text[0], text.size());
    _decompressLZ(&unpacked, &unpacked_size, packed, packed_size);
    CHECK(packed_size < text.size() && unpacked_size == text.size() && !memcmp(unpacked, &text[0], text.size()));
}

static void test_textures(const Level& level, xr_vector<xr_vector<u8> >& data) {
    u32 total = 0;
    data.resize(level.textures.size());
    for (u32 i = 0; i < level.textures.size(); ++i) {
        const TexInfo& t = level.textures[i];
        data[i].resize(t.bytes);
        load_texture(t, &data[i][0]);
        total += (t.bytes + 15) & ~15;
    }
    for (u32 w = 1; w <= 64; w *= 2)
        for (u32 h = 1; h <= 64; h *= 2) {
            xr_vector<u32> seen;
            seen.assign(w * h, 0);
            for (u32 y = 0; y < h; ++y)
                for (u32 x = 0; x < w; ++x) {
                    const u32 i = morton_index(x, y, w, h);
                    if (i < w * h) ++seen[i];
                }
            u32 bad = 0;
            for (u32 i = 0; i < w * h; ++i) bad += seen[i] != 1;
            CHECK(!bad);
        }
    CHECK(morton_index(0, 1, 4, 4) == 1 && morton_index(1, 0, 4, 4) == 2);
    mem::alloc(mem::Video, "textures", total);
}

static void test_level(const Level& level) {
    u32 bad_index = 0, programs[prCount] = {}, mixed = 0, untextured = 0;
    for (u32 i = 0; i < level.visuals.size(); ++i) {
        const Visual& v = level.visuals[i];
        if (!v.index_count) continue;
        for (u32 k = 0; k < v.index_count; ++k) bad_index += v.indices[k] >= v.vertex_count || v.indices[k] >= kMaxIndex;
        if (v.swi >= 0)
            for (u32 w = 0; w < level.swis[v.swi].count; ++w) {
                const SwiWindow& s = level.windows[level.swis[v.swi].first + w];
                bad_index += s.offset + s.tris * 3 > v.index_count;
            }
        const bool tree = v.type == 7 || v.type == 11;
        const Material& m = level.materials[v.material];
        mixed += tree != (m.program == prTree);
        untextured += m.textures[0] < 0;
        ++programs[m.program];
    }
    printf("meshes: %u lightmapped, %u vertex-lit, %u trees, %u terrain, %u unlit; %u bad indices, %u with the wrong kind of material, %u untextured\n",
           programs[prLightmap], programs[prVertex], programs[prTree], programs[prTerrain], programs[prUnlit], bad_index, mixed, untextured);
    CHECK(!bad_index && !mixed && !untextured);
}

static void test_walk(const Level& level, Player& player, int seed) {
    Input in;
    ZeroMemory(&in, sizeof in);
    CRandom random(seed);
    const xcook::ColHeader& h = *level.collision.header;
    float travelled = 0;
    bool fell = false;
    for (int i = 0; i < 30 * 600 && !fell; ++i) {  // ten minutes of wandering at 30 fps
        if (i % 45 == 0) in.look_x = random.randF(-.5f, .5f);
        in.move_y = -1;
        in.fast = true;
        const Fvector before = player.feet;
        player.update(level, in, 1 / 30.f);
        travelled += before.distance_to_xz(player.feet);
        fell = player.feet.y < h.lo[1];
    }
    printf("walk %d: %.0f m, ended at %.1f %.1f %.1f%s\n", seed, travelled, VPUSH(player.feet), fell ? ", FELL OUT" : "");
    CHECK(!fell && travelled > 100);
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    static xr_string base, module;
    base = xr_string(argv[1]) + "/";
    module = base + "eboot.bin";
    xr_base_path = base.c_str();
    xr_module_path = module.c_str();
    Debug._initialize(false);
    Core._initialize("xray_test", 0, TRUE, "fsgame.ltx");
    mem::init();
    test_engine();
    static Level level;
    level.load("l01_escape");
    test_level(level);
    xr_vector<xr_vector<u8> > data;
    test_textures(level, data);
    mem::report();
    FlushLog();

    Player player;
    if (argc > 7) {
        const xcook::ColHeader& h = *level.collision.header;
        printf("level from %.0f %.0f %.0f to %.0f %.0f %.0f\n", h.lo[0], h.lo[1], h.lo[2], h.hi[0], h.hi[1], h.hi[2]);
        for (int seed = 1; seed <= 8; ++seed) {
            player.place(level, atof(argv[3]), atof(argv[4]), atof(argv[5]), atof(argv[6]));
            test_walk(level, player, seed);
        }
    }
    const Environment env = afternoon();
    for (int a = 3, n = 0; a + 4 < argc; a += 5, ++n) {
        View view;
        view.width = 960, view.height = 544, view.fov = 55, view.near_plane = .2f, view.far_plane = 900;
        float f[5];
        for (int k = 0; k < 5; ++k) f[k] = atof(argv[a + k]);
        player.place(level, f[0], f[1], f[2], f[3]);
        player.pitch = f[4];
        view.position = player.eye();
        view.direction = player.direction();
        view.build();
        DrawList list;
        CTimer timer;
        timer.Start();
        level.collect(view, list);
        const float ms = timer.GetElapsed_sec() * 1000;
        u32 changes = 0, biggest = 0;
        for (u32 i = 0; i < list.items.size(); ++i) {
            changes += i && list.items[i].key != list.items[i - 1].key;
            biggest = _max(biggest, list.items[i].index_count / 3);
        }
        printf("view %d, eye %.1f %.1f %.1f: %u draws, %u billboards, %u triangles (largest draw %u), %u visited, %u material changes, %.2f ms\n", n,
               VPUSH(view.position), u32(list.items.size()), u32(list.lods.size()), list.triangles, biggest, list.visited, changes, ms);
        Image image;
        soft_render(level, data, view, env, list, image);
        write_ppm(argv[2], n, image);
    }
    printf(failures ? "%d CHECKS FAILED\n" : "all checks passed\n", failures);
    return failures != 0;
}
