// The part of Direct3D 9 the engine uses, as plain classes. Values follow the public API,
// because the engine stores some of them in its files.
// platform/src/d3d9_objects.cpp has the objects, d3d9_gl.cpp draws with OpenGL or vitaGL. Without a GL context
// (xr_gl_start, see gl_port.h) everything works but nothing is drawn.
#pragma once
#include "windows.h"

typedef DWORD D3DCOLOR;
#define D3DCOLOR_ARGB(a, r, g, b) ((D3DCOLOR)((((a) & 0xff) << 24) | (((r) & 0xff) << 16) | (((g) & 0xff) << 8) | ((b) & 0xff)))
#define D3DCOLOR_RGBA(r, g, b, a) D3DCOLOR_ARGB(a, r, g, b)
#define D3DCOLOR_XRGB(r, g, b) D3DCOLOR_ARGB(0xff, r, g, b)
#define D3D_OK S_OK
#define D3D_SDK_VERSION 32
#define D3DADAPTER_DEFAULT 0
#define D3DERR_DEVICELOST ((HRESULT)0x88760868)
#define D3DERR_DEVICENOTRESET ((HRESULT)0x88760869)
#define D3DERR_NOTAVAILABLE ((HRESULT)0x8876086a)
#define D3DERR_OUTOFVIDEOMEMORY ((HRESULT)0x8876017c)
#define D3DERR_INVALIDCALL ((HRESULT)0x8876086c)
#define MAKEFOURCC(a, b, c, d) ((DWORD)(BYTE)(a) | ((DWORD)(BYTE)(b) << 8) | ((DWORD)(BYTE)(c) << 16) | ((DWORD)(BYTE)(d) << 24))

enum D3DFORMAT : DWORD {
    D3DFMT_UNKNOWN = 0, D3DFMT_R8G8B8 = 20, D3DFMT_A8R8G8B8 = 21, D3DFMT_X8R8G8B8 = 22, D3DFMT_R5G6B5 = 23, D3DFMT_X1R5G5B5 = 24,
    D3DFMT_A1R5G5B5 = 25, D3DFMT_A4R4G4B4 = 26, D3DFMT_R3G3B2 = 27, D3DFMT_A8 = 28, D3DFMT_X4R4G4B4 = 30, D3DFMT_A8B8G8R8 = 32,
    D3DFMT_G16R16 = 34, D3DFMT_A8P8 = 40, D3DFMT_P8 = 41, D3DFMT_L8 = 50, D3DFMT_A8L8 = 51, D3DFMT_V8U8 = 60, D3DFMT_Q8W8V8U8 = 63,
    D3DFMT_D16_LOCKABLE = 70, D3DFMT_D32 = 71, D3DFMT_D15S1 = 73, D3DFMT_D24S8 = 75, D3DFMT_D24X8 = 77, D3DFMT_D24X4S4 = 79,
    D3DFMT_D16 = 80, D3DFMT_INDEX16 = 101, D3DFMT_INDEX32 = 102, D3DFMT_R16F = 111, D3DFMT_G16R16F = 112, D3DFMT_A16B16G16R16F = 113,
    D3DFMT_R32F = 114, D3DFMT_DXT1 = 0x31545844, D3DFMT_DXT2 = 0x32545844, D3DFMT_DXT3 = 0x33545844, D3DFMT_DXT4 = 0x34545844,
    D3DFMT_DXT5 = 0x35545844
};
enum D3DPOOL { D3DPOOL_DEFAULT, D3DPOOL_MANAGED, D3DPOOL_SYSTEMMEM, D3DPOOL_SCRATCH };
enum D3DRESOURCETYPE { D3DRTYPE_SURFACE = 1, D3DRTYPE_VOLUME, D3DRTYPE_TEXTURE, D3DRTYPE_VOLUMETEXTURE, D3DRTYPE_CUBETEXTURE,
                       D3DRTYPE_VERTEXBUFFER, D3DRTYPE_INDEXBUFFER };
enum D3DDEVTYPE { D3DDEVTYPE_HAL = 1, D3DDEVTYPE_REF = 2 };
enum D3DMULTISAMPLE_TYPE { D3DMULTISAMPLE_NONE = 0 };
enum D3DSWAPEFFECT { D3DSWAPEFFECT_DISCARD = 1, D3DSWAPEFFECT_FLIP, D3DSWAPEFFECT_COPY };
enum D3DCUBEMAP_FACES { D3DCUBEMAP_FACE_POSITIVE_X = 0 };
enum D3DSTATEBLOCKTYPE { D3DSBT_ALL = 1, D3DSBT_PIXELSTATE, D3DSBT_VERTEXSTATE };
enum D3DQUERYTYPE { D3DQUERYTYPE_VCACHE = 4, D3DQUERYTYPE_EVENT = 8, D3DQUERYTYPE_OCCLUSION = 9 };
enum D3DBACKBUFFER_TYPE { D3DBACKBUFFER_TYPE_MONO = 0 };

