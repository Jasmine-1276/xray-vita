// The exact solver: the old method against the quick one (xr_lcp.h), answers and time. Solves recorded problems
// (files: n, number of rows without limits, findex yes/no; A, b, lo, hi, findex) or, without files, made-up ones.
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>
#ifdef __vita__
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
static double now() { return sceKernelGetProcessTimeWide() * 1e-3; }
#define SAY(...) do { sceClibPrintf(__VA_ARGS__); } while (0)
#else
#include <chrono>
static double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
#define SAY printf
#endif
void dSolveLCP(int n, float* A, float* x, float* b, float* w, int nub, float* lo, float* hi, int* findex);
extern int xr_lcp_block; extern unsigned xr_lcp[4], xr_lcp_block_failed;
struct Problem { int n, nub; std::vector<float> a, b, lo, hi; std::vector<int> f; };

// How far an answer is from right, relative to the largest b: rows must be solved, or at a limit and pushed against it.
static double wrong(const Problem& p, const std::vector<float>& x) {
    int s = (p.n + 3) & ~3; double e = 0, big = 1e-9;
    for (float v : p.b) big = std::max(big, (double)std::fabs(v));
    for (int i = 0; i < p.n; i++) {
        double w = -p.b[i], lo = p.lo[i], hi = p.hi[i];
        for (int j = 0; j < p.n; j++) w += (double)(i > j ? p.a[i * s + j] : p.a[j * s + i]) * x[j];
        if (!p.f.empty() && p.f[i] >= 0) continue;   // these limits come from a half-way answer: compared by the difference
        double r = std::fabs(w);
        if (x[i] <= lo) r = std::max(0., -w); else if (x[i] >= hi) r = std::max(0., w);
        e = std::max(e, r / big);
    }
    return e;
}

static float rnd(float a, float b) { static unsigned s = 1; s = s * 1664525u + 1013904223u; return a + (b - a) * ((s >> 8) & 0xffff) / 65535.f; }
// Contacts and joints between a few bodies, with the odd cases: no joints, no contacts, b = 0, no friction, the same contact twice.
static Problem made_up(int k) {
    Problem p; int joints = k % 7 == 0 ? 0 : (int)rnd(0, 31), contacts = k % 11 == 0 && joints ? 0 : 1 + (int)rnd(0, 16);
    p.n = joints + 3 * contacts; p.nub = k % 3 ? joints : 0; int s = (p.n + 3) & ~3, dof = 6 + (int)rnd(0, 84);
    std::vector<float> j(p.n * dof);
    for (int i = 0; i < p.n; i++) { int at = 6 * (int)rnd(0, dof / 6 - .01f), to = 6 * (int)rnd(0, dof / 6 - .01f);
        for (int c = 0; c < 6; c++) { j[i * dof + at + c] = rnd(-1, 1); if (to != at) j[i * dof + to + c] = rnd(-1, 1); } }
    if (k % 5 == 0 && contacts > 1) std::copy_n(&j[joints * dof], dof, &j[(joints + 1) * dof]);
    p.a.assign(p.n * s, 0);
    for (int i = 0; i < p.n; i++) for (int l = 0; l < p.n; l++) { float v = i == l ? 1e-2f : 0; for (int c = 0; c < dof; c++) v += j[i * dof + c] * j[l * dof + c]; p.a[i * s + l] = v; }
    for (int i = 0; i < p.n; i++) {
        p.b.push_back(k % 13 == 0 ? 0 : rnd(-100, 100)); bool friction = i >= joints + contacts;
        p.lo.push_back(i < joints ? -INFINITY : 0); p.hi.push_back(friction ? (k % 4 == 0 ? 0 : rnd(0, 1.5f)) : INFINITY);
        p.f.push_back(friction ? joints + (i - joints - contacts) / 2 : -1); if (friction) p.lo.back() = -p.hi.back();
    }
    return p;
}

