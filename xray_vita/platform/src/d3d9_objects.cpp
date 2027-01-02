// d3d9.h and d3dx9.h: objects, locks, formats and maths. The device's states and draws are in d3d9_gl.cpp.
#include <d3dx9.h>
#include <stdio.h>

#include <algorithm>
#include <string>

#include "gl_port.h"

const char* xr_shader_folder = "shaders";

// --- Formats
UINT xr_d3d_bits(D3DFORMAT f) {
    switch (f) {
    case D3DFMT_DXT1: return 4;
    case D3DFMT_DXT2: case D3DFMT_DXT3: case D3DFMT_DXT4: case D3DFMT_DXT5: case D3DFMT_A8: case D3DFMT_L8: case D3DFMT_P8: case D3DFMT_R3G3B2: return 8;
    case D3DFMT_R5G6B5: case D3DFMT_X1R5G5B5: case D3DFMT_A1R5G5B5: case D3DFMT_A4R4G4B4: case D3DFMT_X4R4G4B4: case D3DFMT_A8P8:
    case D3DFMT_A8L8: case D3DFMT_V8U8: case D3DFMT_D16: case D3DFMT_D16_LOCKABLE: case D3DFMT_D15S1: case D3DFMT_R16F: case D3DFMT_INDEX16: return 16;
    case D3DFMT_R8G8B8: return 24;
    case D3DFMT_A16B16G16R16F: return 64;
    default: return 32;
    }
}
bool xr_d3d_blocks(D3DFORMAT f) { return f == D3DFMT_DXT1 || f == D3DFMT_DXT2 || f == D3DFMT_DXT3 || f == D3DFMT_DXT4 || f == D3DFMT_DXT5; }

// --- Surfaces and textures
IDirect3DSurface9::IDirect3DSurface9(const D3DSURFACE_DESC& d, BYTE* texture_bits) : desc(d), bits(texture_bits), owner(false), texture(0), level(0), gl_depth(0) {
    pitch = xr_d3d_blocks(d.Format) ? INT((d.Width + 3) / 4 * xr_d3d_bits(d.Format) * 2) : INT(d.Width * xr_d3d_bits(d.Format) / 8);
}
IDirect3DSurface9::~IDirect3DSurface9() {
    if (owner) free(bits);
    xr_gl_delete_depth(this);
}
void IDirect3DSurface9::need_bits() {
    if (bits) return;
    bits = (BYTE*)calloc(pitch, xr_d3d_blocks(desc.Format) ? (desc.Height + 3) / 4 : desc.Height);
    owner = true;
}
HRESULT IDirect3DSurface9::LockRect(D3DLOCKED_RECT* out, const RECT* r, DWORD) {
    need_bits();
    out->Pitch = pitch;
    out->pBits = bits;
    if (r) out->pBits = bits + (xr_d3d_blocks(desc.Format) ? r->top / 4 * pitch + r->left / 4 * xr_d3d_bits(desc.Format) * 2
                                                           : r->top * pitch + r->left * xr_d3d_bits(desc.Format) / 8);
    return S_OK;
}
HRESULT IDirect3DSurface9::UnlockRect() {
    if (!texture) return S_OK;
    xr_gl_upload(texture, GL_TEXTURE_2D, level, desc.Format, desc.Width, desc.Height, bits);
    if (!(desc.Usage & D3DUSAGE_DYNAMIC) && desc.Pool != D3DPOOL_SYSTEMMEM && xr_gl_on) {  // GL has it now
        free(bits);
        bits = 0;
        owner = false;
    }
    return S_OK;
}