#define D3DUSAGE_RENDERTARGET 0x1
#define D3DUSAGE_DEPTHSTENCIL 0x2
#define D3DUSAGE_WRITEONLY 0x8
#define D3DUSAGE_SOFTWAREPROCESSING 0x10
#define D3DUSAGE_DYNAMIC 0x200
#define D3DUSAGE_AUTOGENMIPMAP 0x400
#define D3DUSAGE_QUERY_VERTEXTEXTURE 0x100000
#define D3DLOCK_READONLY 0x10
#define D3DLOCK_NOSYSLOCK 0x800
#define D3DLOCK_NOOVERWRITE 0x1000
#define D3DLOCK_DISCARD 0x2000
#define D3DCLEAR_TARGET 1
#define D3DCLEAR_ZBUFFER 2
#define D3DCLEAR_STENCIL 4
#define D3DISSUE_END 1
#define D3DISSUE_BEGIN 2
#define D3DGETDATA_FLUSH 1
#define D3DSGR_NO_CALIBRATION 0
#define D3DSGR_CALIBRATE 1
#define D3DCREATE_PUREDEVICE 0x10
#define D3DCREATE_SOFTWARE_VERTEXPROCESSING 0x20
#define D3DCREATE_HARDWARE_VERTEXPROCESSING 0x40
#define D3DCREATE_MIXED_VERTEXPROCESSING 0x80
#define D3DCREATE_MULTITHREADED 0x4
#define D3DPRESENT_RATE_DEFAULT 0
#define D3DPRESENT_INTERVAL_DEFAULT 0
#define D3DPRESENT_INTERVAL_ONE 1
#define D3DPRESENT_INTERVAL_IMMEDIATE 0x80000000
#define D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL 2
#define D3DENUM_NO_WHQL_LEVEL 2

enum D3DPRIMITIVETYPE { D3DPT_POINTLIST = 1, D3DPT_LINELIST, D3DPT_LINESTRIP, D3DPT_TRIANGLELIST, D3DPT_TRIANGLESTRIP, D3DPT_TRIANGLEFAN };
enum D3DTRANSFORMSTATETYPE { D3DTS_VIEW = 2, D3DTS_PROJECTION = 3, D3DTS_TEXTURE0 = 16, D3DTS_WORLD = 256 };
enum D3DRENDERSTATETYPE {
    D3DRS_ZENABLE = 7, D3DRS_FILLMODE = 8, D3DRS_SHADEMODE = 9, D3DRS_ZWRITEENABLE = 14, D3DRS_ALPHATESTENABLE = 15,
    D3DRS_LASTPIXEL = 16, D3DRS_SRCBLEND = 19, D3DRS_DESTBLEND = 20, D3DRS_CULLMODE = 22, D3DRS_ZFUNC = 23, D3DRS_ALPHAREF = 24,
    D3DRS_ALPHAFUNC = 25, D3DRS_DITHERENABLE = 26, D3DRS_ALPHABLENDENABLE = 27, D3DRS_FOGENABLE = 28, D3DRS_SPECULARENABLE = 29,
    D3DRS_FOGCOLOR = 34, D3DRS_FOGTABLEMODE = 35, D3DRS_FOGSTART = 36, D3DRS_FOGEND = 37, D3DRS_FOGDENSITY = 38,
    D3DRS_RANGEFOGENABLE = 48, D3DRS_STENCILENABLE = 52, D3DRS_STENCILFAIL = 53, D3DRS_STENCILZFAIL = 54, D3DRS_STENCILPASS = 55,
    D3DRS_STENCILFUNC = 56, D3DRS_STENCILREF = 57, D3DRS_STENCILMASK = 58, D3DRS_STENCILWRITEMASK = 59, D3DRS_TEXTUREFACTOR = 60,
    D3DRS_WRAP0 = 128, D3DRS_CLIPPING = 136, D3DRS_LIGHTING = 137, D3DRS_AMBIENT = 139, D3DRS_FOGVERTEXMODE = 140,
    D3DRS_COLORVERTEX = 141, D3DRS_LOCALVIEWER = 142, D3DRS_NORMALIZENORMALS = 143, D3DRS_DIFFUSEMATERIALSOURCE = 145,
    D3DRS_SPECULARMATERIALSOURCE = 146, D3DRS_AMBIENTMATERIALSOURCE = 147, D3DRS_EMISSIVEMATERIALSOURCE = 148,
    D3DRS_CLIPPLANEENABLE = 152, D3DRS_POINTSIZE = 154, D3DRS_MULTISAMPLEANTIALIAS = 161, D3DRS_COLORWRITEENABLE = 168,
    D3DRS_BLENDOP = 171, D3DRS_SCISSORTESTENABLE = 174, D3DRS_SLOPESCALEDEPTHBIAS = 175, D3DRS_COLORWRITEENABLE1 = 190,
    D3DRS_COLORWRITEENABLE2 = 191, D3DRS_COLORWRITEENABLE3 = 192, D3DRS_DEPTHBIAS = 195
};
enum D3DZBUFFERTYPE { D3DZB_FALSE, D3DZB_TRUE, D3DZB_USEW };
enum D3DFILLMODE { D3DFILL_POINT = 1, D3DFILL_WIREFRAME, D3DFILL_SOLID };
enum D3DSHADEMODE { D3DSHADE_FLAT = 1, D3DSHADE_GOURAUD };
enum D3DBLEND { D3DBLEND_ZERO = 1, D3DBLEND_ONE, D3DBLEND_SRCCOLOR, D3DBLEND_INVSRCCOLOR, D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA,
                D3DBLEND_DESTALPHA, D3DBLEND_INVDESTALPHA, D3DBLEND_DESTCOLOR, D3DBLEND_INVDESTCOLOR, D3DBLEND_SRCALPHASAT };
