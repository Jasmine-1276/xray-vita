// Draws a Level with vitaGL.
//
// Level geometry and textures are read straight into vitaGL's memory pools, in the
// layout the GPU uses, and handed over with vglBufferData and vglSetupTexture. Nothing
// is copied or converted, neither at load time nor per draw.
#include "renderer.h"

#include <vitaGL.h>

#include "memory.h"
#include "shaders.h"

static const u32 kFrames = 3;  // vitaGL's triple buffering: data must live this long
static const u32 kMaxBillboards = 2048;

static struct {
    BillboardVertex* billboards;
    SkyVertex* sky;
} dynamic[kFrames];
static u32 frame_index;
static GLuint vertex_buffer, index_buffer, quad_buffer;
static xr_vector<GLuint> textures;

// Shaders -----------------------------------------------------------------------

struct Attribute {
    LPCSTR name;
    u8 offset, count;
    GLenum type;
    GLboolean normalized;
};

struct Pipeline {
    GLuint program;
    const Attribute* attributes;
    u32 stride;
    GLint wvp, sun, fog, sun_color, hemi, ambient, scale, bias, tree_sun, fog_color;
    u32 frame;  // when the constants that all meshes share were last set
};
static Pipeline pipelines[prCount][paCount];

static GLuint compile(LPCSTR name, GLenum type, const xr_string& source) {
    const GLuint shader = glCreateShader(type);
    const GLchar* text = source.c_str();
    glShaderSource(shader, 1, &text, 0);
    glCompileShader(shader);
    GLint good = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &good);
    if (!good) {
        static char log[4096];
        GLsizei length = 0;
        glGetShaderInfoLog(shader, sizeof log - 1, &length, log);
        log[length] = 0;
        Msg("! %s", log);
        Debug.fatal(DEBUG_INFO, log[0] ? "Shader '%s' does not compile, see above" : "Shader '%s' does not compile. Is libshacccg.suprx in ur0:/data/?", name);
    }
    return shader;
}

