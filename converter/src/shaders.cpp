// The game's own shaders (R1) for the port: compiled with Windows' Direct3D compiler, then written as text that is both GLSL and Cg
// (platform/src/d3d9_gl.cpp puts a few defines in front of it). They are made from the player's copy; the port ships none.
// The same as tools/make_shaders.py. A file NAME.shd: "XRSH", size of the constant table, the table as Direct3D has it, the text. NAME is the hash
// of the shader's text with includes and defines in it: D3DXCompileShader in platform/src/d3d9_objects.cpp looks for it.
#include "common.h"

#ifdef _WIN32
#include <windows.h>
#include <d3dcompiler.h>
#else
#include <dlfcn.h>
// Of vkd3d (WineHQ, LGPL), which the user's system has: its own D3DCompile. Only what is called here, in Windows' way of calling
#if defined(__x86_64__) && !defined(__ILP32__)
#define CALLED __attribute__((ms_abi))
#else
#define CALLED
#endif
struct ID3DBlob;
struct BlobCalls {
    int(CALLED* query)(ID3DBlob*, const void*, void**);
    unsigned(CALLED* add)(ID3DBlob*);
    unsigned(CALLED* release)(ID3DBlob*);
    void*(CALLED* pointer)(ID3DBlob*);
    size_t(CALLED* size)(ID3DBlob*);
};
struct ID3DBlob {
    const BlobCalls* calls;
    void* GetBufferPointer() { return calls->pointer(this); }
    size_t GetBufferSize() { return calls->size(this); }
    void Release() { calls->release(this); }
};
using HRESULT = int;
using pD3DCompile = HRESULT(CALLED*)(const void*, size_t, const char*, const void*, void*, const char*, const char*, unsigned, unsigned, ID3DBlob**, ID3DBlob**);
#define FAILED(hr) ((hr) < 0)
constexpr unsigned D3DCOMPILE_PACK_MATRIX_ROW_MAJOR = 1 << 3, D3DCOMPILE_ENABLE_BACKWARDS_COMPATIBILITY = 1 << 12;
#endif

#include <algorithm>
#include <charconv>
#include <cmath>
#include <set>