enum D3DCULL { D3DCULL_NONE = 1, D3DCULL_CW, D3DCULL_CCW };
enum D3DCMPFUNC { D3DCMP_NEVER = 1, D3DCMP_LESS, D3DCMP_EQUAL, D3DCMP_LESSEQUAL, D3DCMP_GREATER, D3DCMP_NOTEQUAL, D3DCMP_GREATEREQUAL,
                  D3DCMP_ALWAYS };
enum D3DSTENCILOP { D3DSTENCILOP_KEEP = 1, D3DSTENCILOP_ZERO, D3DSTENCILOP_REPLACE, D3DSTENCILOP_INCRSAT, D3DSTENCILOP_DECRSAT,
                    D3DSTENCILOP_INVERT, D3DSTENCILOP_INCR, D3DSTENCILOP_DECR };
enum D3DFOGMODE { D3DFOG_NONE, D3DFOG_EXP, D3DFOG_EXP2, D3DFOG_LINEAR };
enum D3DMATERIALCOLORSOURCE { D3DMCS_MATERIAL, D3DMCS_COLOR1, D3DMCS_COLOR2 };
#define D3DCOLORWRITEENABLE_RED 1
#define D3DCOLORWRITEENABLE_GREEN 2
#define D3DCOLORWRITEENABLE_BLUE 4
#define D3DCOLORWRITEENABLE_ALPHA 8
enum D3DTEXTURESTAGESTATETYPE {
    D3DTSS_COLOROP = 1, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1, D3DTSS_ALPHAARG2,
    D3DTSS_TEXCOORDINDEX = 11, D3DTSS_TEXTURETRANSFORMFLAGS = 24, D3DTSS_COLORARG0 = 26, D3DTSS_ALPHAARG0, D3DTSS_RESULTARG
};
#define D3DTSS_TCI_PASSTHRU 0x00000
#define D3DTSS_TCI_CAMERASPACENORMAL 0x10000
#define D3DTSS_TCI_CAMERASPACEPOSITION 0x20000
#define D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR 0x30000
enum D3DTEXTUREOP {
    D3DTOP_DISABLE = 1, D3DTOP_SELECTARG1, D3DTOP_SELECTARG2, D3DTOP_MODULATE, D3DTOP_MODULATE2X, D3DTOP_MODULATE4X, D3DTOP_ADD,
    D3DTOP_ADDSIGNED, D3DTOP_ADDSIGNED2X, D3DTOP_SUBTRACT, D3DTOP_ADDSMOOTH, D3DTOP_BLENDDIFFUSEALPHA, D3DTOP_BLENDTEXTUREALPHA,
    D3DTOP_DOTPRODUCT3 = 24, D3DTOP_MULTIPLYADD, D3DTOP_LERP
};
#define D3DTA_DIFFUSE 0
#define D3DTA_CURRENT 1
#define D3DTA_TEXTURE 2
#define D3DTA_TFACTOR 3
#define D3DTA_SPECULAR 4
#define D3DTA_TEMP 5
#define D3DTA_COMPLEMENT 0x10
#define D3DTA_ALPHAREPLICATE 0x20
enum D3DTEXTURETRANSFORMFLAGS { D3DTTFF_DISABLE, D3DTTFF_COUNT1, D3DTTFF_COUNT2, D3DTTFF_COUNT3, D3DTTFF_COUNT4, D3DTTFF_PROJECTED = 256 };
enum D3DSAMPLERSTATETYPE {
    D3DSAMP_ADDRESSU = 1, D3DSAMP_ADDRESSV, D3DSAMP_ADDRESSW, D3DSAMP_BORDERCOLOR, D3DSAMP_MAGFILTER, D3DSAMP_MINFILTER, D3DSAMP_MIPFILTER,
    D3DSAMP_MIPMAPLODBIAS, D3DSAMP_MAXMIPLEVEL, D3DSAMP_MAXANISOTROPY, D3DSAMP_SRGBTEXTURE
};
enum D3DTEXTUREFILTERTYPE { D3DTEXF_NONE, D3DTEXF_POINT, D3DTEXF_LINEAR, D3DTEXF_ANISOTROPIC };
enum D3DTEXTUREADDRESS { D3DTADDRESS_WRAP = 1, D3DTADDRESS_MIRROR, D3DTADDRESS_CLAMP, D3DTADDRESS_BORDER };
#define D3DVERTEXTEXTURESAMPLER0 257

