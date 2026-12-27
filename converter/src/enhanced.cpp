// The weapon wheel and the PlayStation button symbols of S.T.A.L.K.E.R. Shadow of Chornobyl, Enhanced Edition, made small for
// the console. They come out of the player's own copy: neither the port nor this program holds them.
#include <algorithm>
#include <cmath>

#include "common.h"
#include "flashlight.h"

namespace {

struct Picture {
    u32 w, h;
    Bytes rgba;
    Picture(u32 w, u32 h) : w(w), h(h), rgba(size_t(w) * h * 4) {}
};

// Draws a part of one picture into a part of another, each new pixel the mean of those it covers, colours weighed by their alpha
void place(const Picture& from, double x0, double y0, double w0, double h0, Picture& to, u32 x1, u32 y1, u32 w1, u32 h1) {
    for (u32 y = 0; y < h1; ++y)
        for (u32 x = 0; x < w1; ++x) {
            const double l = x0 + w0 * x / w1, r = x0 + w0 * (x + 1) / w1, t = y0 + h0 * y / h1, b = y0 + h0 * (y + 1) / h1;
            double sum[3] = {}, alpha = 0, area = 0;
            for (u32 v = u32(t); v < b && v < from.h; ++v)
                for (u32 u = u32(l); u < r && u < from.w; ++u) {
                    const double part = (std::min(r, u + 1.) - std::max(l, double(u))) * (std::min(b, v + 1.) - std::max(t, double(v)));
                    const u8* p = &from.rgba[(size_t(v) * from.w + u) * 4];
                    for (int c = 0; c < 3; ++c) sum[c] += part * p[3] * p[c];
                    alpha += part * p[3], area += part;
                }
            u8* p = &to.rgba[(size_t(y1 + y) * to.w + x1 + x) * 4];
            for (int c = 0; c < 3; ++c) p[c] = alpha > 0 ? u8(sum[c] / alpha + .5) : 0;
            p[3] = area > 0 ? u8(alpha / area + .5) : 0;
        }
}

u16 to565(const double* c) {
    auto q = [](double v, int top) { return int(std::clamp(v / 255 * top + .5, 0., double(top))); };
    return u16(q(c[0], 31) << 11 | q(c[1], 63) << 5 | q(c[2], 31));
}
void from565(u16 c, int* p) {
    const int r = c >> 11, g = c >> 5 & 63, b = c & 31;
    p[0] = r << 3 | r >> 2, p[1] = g << 2 | g >> 4, p[2] = b << 3 | b >> 2;
}

// One block in DXT5: the ends of the colours lie on the line along which they differ most, seen pixels only
void encode(const u8 px[16][4], Bytes& out) {
    int lo = 255, hi = 0;
    for (int i = 0; i < 16; ++i) lo = std::min<int>(lo, px[i][3]), hi = std::max<int>(hi, px[i][3]);
    put(out, u8(hi)), put(out, u8(lo));
    u64 bits = 0;
    for (int i = 0; i < 16 && hi > lo; ++i) {
        int best = 0, off = 1 << 30;
        for (int k = 0; k < 8; ++k) {
            const int v = k == 0 ? hi : k == 1 ? lo : ((8 - k) * hi + (k - 1) * lo) / 7;
            if (std::abs(v - px[i][3]) < off) off = std::abs(v - px[i][3]), best = k;
        }
        bits |= u64(best) << i * 3;
    }
    for (int i = 0; i < 6; ++i) put(out, u8(bits >> i * 8));

    double mean[3] = {}, all = 0;
    for (int i = 0; i < 16; ++i) {
        const double w = px[i][3] + .01;
        for (int c = 0; c < 3; ++c) mean[c] += w * px[i][c];
        all += w;
    }
    for (double& m : mean) m /= all;
    double cov[3][3] = {}, axis[3] = {1, 1, 1};
    for (int i = 0; i < 16; ++i)
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) cov[a][b] += (px[i][3] + .01) * (px[i][a] - mean[a]) * (px[i][b] - mean[b]);
    for (int n = 0; n < 12; ++n) {
        double next[3] = {}, most = 0;
        for (int a = 0; a < 3; ++a) {
            for (int b = 0; b < 3; ++b) next[a] += cov[a][b] * axis[b];
            most = std::max(most, std::abs(next[a]));
        }
        if (most < 1e-9) break;
        for (int a = 0; a < 3; ++a) axis[a] = next[a] / most;
    }
    const double length = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
    double from = 0, to = 0;
    for (int i = 0; i < 16; ++i) {
        if (px[i][3] < 8) continue;
        double t = 0;
        for (int c = 0; c < 3; ++c) t += (px[i][c] - mean[c]) * axis[c] / length;
        from = std::min(from, t), to = std::max(to, t);
    }
    double a[3], b[3];
    for (int c = 0; c < 3; ++c) a[c] = mean[c] + to * axis[c], b[c] = mean[c] + from * axis[c];
    u16 c0 = to565(a), c1 = to565(b);
    if (c0 < c1) std::swap(c0, c1);
    int p[4][3];
    from565(c0, p[0]), from565(c1, p[1]);
    for (int c = 0; c < 3; ++c) p[2][c] = (2 * p[0][c] + p[1][c]) / 3, p[3][c] = (p[0][c] + 2 * p[1][c]) / 3;
    u32 index = 0;
    for (int i = 0; i < 16 && c0 != c1; ++i) {
        int best = 0, off = 1 << 30;
        for (int k = 0; k < 4; ++k) {
            int d = 0;
            for (int c = 0; c < 3; ++c) d += (p[k][c] - px[i][c]) * (p[k][c] - px[i][c]);
            if (d < off) off = d, best = k;
        }
        index |= u32(best) << i * 2;
    }
    put(out, c0), put(out, c1), put(out, index);
}

