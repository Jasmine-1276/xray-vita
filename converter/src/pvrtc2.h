// PVRTC-II 4bpp, using only "hard transition" blocks: each 4x4 block stands alone
// with two end colours and four blend levels, like DXT1 but with alpha.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

using Rgba = std::array<int, 4>;

namespace pvrtc2_detail {

// End colours as stored: A is RGB 554 or RGBA 4433, B is RGB 555 or RGBA 4443.
struct Ends {
    bool opaque;
    int c[2][4];
};

inline int field_bits(bool opaque, int end, int channel) {
    if (opaque) return channel == 3 ? 0 : end == 0 && channel == 2 ? 4 : 5;
    return channel == 3 || (end == 0 && channel == 2) ? 3 : 4;
}

inline Rgba expand(const Ends& e, int end) {
    Rgba out;
    for (int i = 0; i < 3; ++i) {
        const int bits = field_bits(e.opaque, end, i), v = e.c[end][i];
        const int five = bits == 5 ? v : bits == 4 ? v << 1 | v >> 3 : v << 2 | v >> 1;
        out[i] = five << 3 | five >> 2;
    }
    out[3] = e.opaque ? 255 : (e.c[end][3] << 1 | end) * 17;  // only B can reach 255
    return out;
}

inline void palette(const Ends& e, Rgba p[4]) {
    p[0] = expand(e, 0);
    p[3] = expand(e, 1);
    for (int i = 0; i < 4; ++i) {
        p[1][i] = (p[0][i] * 5 + p[3][i] * 3) / 8;
        p[2][i] = (p[0][i] * 3 + p[3][i] * 5) / 8;
    }
}

inline float evaluate(const Ends& e, const Rgba* px, const float* weight, uint32_t* select) {
    Rgba p[4];
    palette(e, p);
    float total = 0;
    uint32_t bits = 0;
    for (int i = 0; i < 16; ++i) {
        float best = 1e30f;
        uint32_t pick = 0;
        for (uint32_t k = 0; k < 4; ++k) {
            float rgb = 0;
            for (int c = 0; c < 3; ++c) rgb += float((px[i][c] - p[k][c]) * (px[i][c] - p[k][c]));
            const float a = float(px[i][3] - p[k][3]), d = rgb * weight[i] + a * a * 1.5f;
            if (d < best) best = d, pick = k;
        }
        total += best;
        bits |= pick << i * 2;
    }
    if (select) *select = bits;
    return total;
}

// Nearest stored value for each channel of a target colour
inline void quantize(Ends& e, int end, const float* target) {
    for (int i = 0; i < 4; ++i) {
        const int max = (1 << field_bits(e.opaque, end, i)) - 1;
        const float t = std::clamp(target[i], 0.f, 255.f);
        const float v = i == 3 ? (t / 17 - end) / 2 : t * max / 255;
        e.c[end][i] = e.opaque && i == 3 ? 0 : std::clamp(int(std::floor(v + .5f)), 0, max);
    }
}

}  // namespace pvrtc2_detail