#define D3DFVF_POSITION_MASK 0x400e
#define D3DFVF_XYZ 0x002
#define D3DFVF_XYZRHW 0x004
#define D3DFVF_XYZB1 0x006
#define D3DFVF_XYZB2 0x008
#define D3DFVF_XYZB3 0x00a
#define D3DFVF_XYZB4 0x00c
#define D3DFVF_XYZB5 0x00e
#define D3DFVF_NORMAL 0x010
#define D3DFVF_PSIZE 0x020
#define D3DFVF_DIFFUSE 0x040
#define D3DFVF_SPECULAR 0x080
#define D3DFVF_TEXCOUNT_MASK 0xf00
#define D3DFVF_TEXCOUNT_SHIFT 8
#define D3DFVF_TEX0 0x000
#define D3DFVF_TEX1 0x100
#define D3DFVF_TEX2 0x200
#define D3DFVF_TEX3 0x300
#define D3DFVF_TEX4 0x400
#define D3DFVF_TEXCOORDSIZE1(n) (3 << ((n) * 2 + 16))
#define D3DFVF_TEXCOORDSIZE2(n) 0
#define D3DFVF_TEXCOORDSIZE3(n) (1 << ((n) * 2 + 16))
#define D3DFVF_TEXCOORDSIZE4(n) (2 << ((n) * 2 + 16))

enum D3DDECLTYPE { D3DDECLTYPE_FLOAT1, D3DDECLTYPE_FLOAT2, D3DDECLTYPE_FLOAT3, D3DDECLTYPE_FLOAT4, D3DDECLTYPE_D3DCOLOR, D3DDECLTYPE_UBYTE4,
                   D3DDECLTYPE_SHORT2, D3DDECLTYPE_SHORT4, D3DDECLTYPE_UBYTE4N, D3DDECLTYPE_SHORT2N, D3DDECLTYPE_SHORT4N, D3DDECLTYPE_USHORT2N,
                   D3DDECLTYPE_USHORT4N, D3DDECLTYPE_UDEC3, D3DDECLTYPE_DEC3N, D3DDECLTYPE_FLOAT16_2, D3DDECLTYPE_FLOAT16_4, D3DDECLTYPE_UNUSED };
enum D3DDECLMETHOD { D3DDECLMETHOD_DEFAULT };
enum D3DDECLUSAGE { D3DDECLUSAGE_POSITION, D3DDECLUSAGE_BLENDWEIGHT, D3DDECLUSAGE_BLENDINDICES, D3DDECLUSAGE_NORMAL, D3DDECLUSAGE_PSIZE,
                    D3DDECLUSAGE_TEXCOORD, D3DDECLUSAGE_TANGENT, D3DDECLUSAGE_BINORMAL, D3DDECLUSAGE_TESSFACTOR, D3DDECLUSAGE_POSITIONT,
                    D3DDECLUSAGE_COLOR };
struct D3DVERTEXELEMENT9 { WORD Stream, Offset; BYTE Type, Method, Usage, UsageIndex; };
typedef D3DVERTEXELEMENT9* LPD3DVERTEXELEMENT9;
#define D3DDECL_END() {0xff, 0, D3DDECLTYPE_UNUSED, 0, 0, 0}
#define MAXD3DDECLLENGTH 64
#define MAX_FVF_DECL_SIZE (MAXD3DDECLLENGTH + 1)

struct D3DVECTOR { float x, y, z; };
struct D3DMATRIX { union { struct { float _11, _12, _13, _14, _21, _22, _23, _24, _31, _32, _33, _34, _41, _42, _43, _44; }; float m[4][4]; }; };
struct D3DCOLORVALUE { float r, g, b, a; };
struct D3DMATERIAL9 { D3DCOLORVALUE Diffuse, Ambient, Specular, Emissive; float Power; };
enum D3DLIGHTTYPE { D3DLIGHT_POINT = 1, D3DLIGHT_SPOT, D3DLIGHT_DIRECTIONAL };
struct D3DLIGHT9 { D3DLIGHTTYPE Type; D3DCOLORVALUE Diffuse, Specular, Ambient; D3DVECTOR Position, Direction;
                   float Range, Falloff, Attenuation0, Attenuation1, Attenuation2, Theta, Phi; };
