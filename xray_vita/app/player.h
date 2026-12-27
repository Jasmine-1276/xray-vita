// Walks or flies through the level, against the converter's collision data.
#pragma once
#include "level.h"

struct Input {
    float move_x, move_y, look_x, look_y;  // sticks, -1 to 1, y down
    float climb;                           // up and down while flying
    bool fast, toggle_fly, jump;
};

// In the rookie village.
const float kStartX = -205, kStartY = 5, kStartZ = -140, kStartYaw = 0;

class Player {
public:
    void place(const Level& level, float x, float y, float z, float yaw);
    void update(const Level& level, const Input& input, float dt);
    Fvector eye() const;
    Fvector direction() const;

    Fvector feet;
    float yaw, pitch, fall_speed;
    bool flying, grounded;
};

// Distance to the first triangle, or `range` if there is none.
float trace(const Level& level, const Fvector& from, const Fvector& direction, float range, Fvector* normal = 0);
