// textures\intro\NAME.film: one of the game's films as H.264. Made by cordon_converter (films.cpp), played by engine/xr_3da/xr_film.cpp. The sound is apart, as in the original.
//   xr_film_head, then the size of each frame (count times 4 bytes), then the frames: an access unit each, in the order of showing. The first is a key frame.
#pragma once
#include <stdint.h>
// The most that is played. Up to 792 blocks of 16 x 16 the Vita's decoder keeps 3 MB while the game runs, above that 6: so there is a small and a large kind of archive, and
// its first film tells which it is
enum { XR_FILM_W = 576, XR_FILM_H = 352, XR_FILM_LARGE_W = 960, XR_FILM_LARGE_H = 544 };
struct xr_film_head {
    char mark[4];          // XFM1
    uint16_t w, h;         // multiples of 16
    uint16_t as_w, as_h;   // the size of the original's frames, which the menu files count in
    uint32_t rate, scale;  // frames a second: rate / scale
    uint32_t count;
    uint32_t largest;      // of the frames, in bytes
};