static void create_pipelines() {
    static const Attribute lightmap[] = {{"aPosition", 0, 3, GL_SHORT, GL_FALSE},
                                         {"aFraction", 6, 2, GL_UNSIGNED_BYTE, GL_TRUE},
                                         {"aNormal", 8, 4, GL_UNSIGNED_BYTE, GL_TRUE},
                                         {"aTexcoord", 12, 2, GL_SHORT, GL_FALSE},
                                         {"aLightmap", 16, 2, GL_SHORT, GL_FALSE},
                                         {0}};
    static const Attribute color[] = {{"aPosition", 0, 3, GL_SHORT, GL_FALSE},
                                      {"aFraction", 6, 2, GL_UNSIGNED_BYTE, GL_TRUE},
                                      {"aNormal", 8, 4, GL_UNSIGNED_BYTE, GL_TRUE},
                                      {"aColor", 12, 4, GL_UNSIGNED_BYTE, GL_TRUE},
                                      {"aTexcoord", 16, 2, GL_SHORT, GL_FALSE},
                                      {0}};
    static const Attribute tree[] = {{"aPosition", 0, 3, GL_SHORT, GL_FALSE},
                                     {"aNormal", 8, 4, GL_UNSIGNED_BYTE, GL_TRUE},
                                     {"aTexcoord", 12, 2, GL_SHORT, GL_FALSE},
                                     {0}};
    static const Attribute lod[] = {{"aPosition", 0, 3, GL_FLOAT, GL_FALSE},
                                    {"aTexcoord", 12, 4, GL_FLOAT, GL_FALSE},
                                    {"aColor", 28, 4, GL_UNSIGNED_BYTE, GL_TRUE},
                                    {"aFactors", 32, 4, GL_UNSIGNED_BYTE, GL_TRUE},
                                    {0}};
    static const Attribute sky[] = {{"aPosition", 0, 4, GL_FLOAT, GL_FALSE}, {"aDirection", 16, 3, GL_FLOAT, GL_FALSE}, {0}};
    static_assert(sizeof(BillboardVertex) == 36 && sizeof(SkyVertex) == 28, "layouts above");

    static const struct {
        LPCSTR name, vs, fs;
        const Attribute* attributes;
        u32 stride;
        u32 passes;  // bit per Pass
    } sources[prCount] = {
        {"lightmap", kLightmapVS, kLightmapFS, lightmap, kVertexStride, 1 << paOpaque | 1 << paCutout | 1 << paBlend},
        {"vertex", kVertexVS, kVertexFS, color, kVertexStride, 1 << paOpaque | 1 << paCutout | 1 << paBlend},
        {"tree", kTreeVS, kVertexFS, tree, kVertexStride, 1 << paOpaque | 1 << paCutout},
        {"terrain", kLightmapVS, kTerrainFS, lightmap, kVertexStride, 1 << paOpaque},
        {"unlit", kVertexVS, kUnlitFS, color, kVertexStride, 1 << paOpaque | 1 << paAdd},
        {"lod", kLodVS, kLodFS, lod, sizeof(BillboardVertex), 1 << paLods},
        {"sky", kSkyVS, kSkyFS, sky, sizeof(SkyVertex), 1 << paOpaque},
    };

    for (int p = 0; p < prCount; ++p) {
        const auto& s = sources[p];
        const GLuint vertex = compile(s.name, GL_CG_VERTEX_SHADER_EXT, p == prSky ? xr_string(s.vs) : xr_string(kVertexCommon) + s.vs);
        for (int pass = 0; pass < paCount; ++pass) {
            if (!(s.passes & 1 << pass)) continue;
            xr_string source;
            if (pass == paCutout || pass == paLods) source += "#define CUTOUT\n";
            if (pass == paAdd) source += "#define ADD\n";
            if (p != prSky) source += kFragmentCommon;
            source += s.fs;

            Pipeline& out = pipelines[p][pass];
            out.program = glCreateProgram();
            glAttachShader(out.program, vertex);
            glAttachShader(out.program, compile(s.name, GL_CG_FRAGMENT_SHADER_EXT, source));
            out.attributes = s.attributes;
            out.stride = s.stride;
            for (u32 a = 0; s.attributes[a].name; ++a) glBindAttribLocation(out.program, a, s.attributes[a].name);
            glLinkProgram(out.program);
            GLint good = GL_FALSE;
            glGetProgramiv(out.program, GL_LINK_STATUS, &good);
            if (!good) Debug.fatal(DEBUG_INFO, "Shader program '%s' does not link", s.name);
            glUseProgram(out.program);
            out.wvp = glGetUniformLocation(out.program, "uWVP");
            out.sun = glGetUniformLocation(out.program, "uSun");
            out.fog = glGetUniformLocation(out.program, "uFog");
            out.sun_color = glGetUniformLocation(out.program, "uSunColor");
            out.hemi = glGetUniformLocation(out.program, "uHemi");
            out.ambient = glGetUniformLocation(out.program, "uAmbient");
            out.scale = glGetUniformLocation(out.program, "uScale");
            out.bias = glGetUniformLocation(out.program, "uBias");
            out.tree_sun = glGetUniformLocation(out.program, "uTreeSun");
            out.fog_color = glGetUniformLocation(out.program, "uFogColor");
            glUniform1i(glGetUniformLocation(out.program, "uBase"), 0);
            glUniform1i(glGetUniformLocation(out.program, "uLight"), 1);
            glUniform1i(glGetUniformLocation(out.program, "uSky"), p == prLod ? 1 : 2);
        }
    }
}

// Setup -------------------------------------------------------------------------

void Renderer::init() {
    vglSetParamBufferSize(mem::kParameterBuffer);
    vglSetVDMBufferSize(512 * 1024);
    vglSetCircularPoolSize(3 * mem::MiB);  // vitaGL's own temporary data; 32 MB unless told otherwise
    vglUseTripleBuffering(GL_TRUE);
    vglUseExtraMem(GL_FALSE);  // never spill into the C heap
    vglSetShaderCachePath("ux0:data/xray/shader_cache");
    vglInitWithCustomSizes(0, kWidth, kHeight, mem::kPool[mem::Main], mem::kPool[mem::Video], 0, 0, SCE_GXM_MULTISAMPLE_NONE);
    limit_rate(true);
    mem::pools_created();

    create_pipelines();

    const u32 frame_size = kMaxBillboards * 4 * sizeof(BillboardVertex) + 3 * sizeof(SkyVertex);
    u8* data = (u8*)mem::alloc(mem::Main, "billboards", frame_size * kFrames + kMaxBillboards * 6 * sizeof(u16));
    for (u32 i = 0; i < kFrames; ++i) {
        dynamic[i].billboards = (BillboardVertex*)(data + frame_size * i);
        dynamic[i].sky = (SkyVertex*)(dynamic[i].billboards + kMaxBillboards * 4);
    }
    u16* quads = (u16*)(data + frame_size * kFrames);
    for (u32 q = 0; q < kMaxBillboards; ++q) {
        static const u16 corners[6] = {0, 1, 2, 0, 2, 3};
        for (int k = 0; k < 6; ++k) quads[q * 6 + k] = u16(q * 4 + corners[k]);
    }
    glGenBuffers(1, &vertex_buffer);
    glGenBuffers(1, &index_buffer);
    glGenBuffers(1, &quad_buffer);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quad_buffer);
    vglBufferData(GL_ELEMENT_ARRAY_BUFFER, quads);

    glViewport(0, 0, kWidth, kHeight);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glFrontFace(GL_CW);  // as Direct3D, which the game's meshes are made for
    glCullFace(GL_BACK);
}

