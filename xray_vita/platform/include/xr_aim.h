// Turning the console to aim and the aim assist: the thread on the fourth core that reads the sensor and looks who is near the crosshair
// (platform/src/xr_aim.cpp), and what the game does with it (engine/xr_3da/xrGame/xr_aim.cpp).
#pragma once
struct xr_aim_target { float x, y, z, height, radius; };  // an upright capsule, from its foot
struct xr_aim_view { float eye[3], dir[3], range; int count; xr_aim_target who[16]; };  // range: as far from a target's edge, in radians, as it still counts
void xr_gyro_run(bool on);                       // the sensor is only on while it is wanted
void xr_gyro_take(float& left, float& up);       // radians turned since the last call
void xr_gyro_test(float left, float up);         // on the PC: radians a second, from the test script
bool xr_aim_ask(const xr_aim_view& view);        // false: still busy with the last one
float xr_aim_near();                             // the last answer. 0: nobody near the crosshair, 1: on somebody
