// Animals of 14 jointed parts fall into piles; tests/pile_test.sh builds it with the quick solver of the port and the original.
// 1. With 0, 1 and 2 helper threads every number must be the same. 2. The pile must behave like the original's.
#include <ode/ode.h>
#include "objects.h"
#include "joint.h"
#include "step.h"
#include "util.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#include "windows.h"
#include "xr_pool.h"
void dxQuickStepper(dxWorld*, dxBody* const*, int, dxJoint**, int, dReal);
void old_dxQuickStepper(dxWorld*, dxBody* const*, int, dxJoint**, int, dReal);
#ifndef SAY
#define SAY printf
#endif
static double now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; }
static const int parts = 14;
static const float R = 0.14f, step = 0.02f;
typedef void stepper(dxWorld*, dxBody* const*, int, dxJoint**, int, dReal);
struct result { unsigned hash; float deepest, gap, speed, height; double ms, worst; int joints, contacts; };

static thread_local unsigned rnd = 1;
static float random(float a, float b) { rnd = rnd * 1664525u + 1013904223u; return a + (b - a) * (rnd >> 8) / 16777216.f; }

// Gravity is shared by all worlds and creating one resets it, so not while others are being solved
static dWorldID new_world() { dWorldID w = dWorldCreate(); dWorldSetGravity(w, 0, -9.81f, 0); return w; }

result run(stepper* solve, int animals, int steps, float spread, unsigned seed = 77, dWorldID w = 0) {
    rnd = seed;
    if (!w) w = new_world();
    std::vector<dBodyID> b;
    for (int a = 0; a < animals; a++) {
        const float x = random(-spread, spread), z = random(-spread, spread), y = 0.5f + 0.45f * a;
        for (int p = 0; p < parts; p++) {   // a spine of six, four legs of two
            dBodyID o = dBodyCreate(w);
            const bool leg = p >= 6; const int l = (p - 6) / 2;
            dBodySetPosition(o, x + (leg ? (l & 2 ? 0.2f : 1.0f) : p * 0.24f), y - (leg ? 0.24f * ((p - 6) % 2) + 0.2f : 0), z + (leg ? (l & 1 ? .2f : -.2f) : 0));
            dMass m; dMassSetSphere(&m, 1, R); dMassAdjust(&m, leg ? 1.5f : 5.f); dBodySetMass(o, &m);
            b.push_back(o);
            if (p) {
                dBodyID to = b[b.size() - (leg ? (p - 6) % 2 ? 2 : 1 + p - (l & 2 ? 1 : 4) : 2)];
                dJointID j = dJointCreateBall(w, 0);
                const dReal *q = dBodyGetPosition(o), *r = dBodyGetPosition(to);
                dJointAttach(j, o, to);
                dJointSetBallAnchor(j, (q[0] + r[0]) / 2, (q[1] + r[1]) / 2, (q[2] + r[2]) / 2);
            }
        }
    }
    dJointGroupID group = dJointGroupCreate(0);
    result out = {}; out.hash = 2166136261u;
    const int n = (int)b.size();
    for (int s = 0; s < steps; s++) {
        auto touch = [&](int i, int k, const dReal* p, float nx, float ny, float nz, float depth) {
            dContact c; memset(&c, 0, sizeof c);
            c.surface.mode = dContactApprox1 | dContactSoftERP | dContactSoftCFM; c.surface.mu = 1; c.surface.soft_erp = .2f; c.surface.soft_cfm = 1e-5f;
            c.geom.pos[0] = p[0]; c.geom.pos[1] = p[1]; c.geom.pos[2] = p[2]; c.geom.normal[0] = nx; c.geom.normal[1] = ny; c.geom.normal[2] = nz; c.geom.depth = depth;
            dJointAttach(dJointCreateContact(w, group, &c), b[i], k < 0 ? 0 : b[k]);
            if (s >= steps * 3 / 4 && depth > out.deepest) out.deepest = depth;
        };
        const int before = w->nj; dxJoint* const own = w->firstjoint;
        for (int i = 0; i < n; i++) {
            const dReal* p = dBodyGetPosition(b[i]);
            if (p[1] < R) { dVector3 q = {p[0], 0, p[2]}; touch(i, -1, q, 0, 1, 0, R - p[1]); }
            for (int k = 0; k < i; k++) {
                if (i / parts == k / parts) continue;
                const dReal* q = dBodyGetPosition(b[k]);
                const float x = p[0] - q[0], y = p[1] - q[1], z = p[2] - q[2], d = x * x + y * y + z * z;
                if (d > 4 * R * R || d < 1e-8f) continue;
                const float l = sqrtf(d); dVector3 m = {(p[0] + q[0]) / 2, (p[1] + q[1]) / 2, (p[2] + q[2]) / 2};
                touch(i, k, m, x / l, y / l, z / l, 2 * R - l);
            }
        }
        if (w->nj > out.joints) { out.joints = w->nj; out.contacts = w->nj - before; }
        std::vector<dxBody*> body; std::vector<dxJoint*> joint;
        for (dxBody* o = w->firstbody; o; o = (dxBody*)o->next) body.push_back(o);
        for (dxJoint* j = w->firstjoint; j; j = (dxJoint*)j->next) joint.push_back(j);
        const double t = now();
        solve(w, &body[0], n, &joint[0], (int)joint.size(), step);
        const double ms = now() - t; out.ms += ms / steps; if (ms > out.worst) out.worst = ms;
        dJointGroupEmpty(group);
        w->firstjoint = own; w->nj = before; own->tome = (dObject**)&w->firstjoint;   // as CPHIsland::Unmerge
        for (int i = 0; i < n; i++) { unsigned v[6]; memcpy(v, b[i]->pos, 12); memcpy(v + 3, b[i]->avel, 12); for (unsigned x : v) out.hash = (out.hash ^ x) * 16777619u; }
    }
    for (int i = 0; i < n; i++) {
        const float v = sqrtf(dDOT(b[i]->lvel, b[i]->lvel)); out.speed += v / n; out.height += b[i]->pos[1] / n;
        if (i % parts && i % parts < 6) { float d = 0; for (int k = 0; k < 3; k++) { const float x = b[i]->pos[k] - b[i - 1]->pos[k]; d += x * x; } d = fabsf(sqrtf(d) - .24f); if (d > out.gap) out.gap = d; }
    }
    return out;
}