namespace {

// Which shaders the game uses with the R1 renderer, and for how many bones a vertex: n none, 0, 1 or 2 as in SKIN_NONE, SKIN_0 ...
constexpr struct { const char *name, *skins; } kShaders[] = {
    {"add_point.ps", "n2"}, {"add_spot.ps", "n2"}, {"avg4.ps", "n"}, {"base_lplanes.ps", "n0"}, {"base_lplanes.vs", "n"}, {"clouds.ps", "n"},
    {"clouds.vs", "n"}, {"detail_still.vs", "n"}, {"detail_wave.vs", "n"}, {"editor.vs", "n"}, {"impl_dt.ps", "n"}, {"impl_dt.vs", "n"},
    {"impl_l.ps", "n"}, {"impl_l.vs", "n"}, {"impl_point.vs", "n"}, {"lmap.ps", "n"}, {"lmap.vs", "n"}, {"lmap_dt.ps", "n"}, {"lmap_dt.vs", "n"},
    {"lmap_l.ps", "n"}, {"lmap_l.vs", "n"}, {"lmap_point.vs", "n"}, {"lmap_spot.vs", "n"}, {"lod.ps", "n"}, {"lod.vs", "n"}, {"model_def_hq.ps", "2"},
    {"model_def_hq.vs", "n012"}, {"model_def_lplanes.vs", "012"}, {"model_def_lq.ps", "2"}, {"model_def_lq.vs", "n012"}, {"model_def_lqs.vs", "012"},
    {"model_def_point.vs", "n012"}, {"model_def_shadow.vs", "n012"}, {"model_def_spot.vs", "n012"}, {"model_distort.vs", "012"},
    {"model_distort4ghost.vs", "012"}, {"model_distort4glass.vs", "012"}, {"model_distort_inv.vs", "0"}, {"model_env_hq.ps", "12"},
    {"model_env_hq.vs", "012"}, {"model_env_lq.ps", "12"}, {"model_env_lq.vs", "012"}, {"model_shadow.ps", "2"}, {"particle.ps", "n"},
    {"particle.vs", "n"}, {"particle_alphaonly.ps", "01"}, {"particle_distort.ps", "n"}, {"portal.vs", "n"}, {"postprocess.ps", "n"},
    {"postprocess_d.ps", "n"}, {"simple.ps", "n0"}, {"simple.vs", "n"}, {"simple_color.ps", "n"}, {"simple_point.vs", "n"}, {"simple_spot.vs", "n"},
    {"sky2.ps", "n"}, {"sky2.vs", "n"}, {"tree_s.vs", "n"}, {"tree_s_dt.vs", "n"}, {"tree_s_point.vs", "n"}, {"tree_s_spot.vs", "n"},
    {"tree_w.vs", "n"}, {"tree_w_dt.vs", "n"}, {"tree_wave_point.vs", "n"}, {"tree_wave_spot.vs", "n"}, {"vert.ps", "n"}, {"vert.vs", "n0"},
    {"vert_dt.ps", "n"}, {"vert_dt.vs", "n"}, {"vert_l.ps", "n"}, {"vert_l.vs", "n0"}, {"vert_point.vs", "n0"}, {"vert_spot.vs", "n0"},
    {"water.ps", "n"}, {"water.vs", "n"}, {"waterd.ps", "n"}, {"waterd.vs", "n"}, {"wmark.vs", "n"}, {"wmark_point.vs", "n"}, {"wmark_spot.vs", "n"},
};

// As expand_shader in platform/src/d3d9_objects.cpp: the text has to come out the same, or its hash is another
void expand(const GameFiles& files, std::string& out, const Bytes& source, int depth) {
    const char *text = reinterpret_cast<const char*>(source.data()), *end = text + source.size();
    while (text < end && *text) {
        const char* eol = std::find(text, end, '\n');
        const char* p = text;
        while (p < eol && (*p == ' ' || *p == '\t')) ++p;
        std::string name;
        if (p < eol && *p == '#' && depth < 16) {
            std::string line(p + 1, eol);
            line.erase(0, std::min(line.find_first_not_of(" \t\r"), line.size()));
            if (line.starts_with("include")) {
                const size_t from = line.find_first_not_of(" \t\"<", 7);
                if (from != line.npos && from > 7) name = line.substr(from, line.find_first_of("\">", from) - from);
            }
        }
        if (!name.empty()) {
            const std::string own = lower("shaders\\r1\\" + name), shared = lower("shaders\\" + name);
            if (files.has(own) || files.has(shared)) {
                expand(files, out, files.read(files.has(own) ? own : shared), depth + 1);
                out += '\n';
            }
        } else {
            out.append(text, eol);
            while (!out.empty() && out.back() == '\r') out.pop_back();
            out += '\n';
        }
        text = eol + 1;
    }
}

struct Operation { u32 code; const char* name; int sources; const char* text; };
constexpr Operation kOperations[] = {
    {1, "mov", 1, "{a}"}, {2, "add", 2, "{a} + {b}"}, {3, "sub", 2, "{a} - {b}"}, {4, "mad", 3, "{a} * {b} + {c}"}, {5, "mul", 2, "{a} * {b}"},
    {6, "rcp", 1, "S4(1.0 / ({a}).x)"}, {7, "rsq", 1, "S4(1.0 / sqrt(abs(({a}).x)))"}, {8, "dp3", 2, "S4(dot(({a}).xyz, ({b}).xyz))"},
    {9, "dp4", 2, "S4(dot({a}, {b}))"}, {10, "min", 2, "min({a}, {b})"}, {11, "max", 2, "max({a}, {b})"}, {12, "slt", 2, "F4(LESS({a}, {b}))"},
    {13, "sge", 2, "F4(S4(1.0) - F4(LESS({a}, {b})))"}, {14, "exp", 1, "S4(exp2(({a}).x))"}, {15, "log", 1, "S4(log2(abs(({a}).x)))"},
    {18, "lrp", 3, "mix({c}, {b}, {a})"}, {19, "frc", 1, "fract({a})"}, {31, "dcl", 0, 0}, {32, "pow", 2, "S4(pow(abs(({a}).x), ({b}).x))"},
    {33, "crs", 2, "F4(cross(({a}).xyz, ({b}).xyz), 0.0)"}, {35, "abs", 1, "abs({a})"},
    {36, "nrm", 1, "{a} * S4(1.0 / sqrt(max(dot(({a}).xyz, ({a}).xyz), 1e-12)))"}, {37, "sincos", 3, "F4(cos(({a}).x), sin(({a}).x), 0.0, 0.0)"},
    {46, "mova", 1, "{a}"}, {65, "texkill", 0, 0}, {66, "texld", 2, 0}, {81, "def", 0, 0}, {88, "cmp", 3, "mix({b}, {c}, F4(LESS({a}, S4(0.0))))"},
    {90, "dp2add", 3, "S4(dot(({a}).xy, ({b}).xy) + ({c}).x)"}};

// A number as Python writes round(x, 9)
std::string number(float f) {
    char fixed[64], digits[40];
    std::snprintf(fixed, sizeof fixed, "%.9f", double(f));
    const double x = std::strtod(fixed, nullptr);
    *std::to_chars(digits, digits + sizeof digits, std::abs(x), std::chars_format::scientific).ptr = 0;
    std::string d;
    const char* e = digits;
    for (; *e != 'e'; ++e) if (*e != '.') d += *e;
    const int power = std::atoi(e + 1);
    std::string t;
    if (power < -4 || power >= 16) {
        t = d.substr(0, 1) + (d.size() > 1 ? "." + d.substr(1) : "") + (power < 0 ? "e-" : "e+") + (std::abs(power) < 10 ? "0" : "") + std::to_string(std::abs(power));
    } else if (power < 0) t = "0." + std::string(-power - 1, '0') + d;
    else {
        if (int(d.size()) < power + 2) d.append(power + 2 - d.size(), '0');
        t = d.substr(0, power + 1) + "." + d.substr(power + 1);
    }
    return (std::signbit(x) ? "-" : "") + t;
}

std::string fill(std::string text, const std::string (&s)[3]) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i)
        if (text[i] == '{') out += s[text[i + 1] - 'a'], i += 2;
        else out += text[i];
    return out;
}