struct D3DRECT { LONG x1, y1, x2, y2; };
struct D3DVIEWPORT9 { DWORD X, Y, Width, Height; float MinZ, MaxZ; };
struct D3DGAMMARAMP { WORD red[256], green[256], blue[256]; };
struct D3DLOCKED_RECT { INT Pitch; void* pBits; };
struct D3DSURFACE_DESC { D3DFORMAT Format; D3DRESOURCETYPE Type; DWORD Usage; D3DPOOL Pool; D3DMULTISAMPLE_TYPE MultiSampleType;
                         DWORD MultiSampleQuality; UINT Width, Height; };
struct D3DDISPLAYMODE { UINT Width, Height, RefreshRate; D3DFORMAT Format; };
struct D3DDEVINFO_VCACHE { DWORD Pattern, OptMethod, CacheSize, MagicNumber; };
struct D3DPRESENT_PARAMETERS { UINT BackBufferWidth, BackBufferHeight; D3DFORMAT BackBufferFormat; UINT BackBufferCount;
                               D3DMULTISAMPLE_TYPE MultiSampleType; DWORD MultiSampleQuality; D3DSWAPEFFECT SwapEffect; HWND hDeviceWindow;
                               BOOL Windowed, EnableAutoDepthStencil; D3DFORMAT AutoDepthStencilFormat; DWORD Flags;
                               UINT FullScreen_RefreshRateInHz, PresentationInterval; };
struct D3DADAPTER_IDENTIFIER9 { char Driver[512], Description[512], DeviceName[32]; LARGE_INTEGER DriverVersion;
                                DWORD VendorId, DeviceId, SubSysId, Revision; GUID DeviceIdentifier; DWORD WHQLLevel; };

#define D3DDEVCAPS_HWTRANSFORMANDLIGHT 0x10000
#define D3DDEVCAPS_PUREDEVICE 0x100000
#define D3DDEVCAPS_NPATCHES 0x1000000
#define D3DPMISCCAPS_MRTINDEPENDENTBITDEPTHS 0x40000
#define D3DPRASTERCAPS_FOGTABLE 0x100
#define D3DPRASTERCAPS_SCISSORTEST 0x1000000
#define D3DPTEXTURECAPS_POW2 0x2
#define D3DPTEXTURECAPS_NONPOW2CONDITIONAL 0x100
#define D3DPTEXTURECAPS_CUBEMAP 0x800
#define D3DSTENCILCAPS_INCRSAT 0x8
#define D3DSTENCILCAPS_DECRSAT 0x10
#define D3DSTENCILCAPS_INCR 0x40
#define D3DSTENCILCAPS_DECR 0x80
#define D3DVS_VERSION(major, minor) (0xfffe0000 | ((major) << 8) | (minor))
#define D3DPS_VERSION(major, minor) (0xffff0000 | ((major) << 8) | (minor))
struct D3DPSHADERCAPS2_0 { DWORD Caps; INT DynamicFlowControlDepth, NumTemps, StaticFlowControlDepth, NumInstructionSlots; };
struct D3DCAPS9 {
    DWORD DevCaps, PrimitiveMiscCaps, RasterCaps, TextureCaps, StencilCaps, MaxTextureWidth, MaxTextureHeight, MaxAnisotropy,
        MaxSimultaneousTextures, MaxTextureBlendStages, MaxStreams, MaxStreamStride, VertexShaderVersion, MaxVertexShaderConst,
        PixelShaderVersion, NumSimultaneousRTs, MaxVertexIndex, MaxPrimitiveCount, PresentationIntervals, Caps2, MaxUserClipPlanes;
    D3DPSHADERCAPS2_0 PS20Caps;
};