void Renderer::upload(const Level& level) {
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer);
    vglBufferData(GL_ELEMENT_ARRAY_BUFFER, level.index_data);

    u32 total = 0;
    for (u32 i = 0; i < level.textures.size(); ++i) total += (level.textures[i].bytes + 15) & ~15;
    u8* data = (u8*)mem::alloc(mem::Video, "textures", total);
    textures.resize(level.textures.size());
    glGenTextures(textures.size(), &textures[0]);
    glActiveTexture(GL_TEXTURE0);
    for (u32 i = 0; i < level.textures.size(); ++i) {
        const TexInfo& info = level.textures[i];
        load_texture(info, data);
        static const SceGxmTextureFormat formats[] = {SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR, SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR,
                                                      SCE_GXM_TEXTURE_FORMAT_UBC4_RRRR, SCE_GXM_TEXTURE_FORMAT_PVRTII4BPP_ABGR};
        // Lightmaps and billboards are atlases
        const bool atlas = strstr(info.file, "lmap#") || strstr(info.file, "level_lods");
        glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, atlas ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, atlas ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, info.mips > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        vglSetupTexture(GL_TEXTURE_2D, data, formats[info.format], SCE_GXM_TEXTURE_SWIZZLED, info.width, info.height, info.mips);
        data += (info.bytes + 15) & ~15;
    }
    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) Debug.fatal(DEBUG_INFO, "vitaGL error 0x%x while setting up textures", error);
}

// Drawing -----------------------------------------------------------------------

