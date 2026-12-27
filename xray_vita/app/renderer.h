#pragma once
#include "scene.h"

struct FrameStats {
    u32 draws, state_changes, billboards;
    float cpu_ms;   // building and submitting the frame
    float wait_ms;  // waiting for the GPU or the display
};

class Renderer {
public:
    void init();  // vitaGL and its memory pools, shaders
    void upload(const Level& level);  // textures
    void draw(const Level& level, const View& view, const Environment& env, const DrawList& list, FrameStats& stats);
    void screenshot(LPCSTR file);  // .ppm of what was just drawn, before present()
    void present(FrameStats& stats);
    void limit_rate(bool on);  // at most 30 frames per second, or as many as it can
    void finish();

    static const u32 kWidth = 960, kHeight = 544;
};