// 3. Separate groups solved at the same time, with the exact solver and the quick one in turn
static result groups[12];
static dWorldID worlds[12];
static void one_group(void*, int i) { groups[i] = run(i & 1 ? dxQuickStepper : dInternalStepIsland, 1, 400, .8f, 100 + i, worlds[i]); }

int pile_main() {
    int bad = 0;
    unsigned alone[12];
    for (int h = 0; h < 3; h++) {
        xr_pool_helpers = h; xr_pool_stat[0] = xr_pool_stat[1] = 0;
        for (dWorldID& w : worlds) w = new_world();
        xr_pool_run(one_group, 0, 12);
        int other = 0;
        for (int i = 0; i < 12; i++) { if (!h) alone[i] = groups[i].hash; else if (alone[i] != groups[i].hash) other++; }
        SAY("12 separate groups, %d helpers: parts %u + %u, %d different\n", h, xr_pool_stat[0], xr_pool_stat[1], other);
        bad += other;
    }
    for (int animals : {1, 5, 13}) {
        const int steps = animals > 5 ? 300 : 500;
        result o = run(old_dxQuickStepper, animals, steps, .8f), r[3];
        SAY("%d animals, up to %d joints (%d contacts)\n  original: %.3f ms a step, worst %.2f; height %.3f, speed %.4f, deepest %.3f, joints off %.3f\n", animals, o.joints, o.contacts, o.ms, o.worst, o.height, o.speed, o.deepest, o.gap);
        for (int h = 0; h < 3; h++) {
            xr_pool_helpers = h; xr_pool_stat[0] = xr_pool_stat[1] = 0;
            r[h] = run(dxQuickStepper, animals, steps, .8f);
            SAY("  %d helpers: %.3f ms a step, worst %.2f; height %.3f, speed %.4f, deepest %.3f, joints off %.3f; parts %u + %u%s\n", h, r[h].ms, r[h].worst, r[h].height, r[h].speed, r[h].deepest, r[h].gap, xr_pool_stat[0], xr_pool_stat[1], r[h].hash == r[0].hash ? "" : "  DIFFERENT");
            if (r[h].hash != r[0].hash) bad++;
        }
        if (!(r[0].speed < o.speed * 2 + .05f) || !(fabsf(r[0].height - o.height) < .08f) || !(r[0].deepest < o.deepest * 1.5f + .01f) || !(r[0].gap < o.gap * 1.5f + .01f)) { SAY("  BEHAVES DIFFERENTLY\n"); bad++; }
    }
    SAY(bad ? "FAILED\n" : "all good\n");
    return bad;
}
#ifndef __vita__
int main() { return pile_main() != 0; }
#endif
