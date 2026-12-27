// Loads a converted level and decides what to draw. Does not touch the GPU, so it also
// runs on a PC for testing.
#pragma once
#include "engine.h"
#include "textures.h"
#include "xcook_format.h"

enum Program { prLightmap, prVertex, prTree, prTerrain, prUnlit, prLod, prSky, prCount };
enum Pass { paOpaque, paCutout, paLods, paBlend, paAdd, paCount };

struct Material {
    u8 program, pass;
    s16 textures[3];  // base, then lightmaps; -1 is none
};

struct Visual {
    Fbox box;
    Fvector center;
    float radius;
    u8 type;
    bool swi_shared;      // window list is in level.geom
    u16 material;
    const u8* vertices;   // first vertex
    const u16* indices;
    u32 index_count, vertex_count;
    xcook::MeshQuant quant;
    u32 first_child, child_count;
    s32 swi;              // index into swis, or -1
    s32 extra;            // index into trees or lods
};

// Progressive meshes: a window of the index buffer for each level of detail.
struct SwiWindow {
    u32 offset;
    u16 tris, verts;
};
struct Swi {
    u32 first, count;
};

struct Tree {
    Fmatrix xform;
    float scale[4], bias[4];  // rgb, hemi
    float sun_scale, sun_bias;
};

struct LodVertex {
    Fvector position;
    float u, v;
    u32 rgb_hemi;
    u8 sun, pad[3];
};
struct LodFacet {
    LodVertex v[4];
    Fvector normal;
};
struct Lod {
    LodFacet facets[8];
    float factor;
};

struct DrawItem {
    u32 key;  // pass, program, material: equal keys need no state change
    u32 visual;
    u32 first_index, index_count;
    float distance;
};
struct LodItem {
    u32 lod;
    u32 visual;
    float ssa;
};

struct View {
    Fvector position, direction;
    Fmatrix view, project, full;
    float fov;  // vertical, degrees
    u32 width, height;
    float near_plane, far_plane;
    void build();
};

struct DrawList {
    xr_vector<DrawItem> items;  // sorted: opaque front to back within a material, blended back to front
    xr_vector<LodItem> lods;    // back to front
    u32 triangles, visited;
    float lod_fade_start, lod_fade_end;
};

class Level {
public:
    void load(LPCSTR name);
    void collect(const View& view, DrawList& out);

    string64 name;
    xr_vector<Material> materials;
    xr_vector<TexInfo> textures;
    xr_vector<Visual> visuals;
    xr_vector<u32> children;
    xr_vector<Swi> swis;
    xr_vector<SwiWindow> windows;
    xr_vector<Tree> trees;
    xr_vector<Lod> lods;
    xcook::Collision collision;
    u8* vertex_data;
    u16* index_data;
    u32 vertex_bytes, index_bytes;
    float quality;  // 1: the PC's default distances. Lower switches to simpler meshes sooner.

private:
    struct Buffer {
        u32 offset, count, stride;
    };
    struct Sector {
        u32 root;
        xr_vector<u16> portals;
    };
    struct Portal {
        Fbox box;
    };
    struct Visit;

    void load_geometry();
    void load_collision();
    void load_visuals(IReader* fs);
    void load_materials(IReader* fs);
    void load_sectors(IReader* fs);
    void visit(u32 id, u32 mask, Visit& v);

    xr_vector<Buffer> vertex_buffers, index_buffers;
    xr_vector<Sector> sectors;
    xr_vector<Portal> portals;
};

// Bytes in a vertex: position 0, du/dv 6, normal 8, then by program.
const u32 kVertexStride = 20;
// The GPU refuses 16-bit indices from here up.
const u32 kMaxIndex = 64000;
