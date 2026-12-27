// Draws a view on the CPU, to check on a PC that the converted data, the loader and the
// matrices give the right picture.
#pragma once
#include "../app/scene.h"

struct Image {
    u32 width, height;
    xr_vector<u8> rgb;
};

void soft_render(const Level& level, const xr_vector<xr_vector<u8> >& textures, const View& view, const Environment& env,
                 const DrawList& list, Image& out);
