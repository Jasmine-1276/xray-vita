// The drawing on a core of its own: the game's thread writes the Direct3D calls down as orders in a ring, a second thread carries
// them out in the same order (d3d9_gl.cpp). See platform/src/xr_draw_core.cpp.
#pragma once
extern int xr_draw_core;       // the console's r_draw_core. 0: the game's thread draws, 1: a thread of its own, but each frame is finished
                               // before the next begins, 2: the game may be one frame ahead
extern bool xr_draw_queued;    // the drawing thread is in use now. Only the game's thread changes it, when no order is left
void xr_draw_core_allow(bool playing);  // once a frame, after Present: no such thread while loading and in the main menu
void xr_draw_core_stop();      // the game's thread draws from here on, until the next xr_draw_core_allow(true)

// Game's thread, only while xr_draw_queued:
unsigned char* xr_draw_add(unsigned bytes);  // room for an order, a multiple of 8 bytes and at most XR_DRAW_LARGEST
void xr_draw_go();             // the drawing thread may have what was added
unsigned xr_draw_place();      // after the last order
void xr_draw_wait(unsigned place, int why);  // until all before this place is done. why: 0 the frame, 1 a call, 2 other
bool xr_draw_passed(unsigned place);
void xr_draw_drain();          // until nothing is left. Any time
#ifdef __vita__
const unsigned XR_DRAW_LARGEST = 64 << 10;
#else
const unsigned XR_DRAW_LARGEST = 1 << 20;  // here vertices go with the orders
#endif

bool xr_draw_here();           // the caller may use GL itself: it is the drawing thread, or there is none
bool xr_draw_foreign();        // the caller is neither the game's thread nor the drawing thread
extern bool xr_draw_express;  // the game's thread sets it while it only makes new buffers and textures: xr_draw_call then goes before all orders
bool xr_draw_presenting();     // the drawing thread is handing a picture over
void xr_draw_call(void (*work)(void*), void* arg);  // on the drawing thread, after all orders; returns when it is done
template <class F> void xr_on_gl(F f) {
    if (xr_draw_here()) f();
    else xr_draw_call([](void* p) { (*(F*)p)(); }, &f);
}
void xr_draw_core_show(float frames);  // logs how busy it was

// From d3d9_gl.cpp
const unsigned char XR_DRAW_SKIP = 0, XR_DRAW_CALL = 1, XR_DRAW_FRAME = 2;  // the first byte of an order; the others are its own
unsigned xr_draw_run(const unsigned char* order);        // carries it out and returns its size
unsigned xr_draw_run_call(const unsigned char* order);
// From the app
void xr_gl_hand(bool take);    // this thread takes GL, or leaves it to another

// Work that draws by itself, on the drawing thread after the orders before it, while the game goes on. Without that thread: at once.
// Between begin() and end() it may use what is in xr_direct, and nothing else that draws.
void xr_d3d_work(void (*work)(void*), void* arg);
bool xr_d3d_watched();         // a test looks at each draw: such work is not for now
void xr_see_given(unsigned set);
struct IDirect3DVertexShader9; struct IDirect3DPixelShader9; struct IDirect3DStateBlock9; struct IDirect3DBaseTexture9;
struct IDirect3DVertexDeclaration9; struct IDirect3DVertexBuffer9; struct IDirect3DIndexBuffer9;
namespace xr_direct {
void begin();
void end();
void vertex_shader(IDirect3DVertexShader9* s);
void pixel_shader(IDirect3DPixelShader9* s);
void states(const IDirect3DStateBlock9* b);
void texture(unsigned stage, IDirect3DBaseTexture9* t);
void vertex_constants(const float* v, unsigned n);  // from the first register on
void pixel_constants(const float* v, unsigned n);
void geometry(IDirect3DVertexDeclaration9* d, IDirect3DVertexBuffer9* v, unsigned stride, IDirect3DIndexBuffer9* i);
void triangles(int base, unsigned vertices, unsigned start, unsigned count);
void see_frame(unsigned set);
void see_begin(unsigned set, unsigned test);
void see_end();
}