[[noreturn]] void unknown(const std::string& what) { throw std::runtime_error("no translation for " + what); }

// Direct3D's code for one shader -> the port's text, and the constant table
std::string translate(View code, Bytes& table) {
    struct Step { const Operation* op; u32 control; std::vector<u32> p; };
    std::vector<Step> steps;
    const u32 version = get<u32>(code, 0);
    for (size_t at = 1;;) {
        const u32 w = get<u32>(code, at * 4), op = w & 0xffff;
        if (op == 0xffff) break;
        size_t n;
        if (op == 0xfffe) {
            n = w >> 16 & 0x7fff;
            if (n && get<u32>(code, at * 4 + 4) == 0x42415443) {
                const View t = code.subspan((at + 2) * 4, (n - 1) * 4);
                table.assign(t.begin(), t.end());
            }
        } else {
            n = w >> 24 & 15;
            const auto known = std::find_if(std::begin(kOperations), std::end(kOperations), [&](const Operation& o) { return o.code == op; });
            if (known == std::end(kOperations)) unknown("instruction " + std::to_string(op));
            Step s{known, w >> 16 & 0xff, {}};
            for (size_t i = 0; i < n; ++i) s.p.push_back(get<u32>(code, (at + 1 + i) * 4));
            steps.push_back(s);
        }
        at += 1 + n;
    }
    const bool vertex = version >> 16 == 0xfffe;
    const std::string constant = vertex ? "vc" : "pc";
    std::map<u32, std::vector<float>> defs;
    for (const Step& s : steps)
        if (s.op->code == 81) {
            std::vector<float> v(4);
            std::memcpy(v.data(), &s.p.at(1), 16);
            defs[s.p[0] & 0x7ff] = v;
        }
    std::vector<std::string> head, body;
    std::set<u32> temps;
    std::set<std::string> outs;
    std::set<char> address;
    u32 used = 0;
    auto kind_of = [](u32 t) { return (t >> 28 & 7) | (t >> 8 & 0x18); };
    auto source = [&](const std::vector<u32>& p, size_t& i) {
        const u32 t = p[i++], kind = kind_of(t), n = t & 0x7ff;
        std::string name;
        if (kind == 0) temps.insert(n), name = "r" + std::to_string(n);
        else if (kind == 1) name = "v" + std::to_string(n);
        else if (kind == 2) {
            if (t >> 13 & 1) {
                const char c = "xyzw"[p.at(i++) >> 16 & 3];
                address.insert(c);
                name = constant + "[a0" + c + " + " + std::to_string(n) + "]";
            } else if (defs.contains(n)) name = "k" + std::to_string(n);
            else used = std::max(used, n + 1), name = constant + "[" + std::to_string(n) + "]";
        } else if (kind == 3) name = "t" + std::to_string(n);
        else if (kind == 10) name = "s" + std::to_string(n);
        else unknown("source register " + std::to_string(kind));
        std::string swizzle;
        for (int k = 0; k < 4; ++k) swizzle += "xyzw"[t >> (16 + 2 * k) & 3];
        if (kind != 10 && swizzle != "xyzw") name += "." + swizzle;
        switch (t >> 24 & 15) {
            case 0: return name;
            case 1: return "(-" + name + ")";
            case 11: return "abs(" + name + ")";
            case 12: return "(-abs(" + name + "))";
        }
        unknown("a source modifier");
    };
    for (const Step& s : steps) {
        const std::string op = s.op->name;
        const std::vector<u32>& p = s.p;
        if (op == "def") continue;
        if (op == "dcl") {
            static const char* const usage[] = {"position", "weight", "indices", "normal", "psize", "texcoord", "tangent", "binormal", 0, "positiont", "color"};
            const u32 kind = kind_of(p.at(1)), n = p[1] & 0x7ff;
            if (kind == 10) {
                const u32 form = p[0] >> 27 & 15;
                if (form < 2 || form > 4) unknown("a sampler");
                head.push_back("sampler " + std::to_string(n) + (form == 2 ? " 2D" : form == 3 ? " Cube" : " 3D"));
            } else if (vertex) {
                const u32 u = p[0] & 31;
                if (u >= std::size(usage) || !usage[u]) unknown("a vertex input");
                head.push_back(std::string("in ") + usage[u] + std::to_string(p[0] >> 16 & 15) + " v" + std::to_string(n));
            } else head.push_back(std::string("in ") + (kind == 3 ? "t" : "v") + std::to_string(n));
            continue;
        }
        const u32 t = p.at(0), kind = kind_of(t), n = t & 0x7ff;
        if (op == "texkill") {
            const std::string w = (kind == 3 ? "t" : "r") + std::to_string(n);
            body.push_back("if (" + w + ".x < 0.0 || " + w + ".y < 0.0 || " + w + ".z < 0.0) discard;");
            continue;
        }
        std::string to;
        if (kind == 0) temps.insert(n), to = "r" + std::to_string(n);
        else if (kind == 4 && n < 3) to = n == 0 ? "oPos" : n == 1 ? "oFog" : "oPts";
        else if (kind == 5) to = "oD" + std::to_string(n);
        else if (kind == 6) to = "oT" + std::to_string(n);
        else if (kind == 8) to = "oC" + std::to_string(n);
        else if (kind == 3) to = "a0";
        else unknown("target register " + std::to_string(kind));
        if (to[0] == 'o') outs.insert(to);
        std::string mask, src[3];
        for (int k = 0; k < 4; ++k) if (t >> (16 + k) & 1) mask += "xyzw"[k];
        size_t at = 1;
        for (int k = 0; k < s.op->sources && at < p.size(); ++k) src[k] = source(p, at);
        if (kind == 3 && vertex) {
            if (op != "mova" && op != "mov") unknown("an address from " + op);
            for (const char c : mask) address.insert(c), body.push_back(std::string("a0") + c + " = int(floor((" + src[0] + ")." + c + " + 0.5));");
            continue;
        }
        std::string e;
        if (op == "texld") {
            const u32 unit = u32(std::stoi(src[1].substr(1)));
            u32 form = 0;
            for (const Step& d : steps)
                if (d.op->code == 31 && kind_of(d.p.at(1)) == 10 && (d.p[1] & 0x7ff) == unit) form = d.p[0] >> 27 & 15;
            std::string where = "(" + src[0] + (form == 2 ? ").xy" : ").xyz");
            if (s.control == 1) where = "(" + src[0] + ").xy / (" + src[0] + ").w";
            else if (s.control) unknown("a biased texture read");
            e = std::string("TEX") + (form == 2 ? "2D" : form == 3 ? "Cube" : "3D") + "(" + src[1] + ", " + where + ")";
        } else e = fill(s.op->text, src);
        if (t >> 20 & 1) e = "clamp(" + e + ", 0.0, 1.0)";
        if (to == "oFog" || to == "oPts") mask = "x";
        body.push_back(mask.size() == 4 ? to + " = " + e + ";" : to + "." + mask + " = (" + e + ")." + mask + ";");
    }
    if (table.empty()) throw std::runtime_error("a shader has no table of constants");
    for (u32 i = 0, count = get<u32>(table, 12), info = get<u32>(table, 16); i < count; ++i)
        if (get<u16>(table, info + 20 * i + 4) == 2)
            used = std::max(used, u32(get<u16>(table, info + 20 * i + 6)) + get<u16>(table, info + 20 * i + 8));
    std::string out = vertex ? "vertex\n" : "pixel\n";
    for (const std::string& h : head) out += h + "\n";
    out += "constants " + std::to_string(used) + "\n";
    for (const std::string& o : outs) out += "out " + o + "\n";
    out += "body\n";
    for (const u32 r : temps) out += "F4 r" + std::to_string(r) + " = S4(0.0);\n";
    for (const auto& [k, v] : defs) out += "F4 k" + std::to_string(k) + " = F4(" + number(v[0]) + ", " + number(v[1]) + ", " + number(v[2]) + ", " + number(v[3]) + ");\n";
    for (const char c : address) out += std::string("int a0") + c + " = 0;\n";
    for (const std::string& b : body) out += b + "\n";
    return out;
}

