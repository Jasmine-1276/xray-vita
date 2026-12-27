// Compares the vector versions of the physics solver's routines with the originals (tests/solver_test.sh)
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include <chrono>
extern "C" {
float old_dDot(const float*, const float*, int);            float new_dDot(const float*, const float*, int);
void old_dSolveL1(const float*, float*, int, int);          void new_dSolveL1(const float*, float*, int, int);
void old_dSolveL1T(const float*, float*, int, int);         void new_dSolveL1T(const float*, float*, int, int);
void old_dFactorLDLT(float*, float*, int, int);             void new_dFactorLDLT(float*, float*, int, int);
}
using V = std::vector<float>;
static float rnd() { return rand() / float(RAND_MAX) * 2 - 1; }
static double worst(const V& a, const V& b) { double w = 0, s = 1e-9; for (size_t i = 0; i < a.size(); i++) { w = std::max(w, std::fabs(double(a[i]) - b[i])); s = std::max(s, std::fabs(double(a[i]))); } return w / s; }
int main() {
    double e[4] = {};
    for (int n = 1; n <= 130; n++) for (int k = 0; k < 20; k++) {
        const int skip = (n + 3) & ~3;
        V m(n * skip), a(n * skip), x(n), y(n);
        for (float& v : m) v = rnd();
        for (float& v : x) v = rnd();
        for (float& v : y) v = rnd();
        for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) { float s = i == j ? 1.f + n * .1f : 0; for (int q = 0; q < n; q++) s += m[i * skip + q] * m[j * skip + q]; a[i * skip + j] = s; }
        e[0] = std::max(e[0], std::fabs(double(old_dDot(&x[0], &y[0], n)) - new_dDot(&x[0], &y[0], n)) / n);
        V a1 = a, a2 = a, d1(n), d2(n), b1 = x, b2 = x;
        old_dFactorLDLT(&a1[0], &d1[0], n, skip); new_dFactorLDLT(&a2[0], &d2[0], n, skip);
        e[1] = std::max(e[1], std::max(worst(a1, a2), worst(d1, d2)));
        old_dSolveL1(&a1[0], &b1[0], n, skip); new_dSolveL1(&a1[0], &b2[0], n, skip);
        e[2] = std::max(e[2], worst(b1, b2));
        old_dSolveL1T(&a1[0], &b1[0], n, skip); b2 = x; new_dSolveL1(&a1[0], &b2[0], n, skip); new_dSolveL1T(&a1[0], &b2[0], n, skip);
        e[3] = std::max(e[3], worst(b1, b2));
    }
    printf("largest difference: dot %.1e, factor %.1e, solve %.1e, back %.1e\n", e[0], e[1], e[2], e[3]);
    const bool ok = e[0] < 1e-5 && e[1] < 1e-4 && e[2] < 1e-4 && e[3] < 1e-4;
    puts(ok ? "ok" : "WRONG");
    return !ok;
}