struct IUnknown;
void xr_d3d_delete(IUnknown* o);  // d3d9_gl.cpp: once the drawing thread has done all that came before
struct IUnknown {
    IUnknown() : references(1) {}
    virtual ~IUnknown() {}
    virtual bool drawn_with() { return false; }  // the drawing may still need it
    ULONG AddRef() { return __atomic_add_fetch(&references, 1, __ATOMIC_RELAXED); }
    ULONG Release() {
        const ULONG left = __atomic_sub_fetch(&references, 1, __ATOMIC_ACQ_REL);
        if (!left) {
            if (drawn_with()) xr_d3d_delete(this);
            else delete this;
        }
        return left;
    }
    LONG references;
};
struct IDirect3DDevice9;
struct IDirect3DTexture9;
struct IDirect3DResource9 : IUnknown {
    bool drawn_with() { return true; }
    virtual D3DRESOURCETYPE GetType() = 0;
    DWORD SetPriority(DWORD) { return 0; }
    void PreLoad() {}
};
struct IDirect3DSurface9 : IDirect3DResource9 {
    D3DSURFACE_DESC desc;
    BYTE* bits;
    INT pitch;
    bool owner;  // of bits
    IDirect3DTexture9* texture;  // that this is a level of
    UINT level;
    unsigned gl_depth;  // renderbuffer, for depth surfaces used with textures
    IDirect3DSurface9(const D3DSURFACE_DESC& d, BYTE* texture_bits = 0);
    ~IDirect3DSurface9();
    D3DRESOURCETYPE GetType() { return D3DRTYPE_SURFACE; }
    HRESULT GetDesc(D3DSURFACE_DESC* out) { *out = desc; return S_OK; }
    HRESULT LockRect(D3DLOCKED_RECT* out, const RECT* rect, DWORD flags);
    HRESULT UnlockRect();
    void need_bits();
};
struct IDirect3DBaseTexture9 : IDirect3DResource9 {
    DWORD levels;
    unsigned gl_name, gl_frame;  // the texture, and the framebuffer that draws into it
    DWORD sampler[8];            // D3DSAMP_ values last given to GL
    int stream;                  // its number in xr_stream.cpp, -1: none
    int gl_top;                  // the smallest level vitaGL has room for; -1: no room for any but the first
    bool pixels;                 // drawn without smoothing, whatever the shader asks for
    IDirect3DBaseTexture9() : gl_name(0), gl_frame(0), stream(-1), gl_top(0), pixels(false) { memset(sampler, 0xff, sizeof sampler); }
    ~IDirect3DBaseTexture9();
    DWORD GetLevelCount() { return levels; }
    DWORD SetLOD(DWORD) { return 0; }
    DWORD GetLOD() { return 0; }
    HRESULT GetLevelDesc(UINT level, D3DSURFACE_DESC* out);
};
struct IDirect3DTexture9 : IDirect3DBaseTexture9 {
    IDirect3DSurface9* surfaces[13];
    IDirect3DTexture9(UINT w, UINT h, UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool);
    void show(const void* pixels);  // RGBA. On the console the GPU reads them where they are, until the next call; 0: no longer
    ~IDirect3DTexture9();
    D3DRESOURCETYPE GetType() { return D3DRTYPE_TEXTURE; }
    HRESULT GetSurfaceLevel(UINT level, IDirect3DSurface9** out);
    HRESULT LockRect(UINT level, D3DLOCKED_RECT* out, const RECT* rect, DWORD flags) { return surfaces[level]->LockRect(out, rect, flags); }
    HRESULT UnlockRect(UINT level) { return surfaces[level]->UnlockRect(); }
    HRESULT AddDirtyRect(const RECT*) { return S_OK; }
};
struct IDirect3DCubeTexture9 : IDirect3DBaseTexture9 {
    D3DSURFACE_DESC desc;
    IDirect3DCubeTexture9(UINT edge, UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool);
    D3DRESOURCETYPE GetType() { return D3DRTYPE_CUBETEXTURE; }
    HRESULT GetCubeMapSurface(D3DCUBEMAP_FACES, UINT, IDirect3DSurface9** out);
};
typedef IDirect3DTexture9* LPDIRECT3DTEXTURE9;
typedef IDirect3DSurface9* LPDIRECT3DSURFACE9;
typedef IDirect3DBaseTexture9* LPDIRECT3DBASETEXTURE9;

struct D3DVERTEXBUFFER_DESC { D3DFORMAT Format; D3DRESOURCETYPE Type; DWORD Usage; D3DPOOL Pool; UINT Size; DWORD FVF; };
struct D3DINDEXBUFFER_DESC { D3DFORMAT Format; D3DRESOURCETYPE Type; DWORD Usage; D3DPOOL Pool; UINT Size; };
struct xr_d3d_buffer : IDirect3DResource9 {  // vertices or indices
    BYTE* data;
    UINT size;
    DWORD usage;
    unsigned target, gl_name;
    UINT lock_at, lock_size;
#ifdef __vita__
    BYTE* copies[3];       // dynamic ones: the GPU may still read what is being replaced
    unsigned names[3], current, left_in[3];  // the frame each was last written in
#endif
    xr_d3d_buffer(UINT bytes, DWORD use, bool indices);
    ~xr_d3d_buffer();
    HRESULT Lock(UINT offset, UINT bytes, void** out, DWORD flags);
    HRESULT Unlock();
};
struct IDirect3DVertexBuffer9 : xr_d3d_buffer {
    IDirect3DVertexBuffer9(UINT bytes, DWORD use) : xr_d3d_buffer(bytes, use, false) {}
    D3DRESOURCETYPE GetType() { return D3DRTYPE_VERTEXBUFFER; }
    HRESULT GetDesc(D3DVERTEXBUFFER_DESC* out);
};
struct IDirect3DIndexBuffer9 : xr_d3d_buffer {
    IDirect3DIndexBuffer9(UINT bytes, DWORD use) : xr_d3d_buffer(bytes, use, true) {}
    D3DRESOURCETYPE GetType() { return D3DRTYPE_INDEXBUFFER; }
    HRESULT GetDesc(D3DINDEXBUFFER_DESC* out);
};
struct IDirect3DVertexDeclaration9 : IUnknown {
    bool drawn_with() { return true; }
    D3DVERTEXELEMENT9 elements[MAX_FVF_DECL_SIZE];
    UINT count;  // with the end marker
    bool transformed;  // positions are in pixels
    unsigned long long key;
    HRESULT GetDeclaration(D3DVERTEXELEMENT9* out, UINT* n);
};
struct xr_d3d_shader;  // a translated one, see d3d9_gl.cpp
struct IDirect3DVertexShader9 : IUnknown { bool drawn_with() { return true; } xr_d3d_shader* code; ~IDirect3DVertexShader9(); HRESULT GetFunction(void* out, UINT* size); };
struct IDirect3DPixelShader9 : IUnknown { bool drawn_with() { return true; } xr_d3d_shader* code; ~IDirect3DPixelShader9(); HRESULT GetFunction(void* out, UINT* size); };
struct xr_d3d_states;  // every render, stage and sampler state
struct IDirect3DStateBlock9 : IUnknown {
    struct entry { WORD kind, index; DWORD state, value; };  // kind 0: render, 1: texture stage, 2: sampler
    IDirect3DDevice9* device;
    entry* entries;
    UINT count;
    IDirect3DStateBlock9(IDirect3DDevice9* d) : device(d), entries(0), count(0) {}
    ~IDirect3DStateBlock9() { free(entries); }
    void add(WORD kind, DWORD index, DWORD state, DWORD value);
    HRESULT Capture() { return S_OK; }
    HRESULT Apply();
};
struct IDirect3DQuery9 : IUnknown {
    D3DQUERYTYPE type;
    HRESULT Issue(DWORD) { return S_OK; }
    HRESULT GetData(void* out, DWORD size, DWORD flags);
};

