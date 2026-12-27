// The GL the Direct3D layer draws with, and what each platform provides for it.
#pragma once
#ifdef __vita__
#include <vitaGL.h>
#else
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#endif
#include "d3d9.h"

extern bool xr_gl_on;              // false: no context, nothing is drawn
extern unsigned xr_gl_screen;      // framebuffer that stands for the back buffer
bool xr_gl_start(int width, int height);  // app side: makes the context and sets the two above
void xr_gl_present();              // app side: shows the frame

void xr_gl_upload(IDirect3DBaseTexture9* t, GLenum face, UINT level, D3DFORMAT format, UINT w, UINT h, const void* data);
void xr_gl_delete_depth(IDirect3DSurface9* s);
