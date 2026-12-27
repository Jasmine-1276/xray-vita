// The part of D3DX the engine uses. See d3d9.h.
#pragma once
#include "d3d9.h"
#define D3DX_PI 3.141592654f
#define D3DX_DEFAULT ((UINT)-1)
#define D3DX_FILTER_NONE 1
#define D3DX_FILTER_POINT 2
#define D3DX_FILTER_LINEAR 3
#define D3DX_FILTER_TRIANGLE 4
#define D3DX_FILTER_BOX 5
#define D3DX_FILTER_DITHER 0x80000
#define D3DX_CHANNEL_RED 1
#define D3DX_CHANNEL_LUMINANCE 16
#define D3DX_NORMALMAP_COMPUTE_OCCLUSION 0x80000

struct D3DXVECTOR2 { float x, y; D3DXVECTOR2() {} D3DXVECTOR2(float a, float b) : x(a), y(b) {} };
struct D3DXVECTOR3 : D3DVECTOR { D3DXVECTOR3() {} D3DXVECTOR3(float a, float b, float c) { x = a; y = b; z = c; } };
struct D3DXPLANE { float a, b, c, d; D3DXPLANE() {} D3DXPLANE(float x, float y, float z, float w) : a(x), b(y), c(z), d(w) {} operator float*() { return &a; } operator const float*() const { return &a; } };
struct D3DXMATRIX : D3DMATRIX {};
struct D3DXCOLOR { float r, g, b, a; };
D3DXMATRIX* D3DXMatrixInverse(D3DXMATRIX* out, float* det, const D3DXMATRIX* in);
D3DXMATRIX* D3DXMatrixTranspose(D3DXMATRIX* out, const D3DXMATRIX* in);
D3DXMATRIX* D3DXMatrixOrthoOffCenterLH(D3DXMATRIX* out, float l, float r, float b, float t, float zn, float zf);
D3DXPLANE* D3DXPlaneNormalize(D3DXPLANE* out, const D3DXPLANE* in);
D3DXPLANE* D3DXPlaneTransform(D3DXPLANE* out, const D3DXPLANE* in, const D3DXMATRIX* m);

struct ID3DXBuffer : IUnknown {
    void* data;
    DWORD size;
    ID3DXBuffer(DWORD bytes);
    ~ID3DXBuffer();
    void* GetBufferPointer() { return data; }
    DWORD GetBufferSize() { return size; }
};
typedef ID3DXBuffer* LPD3DXBUFFER;

UINT D3DXGetFVFVertexSize(DWORD fvf);
UINT D3DXGetDeclVertexSize(const D3DVERTEXELEMENT9* decl, DWORD stream);
UINT D3DXGetDeclLength(const D3DVERTEXELEMENT9* decl);
HRESULT D3DXDeclaratorFromFVF(DWORD fvf, D3DVERTEXELEMENT9* out);

// Textures
enum D3DXIMAGE_FILEFORMAT { D3DXIFF_BMP, D3DXIFF_JPG, D3DXIFF_TGA, D3DXIFF_PNG, D3DXIFF_DDS };
struct D3DXIMAGE_INFO { UINT Width, Height, Depth, MipLevels; D3DFORMAT Format; D3DRESOURCETYPE ResourceType; D3DXIMAGE_FILEFORMAT ImageFileFormat; };
HRESULT D3DXGetImageInfoFromFileInMemory(const void* data, UINT size, D3DXIMAGE_INFO* out);
HRESULT D3DXCreateTexture(IDirect3DDevice9* device, UINT w, UINT h, UINT mips, DWORD usage, D3DFORMAT format, D3DPOOL pool, IDirect3DTexture9** out);
HRESULT D3DXCreateTextureFromFileInMemoryEx(IDirect3DDevice9* device, const void* data, UINT size, UINT w, UINT h, UINT mips, DWORD usage,
                                            D3DFORMAT format, D3DPOOL pool, DWORD filter, DWORD mip_filter, D3DCOLOR key, D3DXIMAGE_INFO* info,
                                            void* palette, IDirect3DTexture9** out);
HRESULT D3DXCreateCubeTextureFromFileInMemoryEx(IDirect3DDevice9* device, const void* data, UINT size, UINT edge, UINT mips, DWORD usage,
                                                D3DFORMAT format, D3DPOOL pool, DWORD filter, DWORD mip_filter, D3DCOLOR key, D3DXIMAGE_INFO* info,
                                                void* palette, IDirect3DCubeTexture9** out);