struct IDirect3DDevice9 : IUnknown {
    bool drawn_with() { return true; }
    D3DPRESENT_PARAMETERS present;
    IDirect3DSurface9 *target, *depth;
    D3DVIEWPORT9 viewport;
    DWORD draws, primitives;  // since the last Present
    xr_d3d_states *states, *asked;  // the drawing's, which follow when the thread gets there; and what the game has set
    IDirect3DStateBlock9* recording;

    explicit IDirect3DDevice9(const D3DPRESENT_PARAMETERS& p);
    ~IDirect3DDevice9();

    HRESULT TestCooperativeLevel() { return S_OK; }
    UINT GetAvailableTextureMem() { return 64 << 20; }
    HRESULT EvictManagedResources() { return S_OK; }
    HRESULT GetDeviceCaps(D3DCAPS9* out);
    HRESULT GetDisplayMode(UINT, D3DDISPLAYMODE* out);
    HRESULT Reset(D3DPRESENT_PARAMETERS* p) { present = *p; return S_OK; }
    HRESULT Present(const RECT*, const RECT*, HWND, const void*);
    void SetGammaRamp(UINT, DWORD, const D3DGAMMARAMP*) {}
    HRESULT SetDialogBoxMode(BOOL) { return S_OK; }

    HRESULT CreateTexture(UINT w, UINT h, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9** out, HANDLE*);
    HRESULT CreateCubeTexture(UINT edge, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DCubeTexture9** out, HANDLE*);
    HRESULT CreateVertexBuffer(UINT size, DWORD usage, DWORD fvf, D3DPOOL pool, IDirect3DVertexBuffer9** out, HANDLE*);
    HRESULT CreateIndexBuffer(UINT size, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DIndexBuffer9** out, HANDLE*);
    HRESULT CreateDepthStencilSurface(UINT w, UINT h, D3DFORMAT format, D3DMULTISAMPLE_TYPE, DWORD, BOOL, IDirect3DSurface9** out, HANDLE*);
    HRESULT CreateOffscreenPlainSurface(UINT w, UINT h, D3DFORMAT format, D3DPOOL pool, IDirect3DSurface9** out, HANDLE*);
    HRESULT CreateStateBlock(D3DSTATEBLOCKTYPE, IDirect3DStateBlock9** out) { *out = new IDirect3DStateBlock9(this); return S_OK; }
    HRESULT BeginStateBlock() { recording = new IDirect3DStateBlock9(this); return S_OK; }
    HRESULT EndStateBlock(IDirect3DStateBlock9** out) { *out = recording; recording = 0; return S_OK; }
    HRESULT CreateQuery(D3DQUERYTYPE type, IDirect3DQuery9** out);
    HRESULT CreateVertexDeclaration(const D3DVERTEXELEMENT9* elements, IDirect3DVertexDeclaration9** out);
    HRESULT CreateVertexShader(const DWORD* code, IDirect3DVertexShader9** out) ;
    HRESULT CreatePixelShader(const DWORD* code, IDirect3DPixelShader9** out) ;