static DWORD full_chain(UINT w, UINT h) {
    DWORD n = 1;
    for (; w > 1 || h > 1; ++n) { w = std::max(1u, w / 2); h = std::max(1u, h / 2); }
    return n;
}
IDirect3DTexture9::IDirect3DTexture9(UINT w, UINT h, UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool) {
    const DWORD most = full_chain(w, h);
    levels = mips && mips < most ? mips : most;
    memset(surfaces, 0, sizeof surfaces);
    for (DWORD i = 0; i < levels; ++i) {
        const D3DSURFACE_DESC d = {format, D3DRTYPE_TEXTURE, usage, pool, D3DMULTISAMPLE_NONE, 0, std::max(1u, w >> i), std::max(1u, h >> i)};
        surfaces[i] = new IDirect3DSurface9(d);
        surfaces[i]->texture = this;
        surfaces[i]->level = i;
    }
}
IDirect3DTexture9::~IDirect3DTexture9() {
    for (DWORD i = 0; i < levels; ++i) {
        surfaces[i]->texture = 0;
        surfaces[i]->Release();
    }
}
HRESULT IDirect3DTexture9::GetSurfaceLevel(UINT level, IDirect3DSurface9** out) {
    if (level >= levels) return D3DERR_INVALIDCALL;
    *out = surfaces[level];
    surfaces[level]->AddRef();
    return S_OK;
}
IDirect3DCubeTexture9::IDirect3DCubeTexture9(UINT edge, UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool) {
    levels = mips ? mips : full_chain(edge, edge);
    const D3DSURFACE_DESC d = {format, D3DRTYPE_CUBETEXTURE, usage, pool, D3DMULTISAMPLE_NONE, 0, edge, edge};
    desc = d;
}
HRESULT IDirect3DCubeTexture9::GetCubeMapSurface(D3DCUBEMAP_FACES, UINT level, IDirect3DSurface9** out) {
    D3DSURFACE_DESC d = desc;
    d.Width = d.Height = std::max(1u, desc.Width >> level);
    *out = new IDirect3DSurface9(d);
    return S_OK;
}
HRESULT IDirect3DBaseTexture9::GetLevelDesc(UINT level, D3DSURFACE_DESC* out) {
    if (level >= levels) return D3DERR_INVALIDCALL;
    if (GetType() == D3DRTYPE_TEXTURE) *out = ((IDirect3DTexture9*)this)->surfaces[level]->desc;
    else {
        *out = ((IDirect3DCubeTexture9*)this)->desc;
        out->Width = out->Height = std::max(1u, out->Width >> level);
    }
    return S_OK;
}

// --- Buffers
HRESULT IDirect3DVertexBuffer9::GetDesc(D3DVERTEXBUFFER_DESC* out) {
    const D3DVERTEXBUFFER_DESC d = {D3DFMT_UNKNOWN, D3DRTYPE_VERTEXBUFFER, usage, D3DPOOL_MANAGED, size, 0};
    *out = d;
    return S_OK;
}
HRESULT IDirect3DIndexBuffer9::GetDesc(D3DINDEXBUFFER_DESC* out) {
    const D3DINDEXBUFFER_DESC d = {D3DFMT_INDEX16, D3DRTYPE_INDEXBUFFER, usage, D3DPOOL_MANAGED, size};
    *out = d;
    return S_OK;
}

