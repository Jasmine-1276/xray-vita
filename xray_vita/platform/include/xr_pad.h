// What the player does, from the console's controls or from a test script.
#pragma once
enum { PAD_SELECT = 1, PAD_START = 8, PAD_UP = 0x10, PAD_RIGHT = 0x20, PAD_DOWN = 0x40, PAD_LEFT = 0x80, PAD_L = 0x100, PAD_R = 0x200,
       PAD_TRIANGLE = 0x1000, PAD_CIRCLE = 0x2000, PAD_CROSS = 0x4000, PAD_SQUARE = 0x8000, PAD_TOUCH = 0x10000,
       PAD_BACK_LEFT = 0x20000, PAD_BACK_RIGHT = 0x40000 };  // the last two: xr_pad's back_left and back_right as buttons (input_port.cpp)
struct xr_pad {
    unsigned buttons;
    float lx, ly, rx, ry;    // -1 to 1, right and down are positive
    float touch_x, touch_y;  // in screen pixels
    bool back_left, back_right;  // fingers on the halves of the back panel, as seen from the front
    int mouse_x, mouse_y;    // for tests
    unsigned char keys[16];  // key codes held down, for tests
    unsigned key_count;
};
void xr_pad_read(xr_pad* out);

// What the buttons do in the game: platform/src/input_port.cpp. "pad_cross jump" and so on, the options menu's "Controls" page
enum { DOES_NONE, DOES_FIRE, DOES_AIM, DOES_JUMP, DOES_CROUCH, DOES_SPRINT, DOES_RELOAD, DOES_USE, DOES_WEAPONS, DOES_UTILITY, DOES_INVENTORY, DOES_PDA, DOES_MENU, DOES_LEAN_L,
       DOES_LEAN_R, DOES_TORCH, DOES_NIGHT, DOES_FIREMODE, DOES_KNIFE, DOES_PISTOL, DOES_RIFLE, DOES_GRENADES, DOES_BINOCULARS, DOES_BOLTS, DOES_HANDS, DOES_HEAL, DOES_ANTIRAD,
       DOES_FOOD, DOES_ENERGY, DOES_COUNT };
enum { PAD_BUTTONS = 14 };
struct xr_pad_button { unsigned bit; const char *command, *label, *picture; int standard; };
struct xr_pad_act { const char *token, *label; int key; };  // key: the original's own (0x1000: left mouse button), 0: xrGame/xr_wheels.cpp does it
extern const xr_pad_button xr_pad_buttons[PAD_BUTTONS];
extern const xr_pad_act xr_pad_acts[DOES_COUNT];
extern unsigned xr_pad_action[PAD_BUTTONS];
unsigned xr_pad_bits(int action);                // the buttons that do this
const char* xr_pad_name(int action);             // the first of them, as a picture if there are pictures; 0: none
void xr_pad_standard();