// `coverage`: alpha means see-through, so colour matters less where it is low.
inline uint64_t pvrtc2_encode(const Rgba* px, bool coverage) {
    using namespace pvrtc2_detail;
    Ends best{};
    best.opaque = true;
    float weight[16], mean[4] = {}, sum = 0;
    for (int i = 0; i < 16; ++i) {
        best.opaque &= px[i][3] == 255;
        weight[i] = coverage ? .02f + .98f * px[i][3] / 255 : 1;
        sum += weight[i];
        for (int c = 0; c < 3; ++c) mean[c] += px[i][c] * weight[i];
        mean[3] += px[i][3];
    }
    for (int c = 0; c < 3; ++c) mean[c] /= sum;
    mean[3] /= 16;

    // Main direction of the colours, by power iteration
    float cov[4][4] = {}, axis[4] = {1, 1, 1, 1};
    for (int i = 0; i < 16; ++i) {
        float d[4];
        for (int c = 0; c < 4; ++c) d[c] = (px[i][c] - mean[c]) * (c < 3 ? std::sqrt(weight[i]) : 1);
        for (int a = 0; a < 4; ++a)
            for (int b = 0; b < 4; ++b) cov[a][b] += d[a] * d[b];
    }
    int widest = 0;
    for (int c = 1; c < 4; ++c)
        if (cov[c][c] > cov[widest][widest]) widest = c;
    for (int c = 0; c < 4; ++c) axis[c] = cov[widest][c];
    for (int it = 0; it < 8; ++it) {
        float next[4] = {}, len = 0;
        for (int a = 0; a < 4; ++a) {
            for (int b = 0; b < 4; ++b) next[a] += cov[a][b] * axis[b];
            len += next[a] * next[a];
        }
        if (len < 1e-12f) break;
        len = 1 / std::sqrt(len);
        for (int a = 0; a < 4; ++a) axis[a] = next[a] * len;
    }
    float lo = 1e30f, hi = -1e30f, norm = 0;
    for (float a : axis) norm += a * a;
    if (norm < 1e-6f) axis[0] = 0;
    for (int i = 0; i < 16; ++i) {
        float t = 0;
        for (int c = 0; c < 4; ++c) t += (px[i][c] - mean[c]) * axis[c];
        lo = std::min(lo, t);
        hi = std::max(hi, t);
    }
    float ends[2][4];
    for (int c = 0; c < 4; ++c) {
        ends[0][c] = mean[c] + axis[c] * lo;
        ends[1][c] = mean[c] + axis[c] * hi;
    }

    float bestError = 1e30f;
    for (int flip = 0; flip < 2; ++flip) {  // the two ends store different precision
        float cur[2][4];
        for (int c = 0; c < 4; ++c) cur[0][c] = ends[flip][c], cur[1][c] = ends[1 - flip][c];
        for (int pass = 0; pass < 4; ++pass) {
            Ends e{};
            e.opaque = best.opaque;
            quantize(e, 0, cur[0]);
            quantize(e, 1, cur[1]);
            uint32_t select;
            const float error = evaluate(e, px, weight, &select);
            if (error < bestError) bestError = error, best = e;
            // Least squares: the best ends for the blend levels just chosen
            for (int c = 0; c < 4; ++c) {
                float aa = 0, ab = 0, bb = 0, ax = 0, bx = 0;
                for (int i = 0; i < 16; ++i) {
                    static const float blend[4] = {0, .375f, .625f, 1};
                    const float b = blend[select >> i * 2 & 3], a = 1 - b, w = c < 3 ? weight[i] : 1;
                    aa += a * a * w, ab += a * b * w, bb += b * b * w;
                    ax += a * px[i][c] * w, bx += b * px[i][c] * w;
                }
                const float det = aa * bb - ab * ab;
                if (std::fabs(det) < 1e-4f) continue;
                cur[0][c] = (ax * bb - bx * ab) / det;
                cur[1][c] = (bx * aa - ax * ab) / det;
            }
        }
    }
    // Nudge each stored value while that helps
    for (bool improved = bestError > 0; improved;) {
        improved = false;
        for (int end = 0; end < 2; ++end)
            for (int c = 0; c < 4; ++c)
                for (int delta = -1; delta <= 1; delta += 2) {
                    Ends e = best;
                    e.c[end][c] += delta;
                    if (e.c[end][c] < 0 || e.c[end][c] >= 1 << field_bits(e.opaque, end, c)) continue;
                    const float error = evaluate(e, px, weight, nullptr);
                    if (error < bestError) bestError = error, best = e, improved = true;
                }
    }

    uint32_t select;
    evaluate(best, px, weight, &select);
    const auto& a = best.c[0];
    const auto& b = best.c[1];
    uint32_t color = 1u << 15;  // hard transition, standard blend levels
    if (best.opaque)
        color |= 1u << 31 | a[2] << 1 | a[1] << 5 | a[0] << 10 | b[2] << 16 | b[1] << 21 | b[0] << 26;
    else
        color |= a[2] << 1 | a[1] << 4 | a[0] << 8 | a[3] << 12 | b[2] << 16 | b[1] << 20 | b[0] << 24 | b[3] << 28;
    return select | uint64_t(color) << 32;
}

inline void pvrtc2_decode(uint64_t block, Rgba* px) {
    using namespace pvrtc2_detail;
    const uint32_t select = uint32_t(block), color = uint32_t(block >> 32);
    Ends e{};
    e.opaque = color >> 31;
    int at = 1;
    for (int end = 0; end < 2; ++end, at = 16)
        for (int c : {2, 1, 0, 3}) {
            const int bits = field_bits(e.opaque, end, c);
            e.c[end][c] = color >> at & ((1 << bits) - 1);
            at += bits;
        }
    Rgba p[4];
    palette(e, p);
    for (int i = 0; i < 16; ++i) px[i] = p[select >> i * 2 & 3];
}