pD3DCompile shader_compiler() {
#ifndef _WIN32
    setenv("VKD3D_DEBUG", "none", 0);  // it says for each shader that it ignores the flags
    setenv("VKD3D_SHADER_DEBUG", "none", 0);
    void* const compiler = dlopen("libvkd3d-utils.so.1", RTLD_NOW | RTLD_LOCAL);
    const auto compile = compiler ? reinterpret_cast<pD3DCompile>(dlsym(compiler, "D3DCompile")) : nullptr;
    if (!compile) throw std::runtime_error("the shader compiler of vkd3d (libvkd3d-utils.so.1) is missing. Install your system's package \"vkd3d\", \"libvkd3d-utils1\" or the like.");
#else
    const HMODULE compiler = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto compile = compiler ? reinterpret_cast<pD3DCompile>(reinterpret_cast<void*>(GetProcAddress(compiler, "D3DCompile"))) : nullptr;
    if (!compile) throw std::runtime_error("Windows' shader compiler (d3dcompiler_47.dll) is missing. Windows Update installs it.");
#endif
    return compile;
}

}  // namespace

void check_shader_compiler() { shader_compiler(); }

size_t convert_shaders(const GameFiles& files, const fs::path& out) {
    const pD3DCompile compile = shader_compiler();
    std::atomic<size_t> made{0}, ready{0};
    parallel_for(std::size(kShaders), [&](size_t number) {
        const auto& [name, skins] = kShaders[number];
        const std::string file = std::string("shaders\\r1\\") + name;
        const Bytes source = files.read(file);
        const std::string text(source.begin(), source.end());
        const bool vertex = file.ends_with(".vs");
        // Which version the shader asks for, by the name of its main function: _CreateVS and _CreatePS in ResourceManager_Resources.cpp
        std::string profile = vertex ? "vs_2_0" : "ps_2_0", entry = "main";
        for (const char* v : {"vs_1_1", "vs_2_0", "ps_1_1", "ps_1_2", "ps_1_3", "ps_1_4", "ps_2_0"})
            if ((v[0] == 'v') == vertex && text.find(std::string("main_") + v) != text.npos) profile = v, entry = std::string("main_") + v;
        for (const char* skin = skins; *skin; ++skin) {
            std::string full = "// " + profile + " " + entry + "\n#define SKIN_" + (*skin == 'n' ? "NONE" : std::string(1, *skin)) + " 1\n";
            expand(files, full, source, 0);
            u64 hash = 14695981039346656037ull;
            for (const char c : full) hash = (hash ^ u8(c)) * 1099511628211ull;
#ifndef _WIN32  // vkd3d 2.1 does not know a register for one kind of shader only (skin.h, which only vertex shaders include). The name is made already
            for (size_t at; (at = full.find("register(vs,")) != full.npos;) full.erase(at + 9, 3);
            // It ignores the flag for the order of matrices, and takes a product with a matrix apart into single numbers, 28 steps instead of 4
            full.insert(0, "#pragma pack_matrix(row_major)\n"
                           "float4 rows(float4x4 m, float4 v) { return float4(dot(m[0], v), dot(m[1], v), dot(m[2], v), dot(m[3], v)); }\n"
                           "float3 rows(float3x4 m, float4 v) { return float3(dot(m[0], v), dot(m[1], v), dot(m[2], v)); }\n"
                           "float3 rows(float3x4 m, float3 v) { return float3(dot(m[0].xyz, v), dot(m[1].xyz, v), dot(m[2].xyz, v)); }\n"
                           "#define mul rows\n");
#endif
            ID3DBlob *code = nullptr, *errors = nullptr;
            const HRESULT hr = compile(full.data(), full.size(), nullptr, nullptr, nullptr, entry.c_str(), vertex ? "vs_2_0" : "ps_2_0",
                                       D3DCOMPILE_PACK_MATRIX_ROW_MAJOR | D3DCOMPILE_ENABLE_BACKWARDS_COMPATIBILITY, 0, &code, &errors);
            const std::string message = errors ? static_cast<const char*>(errors->GetBufferPointer()) : "";
            if (errors) errors->Release();
            if (FAILED(hr)) throw std::runtime_error(file + " does not compile: " + message);
            const u8* bytes = static_cast<const u8*>(code->GetBufferPointer());
            const Bytes copy(bytes, bytes + code->GetBufferSize());
            code->Release();
            Bytes table, shd = {'X', 'R', 'S', 'H'};
            const std::string body = translate(copy, table);
            put(shd, u32(table.size()));
            shd.insert(shd.end(), table.begin(), table.end());
            shd.insert(shd.end(), body.begin(), body.end());
            char id[24];
            std::snprintf(id, sizeof id, "%016llx.shd", static_cast<unsigned long long>(hash));
            write_file(out / id, shd);
            ++made;
        }
        progress(Step::Shaders, double(++ready) / double(std::size(kShaders)));
    });
    return made;
}