inline HRESULT D3DXLoadSurfaceFromSurface(IDirect3DSurface9*, const void*, const RECT*, IDirect3DSurface9*, const void*, const RECT*, DWORD, D3DCOLOR) { return S_OK; }
inline HRESULT D3DXSaveTextureToFile(const char*, D3DXIMAGE_FILEFORMAT, IDirect3DBaseTexture9*, const void*) { return E_FAIL; }
inline HRESULT D3DXSaveTextureToFileInMemory(ID3DXBuffer**, D3DXIMAGE_FILEFORMAT, IDirect3DBaseTexture9*, const void*) { return E_FAIL; }
inline HRESULT D3DXSaveSurfaceToFileInMemory(ID3DXBuffer**, D3DXIMAGE_FILEFORMAT, IDirect3DSurface9*, const void*, const RECT*) { return E_FAIL; }
inline HRESULT D3DXComputeNormalMap(IDirect3DTexture9*, IDirect3DTexture9*, const void*, DWORD, DWORD, float) { return E_FAIL; }

// Shaders
struct D3DXMACRO { LPCSTR Name, Definition; };
enum D3DXINCLUDE_TYPE { D3DXINC_LOCAL, D3DXINC_SYSTEM };
struct ID3DXInclude {
    virtual HRESULT Open(D3DXINCLUDE_TYPE type, LPCSTR name, LPCVOID parent, LPCVOID* data, UINT* size) = 0;
    virtual HRESULT Close(LPCVOID data) = 0;
};
typedef ID3DXInclude* LPD3DXINCLUDE;
struct ID3DXConstantTable : ID3DXBuffer { ID3DXConstantTable(DWORD n) : ID3DXBuffer(n) {} };
typedef ID3DXConstantTable* LPD3DXCONSTANTTABLE;
#define D3DXSHADER_DEBUG 1
#define D3DXSHADER_PACKMATRIX_ROWMAJOR 8
#define D3DXSHADER_PREFER_FLOW_CONTROL 0x400
#define D3DXSHADER_USE_LEGACY_D3DX9_31_DLL 0x10000
enum D3DXREGISTER_SET { D3DXRS_BOOL, D3DXRS_INT4, D3DXRS_FLOAT4, D3DXRS_SAMPLER };
enum D3DXPARAMETER_CLASS { D3DXPC_SCALAR, D3DXPC_VECTOR, D3DXPC_MATRIX_ROWS, D3DXPC_MATRIX_COLUMNS, D3DXPC_OBJECT, D3DXPC_STRUCT };
enum D3DXPARAMETER_TYPE { D3DXPT_VOID, D3DXPT_BOOL, D3DXPT_INT, D3DXPT_FLOAT, D3DXPT_STRING, D3DXPT_TEXTURE, D3DXPT_TEXTURE1D, D3DXPT_TEXTURE2D,
                          D3DXPT_TEXTURE3D, D3DXPT_TEXTURECUBE, D3DXPT_SAMPLER, D3DXPT_SAMPLER1D, D3DXPT_SAMPLER2D, D3DXPT_SAMPLER3D, D3DXPT_SAMPLERCUBE };
struct D3DXSHADER_CONSTANTTABLE { DWORD Size, Creator, Version, Constants, ConstantInfo, Flags, Target; };
typedef D3DXSHADER_CONSTANTTABLE* LPD3DXSHADER_CONSTANTTABLE;
struct D3DXSHADER_CONSTANTINFO { DWORD Name; WORD RegisterSet, RegisterIndex, RegisterCount, Reserved; DWORD TypeInfo, DefaultValue; };
struct D3DXSHADER_TYPEINFO { WORD Class, Type, Rows, Columns, Elements, StructMembers; DWORD StructMemberInfo; };
HRESULT D3DXCompileShader(LPCSTR source, UINT size, const D3DXMACRO* defines, ID3DXInclude* include, LPCSTR entry, LPCSTR profile, DWORD flags,
                          ID3DXBuffer** code, ID3DXBuffer** errors, ID3DXConstantTable** table);
HRESULT D3DXFindShaderComment(const DWORD* code, DWORD fourcc, LPCVOID* out, UINT* size);
inline HRESULT D3DXDisassembleShader(const DWORD*, BOOL, LPCSTR, ID3DXBuffer**) { return E_FAIL; }