int main(int argc, char** argv) {
#ifdef __vita__
    const char* names[] = {"ux0:data/xray_game/lcp.bin"}; int files = 1; (void)argc; (void)argv;
    scePowerSetArmClockFrequency(444);
#else
    const char** names = (const char**)argv + 1; int files = argc - 1;
#endif
    std::vector<Problem> all;
    for (int k = 0; k < files; k++) {
        FILE* f = fopen(names[k], "rb"); if (!f) { SAY("no file %s\n", names[k]); continue; }
        int hd[3];
        while (fread(hd, 4, 3, f) == 3) {
            Problem p; p.n = hd[0]; p.nub = hd[1]; int s = (p.n + 3) & ~3;
            p.a.resize(p.n * s); p.b.resize(p.n); p.lo.resize(p.n); p.hi.resize(p.n); if (hd[2]) p.f.resize(p.n);
            fread(p.a.data(), 4, p.n * s, f); fread(p.b.data(), 4, p.n, f); fread(p.lo.data(), 4, p.n, f);
            if (fread(p.hi.data(), 4, p.n, f) != (size_t)p.n) break;
            if (hd[2] && fread(p.f.data(), 4, p.n, f) != (size_t)p.n) break;
            all.push_back(std::move(p));
        }
        fclose(f);
    }
#ifndef __vita__
    if (all.empty()) for (int k = 1; k <= 4000; k++) all.push_back(made_up(k));
#endif
    std::vector<std::vector<float>> answer[2]; double ms[2] = {}, worst[2] = {}; unsigned solves[2] = {}, gone = 0; std::vector<double> err[2];
    const int rounds = 3;
    for (int m = 0; m < 2; m++) {
        xr_lcp_block = m; memset(xr_lcp, 0, sizeof xr_lcp); xr_lcp_block_failed = 0;
        for (auto& p : all) {
            std::vector<float> x(p.n), w(p.n); double best = 1e9;
            for (int r = 0; r < rounds; r++) {
                Problem c = p; double t = now();
                dSolveLCP(c.n, c.a.data(), x.data(), c.b.data(), w.data(), c.nub, c.lo.data(), c.hi.data(), c.f.empty() ? 0 : c.f.data());
                best = std::min(best, now() - t);
            }
            ms[m] += best; worst[m] = std::max(worst[m], best); err[m].push_back(wrong(p, x)); answer[m].push_back(x);
        }
        solves[m] = xr_lcp[1]; if (m) gone = xr_lcp_block_failed;
    }
    double n = std::max<size_t>(1, all.size()); std::vector<double> diff;
    for (size_t i = 0; i < all.size(); i++) {
        double d = 0, big = 1e-9;
        for (int k = 0; k < all[i].n; k++) { d = std::max(d, (double)std::fabs(answer[0][i][k] - answer[1][i][k])); big = std::max(big, (double)std::fabs(answer[0][i][k])); }
        diff.push_back(d / big);
    }
    SAY("%d problems; old %.3f ms each (worst %.3f, %.1f solves), quick %.3f ms each (worst %.3f, %.1f solves), old one had to help %u times\n", (int)all.size(),
        ms[0] / n, worst[0], solves[0] / n / rounds, ms[1] / n, worst[1], solves[1] / n / rounds, gone / rounds);
    auto show = [&](const char* s, std::vector<double> v) { std::sort(v.begin(), v.end()); if (!v.empty())
        SAY("%s: middle %.1e, 90%% %.1e, 99%% %.1e, worst %.1e\n", s, v[v.size() / 2], v[v.size() * 9 / 10], v[v.size() * 99 / 100], v.back()); };
    show("old, error of the rows", err[0]); show("quick, error of the rows", err[1]); show("difference of the answers", diff);
    bool ok = !err[1].empty();
    for (double e : err[1]) ok = ok && e < 5e-4;
    for (double e : diff) ok = ok && e < 1e-2;
    SAY(ok ? "ok\n" : "WRONG\n"); SAY("LCPDONE\n");
#ifdef __vita__
    sceKernelExitProcess(0);
#endif
    return ok ? 0 : 1;
}
