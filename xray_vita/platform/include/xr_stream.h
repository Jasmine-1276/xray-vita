// Texture streaming. World textures are loaded with 128 texels; a thread on the fourth core brings in their 256 and 512 texel versions
// (textures.bin, see xr_stream_file.h) for the surfaces that the last frame had on the screen, and takes them away again when their room is
// needed. A texture changes between two frames and only once all of its larger version has arrived. Without textures.bin nothing changes.
#pragma once
#include <stddef.h>
struct IDirect3DBaseTexture9;

extern int xr_stream_on;             // the console's r_stream. 0: textures loaded from now on stay as in the archives
extern bool xr_stream_look;          // the thread wants to know what this frame has on the screen
bool xr_stream_open(const char* file, unsigned pool_mb);  // before the first texture is loaded
void xr_stream_close();

// Textures (thread that loads them)
int xr_stream_find(const char* name, const void* dds, size_t bytes);  // "act\\act_face" -> its number, -1: not one for this
int xr_stream_number(const char* name);                               // the same without looking at the file or whether it is in use
void xr_stream_live(int number, IDirect3DBaseTexture9* t);            // loaded, 128 texels at most
void xr_stream_gone(IDirect3DBaseTexture9* t);                        // any thread
extern bool xr_stream_not_now;       // textures loaded meanwhile are not for this (animated ones)

// Surfaces. density: how much of a texture's side lies on a metre; textures and how often each is repeated beyond that.
// box (6 floats, world): part of the level, valid until xr_stream_level_end. 0: a model's part, radius in metres.
unsigned xr_stream_surface(const float* box, float radius, float density, const int* textures, const float* times, int count);
void xr_stream_level_end();

// Game's thread, for each surface it draws
void xr_stream_see_(unsigned surface, float distance_sqr);
inline void xr_stream_see(unsigned surface, float distance_sqr) { if (surface && xr_stream_look) xr_stream_see_(surface, distance_sqr); }
const float XR_STREAM_HUD = -1.f;    // as the distance: what the player holds
void xr_stream_frame(const float* camera, float pixels);  // all are told. pixels: of 1 m at 1 m

void xr_stream_switch();             // GL's thread, after each frame
void xr_stream_fit();                // GL's thread, while a level loads: a smaller pool if GL has little memory left
extern int xr_stream_most;           // the console's r_stream_pool, MB
void xr_stream_show(char* text, size_t size, bool news = false);  // for the log; news: nothing if nothing happened
void xr_stream_verify();  // for tests: compares the larger versions in use with the file
void xr_stream_list(void (*say)(unsigned gl_name, int have, int most));  // for tests