void Renderer::draw(const Level& level, const View& view, const Environment& env, const DrawList& list, FrameStats& stats) {
    CTimer timer;
    timer.Start();
    stats.draws = stats.state_changes = stats.billboards = 0;
    ++frame_index;
    auto& frame = dynamic[frame_index % kFrames];

    const float sun_color[4] = {env.sun.x, env.sun.y, env.sun.z, 1}, hemi[4] = {env.hemi.x, env.hemi.y, env.hemi.z, 1};
    const float ambient[4] = {env.ambient.x, env.ambient.y, env.ambient.z, 1}, fog_color[4] = {env.fog.x, env.fog.y, env.fog.z, 1};
    const float fog_scale = 1 / (env.fog_far - env.fog_near), fog[4] = {fog_scale, -env.fog_near * fog_scale, 0, 0};

    glDepthMask(GL_TRUE);
    glClearColor(env.fog.x, env.fog.y, env.fog.z, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_CULL_FACE);

    const Pipeline* current = 0;
    s16 bound[3] = {-1, -1, -1};
    glBindBuffer(GL_ARRAY_BUFFER, vertex_buffer);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer);

    auto use = [&](Pipeline& p, int pass) {
        if (current == &p) return;
        R_ASSERT(p.program);
        ++stats.state_changes;
        glUseProgram(p.program);
        for (u32 a = 0; p.attributes[a].name; ++a) {
            const Attribute& x = p.attributes[a];
            glEnableVertexAttribArray(a);
            glVertexAttribPointer(a, x.count, x.type, x.normalized, p.stride, (const void*)size_t(x.offset));
        }
        glDepthMask(pass < paBlend);
        if (pass >= paBlend) {
            glEnable(GL_BLEND);
            if (pass == paAdd) glBlendFunc(GL_ONE, GL_ONE);
            else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        } else
            glDisable(GL_BLEND);
        if (p.frame != frame_index) {
            p.frame = frame_index;
            glUniform4fv(p.fog, 1, fog);
            glUniform4fv(p.sun_color, 1, sun_color);
            glUniform4fv(p.hemi, 1, hemi);
            glUniform4fv(p.ambient, 1, ambient);
            glUniform4fv(p.fog_color, 1, fog_color);
        }
        current = &p;
    };
    auto bind = [&](const Material& m) {
        for (int t = 0; t < 3; ++t)
            if (m.textures[t] >= 0 && m.textures[t] != bound[t]) {
                glActiveTexture(GL_TEXTURE0 + t);
                glBindTexture(GL_TEXTURE_2D, textures[m.textures[t]]);
                bound[t] = m.textures[t];
            }
    };
    auto constants = [&](const Pipeline& p, const MeshConstants& c) {
        glUniform4fv(p.wvp, 4, c.wvp[0]);
        glUniform4fv(p.sun, 1, c.sun);
    };

    auto draw_billboards = [&]() {
        const u32 count = _min(u32(list.lods.size()), kMaxBillboards);
        if (!count) return;
        for (u32 i = 0; i < count; ++i) {
            BillboardVertex quad[4];  // the buffer is uncached: fill it in one go
            build_billboard(level, list.lods[list.lods.size() - 1 - i], list, view.position, quad);
            CopyMemory(frame.billboards + i * 4, quad, sizeof quad);
        }
        Pipeline& p = pipelines[prLod][paLods];
        use(p, paLods);
        Visual identity;
        ZeroMemory(&identity, sizeof identity);
        identity.quant.step = 1;
        MeshConstants c;
        mesh_constants(level, identity, view, env, c);
        constants(p, c);
        bind(level.materials[level.visuals[list.lods[0].visual].material]);
        vglBufferData(GL_ARRAY_BUFFER, frame.billboards);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quad_buffer);
        glDisable(GL_CULL_FACE);
        glDrawElements(GL_TRIANGLES, count * 6, GL_UNSIGNED_SHORT, 0);
        glEnable(GL_CULL_FACE);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer);
        stats.billboards = count;
        ++stats.draws;
    };
    auto draw_sky = [&]() {
        SkyVertex triangle[3];
        build_sky(view, triangle);
        CopyMemory(frame.sky, triangle, sizeof triangle);
        use(pipelines[prSky][paOpaque], paOpaque);
        glDepthMask(GL_FALSE);
        vglBufferData(GL_ARRAY_BUFFER, frame.sky);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, quad_buffer);
        glDisable(GL_CULL_FACE);
        glDrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, 0);
        glEnable(GL_CULL_FACE);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, index_buffer);
        ++stats.draws;
    };

    // The sky comes after everything solid, so that the GPU skips it wherever it is hidden.
    bool solid_done = false;
    for (u32 i = 0; i < list.items.size(); ++i) {
        const DrawItem& item = list.items[i];
        const Visual& v = level.visuals[item.visual];
        const Material& m = level.materials[v.material];
        if (m.pass > paLods && !solid_done) draw_billboards(), draw_sky(), solid_done = true;
        if (m.textures[0] < 0) continue;
        Pipeline& p = pipelines[m.program][m.pass];
        use(p, m.pass);
        bind(m);
        MeshConstants c;
        mesh_constants(level, v, view, env, c);
        constants(p, c);
        if (m.program == prTree) {
            const Tree& tree = level.trees[v.extra];
            const float s[4] = {tree.sun_scale, tree.sun_bias, 0, 0};
            glUniform4fv(p.scale, 1, tree.scale);
            glUniform4fv(p.bias, 1, tree.bias);
            glUniform4fv(p.tree_sun, 1, s);
        }
        vglBufferData(GL_ARRAY_BUFFER, v.vertices);
        glDrawElements(GL_TRIANGLES, item.index_count, GL_UNSIGNED_SHORT,
                       (const void*)((const u8*)(v.indices + item.first_index) - (const u8*)level.index_data));
        ++stats.draws;
    }
    if (!solid_done) draw_billboards(), draw_sky();
    stats.cpu_ms = timer.GetElapsed_sec() * 1000;
}

void Renderer::present(FrameStats& stats) {
    CTimer timer;
    timer.Start();
    vglSwapBuffers(GL_FALSE);
    stats.wait_ms = timer.GetElapsed_sec() * 1000;
    const GLenum error = glGetError();
    static bool reported = false;
    if (error != GL_NO_ERROR && !reported) {
        Msg("! vitaGL error 0x%x while drawing", error);
        reported = true;
    }
}

void Renderer::screenshot(LPCSTR file) {
    xr_vector<u8> pixels(kWidth * kHeight * 4), out(kWidth * kHeight * 3);
    glReadPixels(0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, &pixels[0]);
    for (u32 y = 0; y < kHeight; ++y)
        for (u32 x = 0; x < kWidth; ++x)
            CopyMemory(&out[((kHeight - 1 - y) * kWidth + x) * 3], &pixels[(y * kWidth + x) * 4], 3);
    if (IWriter* w = FS.w_open(file)) {
        w->w_printf("P6 %u %u 255\n", kWidth, kHeight);
        w->w(&out[0], out.size());  // in one go: small writes take very long
        FS.w_close(w);
    }
}

void Renderer::limit_rate(bool on) { eglSwapInterval(0, on ? 2 : 0); }

void Renderer::finish() { glFinish(); }