Bytes dds(const Picture& p) {
    Bytes out;
    u32 head[32] = {0x20534444, 124, 0x81007 /* size, pixels, compressed */, p.h, p.w, p.w * p.h, 0, 1};
    head[19] = 32, head[20] = 4, head[21] = 0x35545844 /* DXT5 */, head[27] = 0x1000;
    for (u32 v : head) put(out, v);
    for (u32 y = 0; y < p.h; y += 4)
        for (u32 x = 0; x < p.w; x += 4) {
            u8 px[16][4];
            for (int i = 0; i < 16; ++i) std::memcpy(px[i], &p.rgba[(size_t(y + i / 4) * p.w + x + i % 4) * 4], 4);
            encode(px, out);
        }
    return out;
}

Picture load(const GameFiles& files, const std::string& name) {
    if (!files.has(name)) throw std::runtime_error(name + " is not there. Is this the Enhanced Edition of Shadow of Chornobyl?");
    Picture p(0, 0);
    p.rgba = read_pixels(files.read(name), p.w, p.h);
    return p;
}

// Where the symbols lie in ps4_controller.dds (its ps4_controller.xml), in the order of the characters that stand for them:
// xr_buttons in engine/xr_3da/GameFont.cpp
const int kButtons[16][4] = {
    {187, 487, 84, 84}, {90, 574, 84, 84},  {2, 649, 84, 84},   {374, 566, 84, 84},   // cross, circle, square, triangle
    {407, 2, 96, 96},   {207, 2, 96, 96},   {2, 174, 96, 96},   {307, 2, 96, 96},     // D-pad up, down, left, right
    {275, 572, 84, 60}, {178, 575, 84, 60}, {102, 193, 92, 92}, {198, 202, 92, 91},   // L1, R1, left stick up, down
    {2, 370, 92, 91},   {398, 198, 92, 91}, {302, 198, 92, 91}, {294, 293, 92, 91}};  // left stick left, right, left stick, right stick

}  // namespace

Bytes convert_enhanced(const fs::path& folder) {
    fs::path root = folder;
    if (fs::is_directory(root / "resources")) root /= "resources";
    const GameFiles files(root);
    std::vector<std::pair<std::string, Bytes>> items;

    // Four states of one seventh of the wheel, two by two, as in the original
    const Picture wheel = load(files, "textures\\ui\\ui_weapon_wheel.dds");
    Picture small(512, 512);
    place(wheel, 0, 0, wheel.w, wheel.h, small, 0, 0, 512, 512);
    items.push_back({"textures\\ui\\ui_vita_wheel.dds", dds(small)});

    // Pictures the original lacks: the bolt, the crossed circle for empty hands, and the flashlight, which neither game has
    const Picture sheet = load(files, "textures\\ui\\ui_icon_equipment.dds");
    if (sheet.w != 1024 || sheet.h != 2048) throw std::runtime_error("ui_icon_equipment.dds is not as expected");
    Picture things(256, 256);
    place(sheet, 0, 1800, 100, 100, things, 0, 0, 64, 64);
    place(sheet, 800, 1800, 200, 200, things, 128, 0, 100, 100);
    for (u32 y = 0; y < 40; ++y) std::memcpy(&things.rgba[(size_t(128 + y) * 256) * 4], kFlashlight + y * 64 * 4, 64 * 4);
    items.push_back({"textures\\ui\\ui_vita_items.dds", dds(things)});

    const Picture pad = load(files, "textures\\ui\\ps4_controller.dds");
    if (pad.w != 512 || pad.h != 1024) throw std::runtime_error("ps4_controller.dds is not as expected");
    Picture buttons(256, 256);
    for (int i = 0; i < 16; ++i) {
        const int* b = kButtons[i];
        const u32 w = u32(b[2] * 62 / 96), h = u32(b[3] * 62 / 96);
        place(pad, b[0], b[1], b[2], b[3], buttons, i % 4 * 64 + (64 - w) / 2, i / 4 * 64 + (64 - h) / 2, w, h);
    }
    items.push_back({"textures\\ui\\ui_vita_buttons.dds", dds(buttons)});

    // The menus' wide backgrounds, where the original has only 4:3 ones, at the size of the console's screen:
    // xr_wide_picture in engine/xr_3da/xrGame/ui/UIXmlInit.cpp
    for (const char* name : {"main", "options", "load", "credits"}) {
        const Picture back = load(files, std::string("textures\\ui\\ui_mm_") + name + "_back_nx64.dds");
        if (back.w != 1280 || back.h != 720) throw std::runtime_error("a background is not as expected");
        Picture page(1024, 1024);
        place(back, 0, 0, back.w, back.h, page, 0, 0, 960, 544);
        for (size_t i = 3; i < page.rgba.size(); i += 4) page.rgba[i] = 255;
        items.push_back({std::string("textures\\ui\\ui_vita_back_") + name + ".dds", dds(page)});
    }
    // What lies left and right of the loading screen's 4:3 picture: load_draw_internal in engine/xr_3da/x_ray.cpp
    const Picture strips = load(files, "textures\\ui\\ui_ingame2_back_add2_w.dds");
    if (strips.w != 1024 || strips.h != 1024) throw std::runtime_error("ui_ingame2_back_add2_w.dds is not as expected");
    Picture sides(256, 512);
    for (int i = 0; i < 2; ++i) place(strips, 1024 * (4 + i) / 6., 0, 1024 / 6., 768, sides, u32(i * 128), 0, 128, 512);
    for (size_t i = 3; i < sides.rgba.size(); i += 4) sides.rgba[i] = 255;
    items.push_back({"textures\\ui\\ui_vita_load_sides.dds", dds(sides)});
    return make_archive(items);
}
