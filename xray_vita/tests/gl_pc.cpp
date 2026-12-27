// A GL context without a window for the PC test, and pictures of what was drawn. Used when XR_GL is set.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

#include "../platform/include/gl_port.h"
#include "../platform/include/xr_draw_core.h"

static int width, height;
static std::string wanted;
extern bool xr_gl_log;
extern unsigned xr_gl_texture_bytes, xr_gl_buffer_bytes;

// With XR_GL=2 the draws of the picture are logged.
void shoot(const char* path) {
    xr_draw_drain();  // so that it is a picture of the frame that begins now
    wanted = path;
    xr_gl_log = atoi(getenv("XR_GL") ? getenv("XR_GL") : "0") > 1;
}

static EGLDisplay display;
static EGLContext context;
void xr_gl_hand(bool take) { if (context) eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, take ? context : EGL_NO_CONTEXT); }
bool xr_gl_start(int w, int h) {
    if (!getenv("XR_GL")) return false;
    width = w;
    height = h;
    const EGLDisplay d = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    EGLConfig config = nullptr;
    EGLint n = 0;
    const EGLint want[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
    if (!eglInitialize(d, nullptr, nullptr) || !eglBindAPI(EGL_OPENGL_API)) { puts("no EGL"); return false; }
    eglChooseConfig(d, want, &config, 1, &n);
    const EGLContext c = eglCreateContext(d, n ? config : nullptr, EGL_NO_CONTEXT, nullptr);
    if (!c || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { printf("no GL context, EGL error %x\n", eglGetError()); return false; }
    display = d, context = c;
    printf("GL: %s, %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    GLuint color, depth;
    glGenFramebuffers(1, &xr_gl_screen);
    glBindFramebuffer(GL_FRAMEBUFFER, xr_gl_screen);
    glGenRenderbuffers(1, &color);
    glBindRenderbuffer(GL_RENDERBUFFER, color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
    glGenRenderbuffers(1, &depth);
    glBindRenderbuffer(GL_RENDERBUFFER, depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

static void save(const std::string& path, int w, int h, const unsigned char* rgba, int channel, bool turn) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return;
    fprintf(f, "P6 %d %d 255\n", w, h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const unsigned char* p = rgba + ((turn ? h - 1 - y : y) * w + x) * 4;
            const unsigned char grey[3] = {p[channel], p[channel], p[channel]};
            fwrite(channel ? grey : p, 1, 3, f);
        }
    fclose(f);
}

extern bool xr_gl_count;
void xr_gl_costs();
extern unsigned xr_frame_rate;  // engine/xr_3da/x_ray.cpp
void xr_gl_present() {
    static int shown;  // XR_LOAD_SHOT=N: the Nth picture of the program, which is one of the loading screen
    if (getenv("XR_LOAD_SHOT") && ++shown == atoi(getenv("XR_LOAD_SHOT"))) wanted = "load.ppm";
    if (xr_frame_rate == 30) {  // as if the screen made the game wait
        static timespec last;
        timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        const long left = 33366667 - ((now.tv_sec - last.tv_sec) * 1000000000L + now.tv_nsec - last.tv_nsec);
        if (now.tv_sec - last.tv_sec < 2 && left > 0) usleep(left / 1000);
        clock_gettime(CLOCK_MONOTONIC, &last);
    }
    if (xr_gl_count) xr_gl_costs();
    if (wanted.empty()) return;
    if (const char* t = getenv("XR_TEXTURES"))  // "12,13": GL textures to save with the picture
        for (; *t; t += strcspn(t, ","), t += *t == ',') {
            GLint w = 0, h = 0;
            glBindTexture(GL_TEXTURE_2D, atoi(t));
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h);
            if (!w) continue;
            std::vector<unsigned char> q(w * h * 4);
            glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, q.data());
            save("t" + std::to_string(atoi(t)) + ".ppm", w, h, q.data(), 0, false);
            save("t" + std::to_string(atoi(t)) + "a.ppm", w, h, q.data(), 3, false);
        }
    std::vector<unsigned char> p(width * height * 4);
    glBindFramebuffer(GL_FRAMEBUFFER, xr_gl_screen);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, p.data());
    save(wanted, width, height, p.data(), 0, true);
    printf("picture: %s (textures %.1f MB, buffers %.1f MB so far)\n", wanted.c_str(), xr_gl_texture_bytes / 1048576., xr_gl_buffer_bytes / 1048576.);
    wanted.clear();
    xr_gl_log = false;
}

// For the overlay (r_overlay, engine/xr_3da/Stats.cpp). The PC shows its first four cores and the heap; it has no GPU reading.
#include <malloc.h>
bool xr_perf_cores(float use[4]) {
    static unsigned long long idle0[4], all0[4];
    static bool started;
    FILE* f = fopen("/proc/stat", "r");
    if (!f) return false;
    char line[256];
    int k = -1;
    unsigned long long idle[4] = {}, all[4] = {};
    while (fgets(line, sizeof line, f) && k < 3) {
        unsigned long long v[8] = {};
        int core;
        if (strncmp(line, "cpu", 3) || line[3] < '0' || line[3] > '9') continue;  // the first line is all cores together
        if (sscanf(line, "cpu%d %llu %llu %llu %llu %llu %llu %llu %llu", &core, v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7) < 5) continue;
        k = core;
        if (k > 3) break;
        idle[k] = v[3] + v[4];
        for (int i = 0; i < 8; i++) all[k] += v[i];
    }
    fclose(f);
    for (int i = 0; i < 4; i++) {
        const unsigned long long d = all[i] - all0[i];
        use[i] = started && d ? 100.f * float(d - (idle[i] - idle0[i])) / float(d) : 0;
        idle0[i] = idle[i], all0[i] = all[i];
    }
    const bool ok = started;
    started = true;
    return ok;
}
void xr_perf_memory(char* text, unsigned size) {
    const struct mallinfo2 heap = mallinfo2();
    snprintf(text, size, "RAM %.0f MB (heap in use)", heap.uordblks / 1048576.f);
}