    HRESULT GetRenderTarget(DWORD, IDirect3DSurface9** out);
    HRESULT SetRenderTarget(DWORD index, IDirect3DSurface9* surface);
    HRESULT GetDepthStencilSurface(IDirect3DSurface9** out);
    HRESULT SetDepthStencilSurface(IDirect3DSurface9*);
    HRESULT GetFrontBufferData(UINT, IDirect3DSurface9*) { return E_FAIL; }
    HRESULT GetRenderTargetData(IDirect3DSurface9*, IDirect3DSurface9*) { return E_FAIL; }
    HRESULT StretchRect(IDirect3DSurface9*, const RECT*, IDirect3DSurface9*, const RECT*, D3DTEXTUREFILTERTYPE) { return S_OK; }

    HRESULT BeginScene() { return S_OK; }
    HRESULT EndScene() { return S_OK; }
    HRESULT Clear(DWORD, const D3DRECT*, DWORD flags, D3DCOLOR color, float z, DWORD stencil);
    HRESULT SetTransform(D3DTRANSFORMSTATETYPE, const D3DMATRIX*);
    HRESULT SetViewport(const D3DVIEWPORT9* v);
    HRESULT GetViewport(D3DVIEWPORT9* v) { *v = viewport; return S_OK; }
    HRESULT SetScissorRect(const RECT*);
    HRESULT SetMaterial(const D3DMATERIAL9*) { return S_OK; }
    HRESULT SetLight(DWORD, const D3DLIGHT9*) { return S_OK; }
    HRESULT LightEnable(DWORD, BOOL) { return S_OK; }
    HRESULT SetClipPlane(DWORD, const float*) { return S_OK; }
    HRESULT SetRenderState(D3DRENDERSTATETYPE, DWORD);
    HRESULT GetRenderState(D3DRENDERSTATETYPE, DWORD* out);
    HRESULT SetTexture(DWORD, IDirect3DBaseTexture9*);
    HRESULT SetTextureStageState(DWORD, D3DTEXTURESTAGESTATETYPE, DWORD);
    HRESULT SetSamplerState(DWORD, D3DSAMPLERSTATETYPE, DWORD);
    HRESULT ValidateDevice(DWORD* passes) { *passes = 1; return S_OK; }

    HRESULT SetFVF(DWORD);
    HRESULT SetVertexDeclaration(IDirect3DVertexDeclaration9*);
    HRESULT SetVertexShader(IDirect3DVertexShader9*);
    HRESULT SetPixelShader(IDirect3DPixelShader9*);
    HRESULT SetVertexShaderConstantF(UINT, const float*, UINT);
    HRESULT SetPixelShaderConstantF(UINT, const float*, UINT);
    HRESULT SetStreamSource(UINT, IDirect3DVertexBuffer9*, UINT offset, UINT stride);
    HRESULT SetIndices(IDirect3DIndexBuffer9*);
    HRESULT DrawPrimitive(D3DPRIMITIVETYPE, UINT start, UINT count);
    HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE, INT base, UINT min, UINT vertices, UINT start, UINT count);
    HRESULT DrawPrimitiveUP(D3DPRIMITIVETYPE, UINT count, const void*, UINT);
    // Vertices that are not there yet: whoever draws asks for them when it comes to this draw. give returns how many primitives start at *vertices, and is
    // asked again until it returns 0.
    HRESULT DrawPrimitiveLate(D3DPRIMITIVETYPE, UINT stride, UINT (*give)(void* arg, const void** vertices), void* arg);
    HRESULT DrawIndexedPrimitiveUP(D3DPRIMITIVETYPE, UINT, UINT, UINT count, const void*, D3DFORMAT, const void*, UINT);
    HRESULT count_draw(UINT n) { ++draws; primitives += n; return S_OK; }
};
typedef IDirect3DDevice9* LPDIRECT3DDEVICE9;

struct IDirect3D9 : IUnknown {
    UINT GetAdapterCount() { return 1; }
    UINT GetAdapterModeCount(UINT, D3DFORMAT) { return 1; }
    HRESULT EnumAdapterModes(UINT, D3DFORMAT, UINT, D3DDISPLAYMODE* out);
    HRESULT GetAdapterDisplayMode(UINT, D3DDISPLAYMODE* out);
    HRESULT GetAdapterIdentifier(UINT, DWORD, D3DADAPTER_IDENTIFIER9* out);
    HRESULT GetDeviceCaps(UINT, D3DDEVTYPE, D3DCAPS9* out);
    HRESULT CheckDeviceType(UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT, BOOL) { return S_OK; }
    HRESULT CheckDeviceFormat(UINT, D3DDEVTYPE, D3DFORMAT, DWORD usage, D3DRESOURCETYPE, D3DFORMAT format);
    HRESULT CheckDepthStencilMatch(UINT, D3DDEVTYPE, D3DFORMAT, D3DFORMAT, D3DFORMAT) { return S_OK; }
    HRESULT CreateDevice(UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9** out);
};
IDirect3D9* Direct3DCreate9(UINT);
