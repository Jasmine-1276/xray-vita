#include "player.h"

static const float kEyeHeight = 1.7f, kRadius = .35f, kStep = .45f;

float trace(const Level& level, const Fvector& from, const Fvector& d, float range, Fvector* normal) {
    xcook::Hit hit;
    if (!xcook::raycast(level.collision, &from.x, &d.x, range, false, false, hit)) return range;
    if (normal) {
        Fvector v[3];
        xcook::get_triangle(level.collision, hit.id, (float(*)[3]) & v[0].x);
        normal->mknormal(v[0], v[1], v[2]);
        if (normal->dotproduct(d) > 0) normal->invert();
    }
    return hit.t;
}

void Player::place(const Level& level, float x, float y, float z, float angle) {
    feet.set(x, y, z);
    yaw = angle, pitch = fall_speed = 0;
    flying = grounded = false;
    Fvector down;
    down.set(0, -1, 0);
    feet.y -= trace(level, feet, down, 500);
}

Fvector Player::eye() const {
    Fvector e = feet;
    e.y += kEyeHeight;
    return e;
}

Fvector Player::direction() const {
    Fvector d;
    d.set(_sin(yaw) * _cos(pitch), _sin(pitch), _cos(yaw) * _cos(pitch));
    return d;
}

void Player::update(const Level& level, const Input& in, float dt) {
    clamp(dt, 0.f, .1f);
    yaw += in.look_x * 2.4f * dt;
    pitch = clampr(pitch - in.look_y * 1.8f * dt, -1.5f, 1.5f);
    if (in.toggle_fly) flying = !flying, fall_speed = 0;

    const float speed = (flying ? 12.f : 4.f) * (in.fast ? 4.f : 1.f);
    Fvector ahead = direction(), right, step;
    if (!flying) ahead.set(_sin(yaw), 0, _cos(yaw));
    right.set(_cos(yaw), 0, -_sin(yaw));
    step.mul(ahead, -in.move_y * speed * dt);
    step.mad(right, in.move_x * speed * dt);
    if (flying) {
        step.y += in.climb * speed * dt;
        feet.add(step);
        grounded = false;
        return;
    }

    // Slide along walls: two rounds, at knee and chest height.
    for (int round = 0; round < 2; ++round) {
        const float length = step.magnitude();
        if (length < 1e-5f) break;
        Fvector d, n, nearest;
        d.mul(step, 1 / length);
        float distance = length + kRadius;
        const float heights[2] = {kStep + .05f, 1.3f};
        for (int k = 0; k < 2; ++k) {
            Fvector from = feet;
            from.y += heights[k];
            const float t = trace(level, from, d, length + kRadius, &n);
            if (t < distance) distance = t, nearest = n;
        }
        if (distance >= length + kRadius) break;
        nearest.y = 0;
        const float size = nearest.magnitude();
        if (size < .1f) break;  // a slope: climbing is handled below
        nearest.mul(1 / size);
        const float into = step.dotproduct(nearest);
        if (into < 0) step.mad(nearest, -into);
    }
    const Fvector before = feet;
    feet.add(step);
    Fvector probe = feet, below;
    probe.y += kStep + .3f;
    below.set(0, -1, 0);
    if (trace(level, probe, below, 500) >= 500) feet = before;  // the edge of the level

    if (grounded && in.jump) fall_speed = -4.5f, grounded = false;
    fall_speed = _min(fall_speed + 9.8f * dt, 50.f);
    Fvector from = feet, down;
    from.y += kStep + .3f;
    down.set(0, -1, 0);
    const float reach = kStep + .3f + _max(fall_speed * dt, 0.f) + (grounded ? kStep : 0);
    const float t = trace(level, from, down, reach);
    if (fall_speed >= 0 && t < reach) {
        feet.y = from.y - t;
        fall_speed = 0;
        grounded = true;
    } else {
        feet.y -= fall_speed * dt;
        grounded = false;
    }
}