// --- Vertex declarations
static const BYTE type_size[] = {4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8, 0};
UINT D3DXGetDeclLength(const D3DVERTEXELEMENT9* e) {
    UINT n = 0;
    while (e[n].Stream != 0xff) ++n;
    return n;
}
UINT D3DXGetDeclVertexSize(const D3DVERTEXELEMENT9* e, DWORD stream) {
    UINT size = 0;
    for (; e->Stream != 0xff; ++e)
        if (e->Stream == stream) size = std::max(size, UINT(e->Offset + type_size[e->Type]));
    return size;
}
HRESULT D3DXDeclaratorFromFVF(DWORD fvf, D3DVERTEXELEMENT9* out) {
    WORD at = 0;
    auto add = [&](D3DDECLTYPE type, D3DDECLUSAGE usage, int index) {
        const D3DVERTEXELEMENT9 e = {0, at, BYTE(type), D3DDECLMETHOD_DEFAULT, BYTE(usage), BYTE(index)};
        *out++ = e;
        at = WORD(at + type_size[type]);
    };
    const DWORD position = fvf & D3DFVF_POSITION_MASK;
    if (position == D3DFVF_XYZRHW) add(D3DDECLTYPE_FLOAT4, D3DDECLUSAGE_POSITIONT, 0);
    else if (position) add(D3DDECLTYPE_FLOAT3, D3DDECLUSAGE_POSITION, 0);
    if (position >= D3DFVF_XYZB1 && position <= D3DFVF_XYZB5) {
        const int weights = int(position - D3DFVF_XYZB1) / 2 + 1;
        if (weights > 4) return E_FAIL;  // the engine has no such vertex
        add(D3DDECLTYPE(D3DDECLTYPE_FLOAT1 + weights - 1), D3DDECLUSAGE_BLENDWEIGHT, 0);
    }
    if (fvf & D3DFVF_NORMAL) add(D3DDECLTYPE_FLOAT3, D3DDECLUSAGE_NORMAL, 0);
    if (fvf & D3DFVF_PSIZE) add(D3DDECLTYPE_FLOAT1, D3DDECLUSAGE_PSIZE, 0);
    if (fvf & D3DFVF_DIFFUSE) add(D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR, 0);
    if (fvf & D3DFVF_SPECULAR) add(D3DDECLTYPE_D3DCOLOR, D3DDECLUSAGE_COLOR, 1);
    for (DWORD i = 0; i < (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT; ++i) {
        static const D3DDECLTYPE sizes[] = {D3DDECLTYPE_FLOAT2, D3DDECLTYPE_FLOAT3, D3DDECLTYPE_FLOAT4, D3DDECLTYPE_FLOAT1};
        add(sizes[fvf >> (i * 2 + 16) & 3], D3DDECLUSAGE_TEXCOORD, int(i));
    }
    const D3DVERTEXELEMENT9 end = D3DDECL_END();
    *out = end;
    return S_OK;
}
UINT D3DXGetFVFVertexSize(DWORD fvf) {
    D3DVERTEXELEMENT9 e[MAX_FVF_DECL_SIZE];
    return FAILED(D3DXDeclaratorFromFVF(fvf, e)) ? 0 : D3DXGetDeclVertexSize(e, 0);
}
HRESULT IDirect3DVertexDeclaration9::GetDeclaration(D3DVERTEXELEMENT9* out, UINT* n) {
    if (out) memcpy(out, elements, count * sizeof *out);
    *n = count;
    return S_OK;
}
HRESULT IDirect3DQuery9::GetData(void* out, DWORD size, DWORD) {
    if (!out) return S_OK;
    memset(out, 0, size);
    if (type == D3DQUERYTYPE_OCCLUSION && size >= 4) *(DWORD*)out = 1000;  // everything counts as visible
    return S_OK;
}

// --- Device
static void fill_caps(D3DCAPS9* c) {
    memset(c, 0, sizeof *c);
    c->DevCaps = D3DDEVCAPS_HWTRANSFORMANDLIGHT;
    c->RasterCaps = D3DPRASTERCAPS_SCISSORTEST;
    c->TextureCaps = D3DPTEXTURECAPS_CUBEMAP;
    c->MaxTextureWidth = c->MaxTextureHeight = 2048;
    c->MaxAnisotropy = 1;
    c->MaxSimultaneousTextures = c->MaxTextureBlendStages = 8;
    c->MaxStreams = 2;
    c->MaxStreamStride = 255;
    c->VertexShaderVersion = D3DVS_VERSION(2, 0);
    c->PixelShaderVersion = D3DPS_VERSION(2, 0);
    c->MaxVertexShaderConst = 256;
    c->NumSimultaneousRTs = 1;
    c->MaxVertexIndex = c->MaxPrimitiveCount = 0xffff;
    c->PresentationIntervals = D3DPRESENT_INTERVAL_ONE | D3DPRESENT_INTERVAL_IMMEDIATE;
    c->PS20Caps.NumTemps = 12;
    c->PS20Caps.NumInstructionSlots = 96;
}
IDirect3DSurface9* xr_plain_surface(UINT w, UINT h, D3DFORMAT f, DWORD usage) {
    const D3DSURFACE_DESC d = {f, D3DRTYPE_SURFACE, usage, D3DPOOL_DEFAULT, D3DMULTISAMPLE_NONE, 0, w, h};
    return new IDirect3DSurface9(d);
}
HRESULT IDirect3DDevice9::GetDeviceCaps(D3DCAPS9* out) { fill_caps(out); return S_OK; }
HRESULT IDirect3DDevice9::GetDisplayMode(UINT, D3DDISPLAYMODE* out) {
    const D3DDISPLAYMODE m = {present.BackBufferWidth, present.BackBufferHeight, 60, present.BackBufferFormat};
    *out = m;
    return S_OK;
}
void xr_gl_target_made(IDirect3DTexture9* t);
HRESULT IDirect3DDevice9::CreateTexture(UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DTexture9** out, HANDLE*) {
    *out = new IDirect3DTexture9(w, h, levels, usage, f, pool);
    if (usage & D3DUSAGE_RENDERTARGET) xr_gl_target_made(*out);  // d3d9_gl.cpp
    return S_OK;
}
HRESULT IDirect3DDevice9::CreateCubeTexture(UINT edge, UINT levels, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DCubeTexture9** out, HANDLE*) {
    *out = new IDirect3DCubeTexture9(edge, levels, usage, f, pool);
    return S_OK;
}
HRESULT IDirect3DDevice9::CreateVertexBuffer(UINT size, DWORD usage, DWORD, D3DPOOL, IDirect3DVertexBuffer9** out, HANDLE*) {
    *out = new IDirect3DVertexBuffer9(size, usage);
    if (!(*out)->data) Msg("! no vertex buffer of %u bytes, usage %x", size, unsigned(usage));
    return (*out)->data ? S_OK : E_OUTOFMEMORY;
}
HRESULT IDirect3DDevice9::CreateIndexBuffer(UINT size, DWORD usage, D3DFORMAT, D3DPOOL, IDirect3DIndexBuffer9** out, HANDLE*) {
    *out = new IDirect3DIndexBuffer9(size, usage);
    return (*out)->data ? S_OK : E_OUTOFMEMORY;
}
HRESULT IDirect3DDevice9::CreateDepthStencilSurface(UINT w, UINT h, D3DFORMAT f, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9** out, HANDLE*) {
    *out = xr_plain_surface(w, h, f, D3DUSAGE_DEPTHSTENCIL);
    return S_OK;
}
HRESULT IDirect3DDevice9::CreateOffscreenPlainSurface(UINT w, UINT h, D3DFORMAT f, D3DPOOL, IDirect3DSurface9** out, HANDLE*) {
    *out = xr_plain_surface(w, h, f, 0);
    return S_OK;
}
HRESULT IDirect3DDevice9::CreateQuery(D3DQUERYTYPE type, IDirect3DQuery9** out) {
    if (!out) return S_OK;
    *out = new IDirect3DQuery9;
    (*out)->type = type;
    return S_OK;
}
HRESULT IDirect3DDevice9::CreateVertexDeclaration(const D3DVERTEXELEMENT9* e, IDirect3DVertexDeclaration9** out) {
    *out = new IDirect3DVertexDeclaration9;
    (*out)->count = D3DXGetDeclLength(e) + 1;
    if ((*out)->count > MAX_FVF_DECL_SIZE) return D3DERR_INVALIDCALL;
    memcpy((*out)->elements, e, (*out)->count * sizeof *e);
    (*out)->transformed = false;
    (*out)->key = 14695981039346656037ull;
    for (; e->Stream != 0xff; ++e) {
        (*out)->transformed |= e->Usage == D3DDECLUSAGE_POSITIONT;
        const unsigned long long words[] = {e->Type, e->Usage, e->UsageIndex};
        for (int i = 0; i < 3; ++i) (*out)->key = ((*out)->key ^ words[i]) * 1099511628211ull;
    }
    return S_OK;
}

// --- The adapter: the Vita's screen and nothing else
HRESULT IDirect3D9::GetAdapterDisplayMode(UINT, D3DDISPLAYMODE* out) {
    const D3DDISPLAYMODE m = {960, 544, 60, D3DFMT_X8R8G8B8};
    *out = m;
    return S_OK;
}
HRESULT IDirect3D9::EnumAdapterModes(UINT a, D3DFORMAT, UINT, D3DDISPLAYMODE* out) { return GetAdapterDisplayMode(a, out); }
HRESULT IDirect3D9::GetAdapterIdentifier(UINT, DWORD, D3DADAPTER_IDENTIFIER9* out) {
    memset(out, 0, sizeof *out);
    strcpy(out->Description, xr_gl_on ? "OpenGL" : "no display");
    return S_OK;
}
HRESULT IDirect3D9::GetDeviceCaps(UINT, D3DDEVTYPE, D3DCAPS9* out) { fill_caps(out); return S_OK; }
HRESULT IDirect3D9::CheckDeviceFormat(UINT, D3DDEVTYPE, D3DFORMAT, DWORD usage, D3DRESOURCETYPE, D3DFORMAT f) {
    if (usage & D3DUSAGE_QUERY_VERTEXTEXTURE) return D3DERR_NOTAVAILABLE;
    switch (f) {
    case D3DFMT_R16F: case D3DFMT_G16R16F: case D3DFMT_A16B16G16R16F: case D3DFMT_R32F: case D3DFMT_G16R16: return D3DERR_NOTAVAILABLE;
    default: return S_OK;
    }
}
HRESULT IDirect3D9::CreateDevice(UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS* p, IDirect3DDevice9** out) {
    *out = new IDirect3DDevice9(*p);
    return S_OK;
}
IDirect3D9* Direct3DCreate9(UINT) {
    static bool started;
    if (!started) xr_gl_on = xr_gl_start(960, 544);
    started = true;
    return new IDirect3D9;
}

// --- D3DX: maths, with row vectors as in Direct3D
D3DXMATRIX* D3DXMatrixTranspose(D3DXMATRIX* out, const D3DXMATRIX* in) {
    const D3DXMATRIX t = *in;
    for (int i = 0; i < 4; ++i) for (int k = 0; k < 4; ++k) out->m[i][k] = t.m[k][i];
    return out;
}
D3DXMATRIX* D3DXMatrixInverse(D3DXMATRIX* out, float* determinant, const D3DXMATRIX* in) {
    double a[4][8];
    for (int i = 0; i < 4; ++i) for (int k = 0; k < 8; ++k) a[i][k] = k < 4 ? in->m[i][k] : k - 4 == i;
    double det = 1;
    for (int c = 0; c < 4; ++c) {
        int p = c;
        for (int i = c + 1; i < 4; ++i) if (fabs(a[i][c]) > fabs(a[p][c])) p = i;
        if (a[p][c] == 0) return 0;
        if (p != c) { std::swap(a[p], a[c]); det = -det; }
        det *= a[c][c];
        const double f = 1 / a[c][c];
        for (int k = 0; k < 8; ++k) a[c][k] *= f;
        for (int i = 0; i < 4; ++i) {
            const double g = a[i][c];
            if (i != c && g != 0) for (int k = 0; k < 8; ++k) a[i][k] -= g * a[c][k];
        }
    }
    for (int i = 0; i < 4; ++i) for (int k = 0; k < 4; ++k) out->m[i][k] = float(a[i][k + 4]);
    if (determinant) *determinant = float(det);
    return out;
}
D3DXMATRIX* D3DXMatrixOrthoOffCenterLH(D3DXMATRIX* out, float l, float r, float b, float t, float zn, float zf) {
    memset(out, 0, sizeof *out);
    out->_11 = 2 / (r - l);
    out->_22 = 2 / (t - b);
    out->_33 = 1 / (zf - zn);
    out->_41 = (l + r) / (l - r);
    out->_42 = (t + b) / (b - t);
    out->_43 = zn / (zn - zf);
    out->_44 = 1;
    return out;
}
D3DXPLANE* D3DXPlaneNormalize(D3DXPLANE* out, const D3DXPLANE* p) {
    const float n = sqrtf(p->a * p->a + p->b * p->b + p->c * p->c), f = n > 0 ? 1 / n : 0;
    const D3DXPLANE r = {p->a * f, p->b * f, p->c * f, p->d * f};
    *out = r;
    return out;
}
D3DXPLANE* D3DXPlaneTransform(D3DXPLANE* out, const D3DXPLANE* p, const D3DXMATRIX* m) {
    float r[4];
    for (int k = 0; k < 4; ++k) r[k] = p->a * m->m[0][k] + p->b * m->m[1][k] + p->c * m->m[2][k] + p->d * m->m[3][k];
    const D3DXPLANE t = {r[0], r[1], r[2], r[3]};
    *out = t;
    return out;
}

// --- D3DX: texture files. DDS is the only kind the game has.
ID3DXBuffer::ID3DXBuffer(DWORD bytes) : data(calloc(1, bytes ? bytes : 1)), size(bytes) {}
ID3DXBuffer::~ID3DXBuffer() { free(data); }
HRESULT D3DXGetImageInfoFromFileInMemory(const void* data, UINT size, D3DXIMAGE_INFO* out) {
    DWORD h[32];
    if (size < sizeof h) return E_FAIL;
    memcpy(h, data, sizeof h);
    if (h[0] != MAKEFOURCC('D', 'D', 'S', ' ')) return E_FAIL;
    out->Height = h[3];
    out->Width = h[4];
    out->Depth = 1;
    out->MipLevels = h[7] ? h[7] : 1;
    out->ImageFileFormat = D3DXIFF_DDS;
    out->ResourceType = h[28] & 0x200 ? D3DRTYPE_CUBETEXTURE : h[28] & 0x200000 ? D3DRTYPE_VOLUMETEXTURE : D3DRTYPE_TEXTURE;
    const DWORD flags = h[20], bits = h[22], red = h[23], alpha = flags & 1 ? h[26] : 0;
    if (flags & 4) out->Format = D3DFORMAT(h[21]);
    else if (bits == 32) out->Format = red == 0xff ? D3DFMT_A8B8G8R8 : alpha ? D3DFMT_A8R8G8B8 : D3DFMT_X8R8G8B8;
    else if (bits == 24) out->Format = D3DFMT_R8G8B8;
    else if (bits == 16) out->Format = flags & 0x80000 ? D3DFMT_V8U8 : flags & 0x20000 ? D3DFMT_A8L8 : red == 0xf800 ? D3DFMT_R5G6B5
                                     : red == 0xf00 ? D3DFMT_A4R4G4B4 : alpha ? D3DFMT_A1R5G5B5 : D3DFMT_X1R5G5B5;
    else if (bits == 8) out->Format = flags & 0x20000 ? D3DFMT_L8 : D3DFMT_A8;
    else return E_FAIL;
    return S_OK;
}
HRESULT D3DXCreateTexture(IDirect3DDevice9* device, UINT w, UINT h, UINT mips, DWORD usage, D3DFORMAT f, D3DPOOL pool, IDirect3DTexture9** out) {
    return device->CreateTexture(w, h, mips, usage, f, pool, out, 0);
}
// Uploads levels straight from the file, without a copy. xr_skip_mips is how many of the largest to leave out.
UINT xr_skip_mips = 0;
static UINT level_bytes(D3DFORMAT f, UINT w, UINT h) {
    return xr_d3d_blocks(f) ? (w + 3) / 4 * ((h + 3) / 4) * xr_d3d_bits(f) * 2 : w * xr_d3d_bits(f) / 8 * h;
}
HRESULT D3DXCreateTextureFromFileInMemoryEx(IDirect3DDevice9* device, const void* data, UINT size, UINT, UINT, UINT, DWORD usage,
                                            D3DFORMAT, D3DPOOL pool, DWORD, DWORD, D3DCOLOR, D3DXIMAGE_INFO* info, void*, IDirect3DTexture9** out) {
    D3DXIMAGE_INFO i;
    if (FAILED(D3DXGetImageInfoFromFileInMemory(data, size, &i))) return E_FAIL;
    if (info) *info = i;
    const BYTE* at = (const BYTE*)data + 128;
    const BYTE* end = (const BYTE*)data + size;
    UINT skip = std::min(xr_skip_mips, i.MipLevels - 1);
    for (UINT k = 0; k < skip; ++k) at += level_bytes(i.Format, std::max(1u, i.Width >> k), std::max(1u, i.Height >> k));
    const HRESULT made = device->CreateTexture(std::max(1u, i.Width >> skip), std::max(1u, i.Height >> skip), i.MipLevels - skip, usage, i.Format, pool, out, 0);
    if (FAILED(made)) return made;
#ifdef __vita__
    // vitaGL makes a texture larger, and usually moves it, for every level added at its end. With the smallest level
    // sent second, that happens once.
    UINT last = 0;
    if (xr_d3d_blocks(i.Format))
        for (UINT k = 1; k < (*out)->levels && (*out)->surfaces[k]->desc.Width >= 4 && (*out)->surfaces[k]->desc.Height >= 4; ++k) last = k;
    if (last > 1) {
        const BYTE* from = at;
        for (UINT k = 0; k <= last; ++k) {
            const D3DSURFACE_DESC& d = (*out)->surfaces[k]->desc;
            const UINT bytes = level_bytes(i.Format, d.Width, d.Height);
            if (from + bytes > end) break;
            if (k == 0 || k == last) xr_gl_upload(*out, GL_TEXTURE_2D, k, i.Format, d.Width, d.Height, from);
            from += bytes;
        }
    }
#else
    const UINT last = 0;
#endif
    for (UINT k = 0; k < (*out)->levels; ++k) {
        const D3DSURFACE_DESC& d = (*out)->surfaces[k]->desc;
        const UINT bytes = level_bytes(i.Format, d.Width, d.Height);
        if (at + bytes > end) break;
        if (last < 2 || (k != 0 && k != last)) xr_gl_upload(*out, GL_TEXTURE_2D, k, i.Format, d.Width, d.Height, at);
        at += bytes;
    }
    return S_OK;
}
HRESULT D3DXCreateCubeTextureFromFileInMemoryEx(IDirect3DDevice9* device, const void* data, UINT size, UINT, UINT, DWORD usage,
                                                D3DFORMAT, D3DPOOL pool, DWORD, DWORD, D3DCOLOR, D3DXIMAGE_INFO* info, void*, IDirect3DCubeTexture9** out) {
    D3DXIMAGE_INFO i;
    if (FAILED(D3DXGetImageInfoFromFileInMemory(data, size, &i))) return E_FAIL;
    if (info) *info = i;
    const HRESULT made = device->CreateCubeTexture(i.Width, i.MipLevels, usage, i.Format, pool, out, 0);
    if (FAILED(made)) return made;
    const BYTE* at = (const BYTE*)data + 128;
    const BYTE* end = (const BYTE*)data + size;
    for (int face = 0; face < 6; ++face)
        for (UINT k = 0; k < i.MipLevels; ++k) {
            const UINT edge = std::max(1u, i.Width >> k), bytes = level_bytes(i.Format, edge, edge);
            if (at + bytes > end) return S_OK;
            xr_gl_upload(*out, GL_TEXTURE_CUBE_MAP_POSITIVE_X + face, k, i.Format, edge, edge, at);
            at += bytes;
        }
    return S_OK;
}

// --- D3DX: shaders. Each one the engine asks for is made into a single text (includes and defines in it), and its
// translation is looked up under that text's hash in "shaders/". tools/make_shaders.py makes the translations from
// the texts that were missing.
static void expand_shader(std::string& out, const char* text, size_t size, ID3DXInclude* include, int depth) {
    const char* end = text + size;
    while (text < end && *text) {
        const char* eol = (const char*)memchr(text, '\n', end - text);
        if (!eol) eol = end;
        const char* p = text;
        while (p < eol && (*p == ' ' || *p == '\t')) ++p;
        char name[260];
        if (p < eol && *p == '#' && sscanf(std::string(p, eol).c_str(), "# include%*[ \t\"<]%259[^\">]", name) == 1 && include && depth < 16) {
            const void* data = 0;
            UINT bytes = 0;
            if (SUCCEEDED(include->Open(D3DXINC_LOCAL, name, 0, &data, &bytes)) && data) {
                expand_shader(out, (const char*)data, bytes, include, depth + 1);
                include->Close(data);
                out += '\n';
            }
        } else {
            out.append(text, eol);
            while (!out.empty() && out[out.size() - 1] == '\r') out.erase(out.size() - 1);
            out += '\n';
        }
        text = eol + 1;
    }
}
static FILE* open_translated(const std::string& text, char (&name)[300]) {
    unsigned long long hash = 14695981039346656037ull;
    for (size_t i = 0; i < text.size(); ++i) hash = (hash ^ (unsigned char)text[i]) * 1099511628211ull;
    snprintf(name, sizeof name, "%s/%016llx.shd", xr_shader_folder, hash);
    FILE* f = fopen(name, "rb");
    if (!f && strcmp(xr_shader_folder, "shaders")) {  // a mod's, in the data
        snprintf(name, sizeof name, "shaders/%016llx.shd", hash);
        f = fopen(name, "rb");
    }
    return f;
}
HRESULT D3DXCompileShader(LPCSTR source, UINT size, const D3DXMACRO* defines, ID3DXInclude* include, LPCSTR entry, LPCSTR profile, DWORD,
                          ID3DXBuffer** code, ID3DXBuffer** errors, ID3DXConstantTable** table) {
    std::string text = std::string("// ") + profile + ' ' + entry + '\n';
    for (; defines && defines->Name; ++defines) text += std::string("#define ") + defines->Name + ' ' + (defines->Definition ? defines->Definition : "") + '\n';
    expand_shader(text, source, size, include, 0);
    char name[300];
    if (errors) *errors = 0;
    if (table) *table = 0;
    FILE* f = open_translated(text, name);
    if (!f && !strncmp(profile, "ps", 2)) {
        // The game also gives a pixel shader the number of bones of the model that asked for it first, which it does not use. So the same one can
        // come with any of these names: a pistol or the binoculars, when nothing with bones had it before, were not drawn (2026-12-25).
        static const char* const skins[] = {"", "#define SKIN_COLOR 1\n", "#define SKIN_NONE 1\n", "#define SKIN_0 1\n", "#define SKIN_1 1\n", "#define SKIN_2 1\n"};
        const size_t first = text.find('\n') + 1;
        size_t given = 0;
        for (const char* k : skins)
            if (*k && !text.compare(first, strlen(k), k)) given = strlen(k);
        char other[300];
        for (const char* k : skins)
            if (!f) f = open_translated(text.substr(0, first) + k + text.substr(first + given), other);
    }
    if (!f) {
        strcpy(strrchr(name, '.'), ".hlsl");
        if ((f = fopen(name, "wb"))) { fwrite(text.data(), 1, text.size(), f); fclose(f); }
        *code = new ID3DXBuffer(4);
        return S_OK;
    }
    fseek(f, 0, SEEK_END);
    *code = new ID3DXBuffer(ftell(f) + 1);  // ends with a zero
    rewind(f);
    const size_t got = fread((*code)->data, 1, (*code)->size - 1, f);
    fclose(f);
    return got == (*code)->size - 1 ? S_OK : E_FAIL;
}
// A translated shader starts with "XRSH", the size of its constant table, and the table.
HRESULT D3DXFindShaderComment(const DWORD* code, DWORD, LPCVOID* out, UINT* size) {
    static const D3DXSHADER_CONSTANTTABLE none = {sizeof none};
    const bool real = code[0] == MAKEFOURCC('X', 'R', 'S', 'H');
    *out = real ? (const void*)(code + 2) : &none;
    if (size) *size = real ? code[1] : sizeof none;
    return S_OK;
}
