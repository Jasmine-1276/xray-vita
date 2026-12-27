// CInput without DirectInput: the console's buttons and sticks press the keys and move the
// mouse of the game's default bindings. Based on the original Xr_input.cpp.
#include "../../engine/xr_3da/stdafx.h"
#include "../../engine/xr_3da/xr_input.h"
#include "../../engine/xr_3da/IInputReceiver.h"
#include "../include/xr_pad.h"

ENGINE_API CInput* pInput = NULL;
static IInputReceiver dummyController;
ENGINE_API float psMouseSens = 1.f;
ENGINE_API float psMouseSensScale = 1.f;
ENGINE_API Flags32 psMouseInvert = {FALSE};
BOOL b_altF4 = FALSE;
extern int xr_overlay;  // Stats.cpp
ENGINE_API int xr_gyro_mode = 1;  // "g_gyro_aim". 0: off, 1: only while aiming, 2: always
ENGINE_API float xr_gyro_sens = 1.5f, xr_aim_assist = 0.5f;
float xr_aim(bool busy, float dt);  // xrGame/xr_aim.cpp
// xrGame/xr_wheels.cpp: the D-pad's wheels, sprint and crouch, leaning by the back panel. True: a wheel is open
bool xr_controls(const xr_pad& pad, unsigned down, bool menu, bool* key, float now);
bool xr_finger, xr_finger_moved;  // the menus' pointer goes by the finger; it has gone further than for a tap
u32 xr_pointer_frame = u32(-2);  // set by the game each frame it draws its mouse pointer

const xr_pad_button xr_pad_buttons[PAD_BUTTONS] = {
    {PAD_CROSS, "pad_cross", "Cross", "\x0e", DOES_JUMP},          {PAD_CIRCLE, "pad_circle", "Circle", "\x0f", DOES_CROUCH},
    {PAD_SQUARE, "pad_square", "Square", "\x10", DOES_RELOAD},     {PAD_TRIANGLE, "pad_triangle", "Triangle", "\x11", DOES_USE},
    {PAD_L, "pad_l", "L", "\x16", DOES_AIM},                       {PAD_R, "pad_r", "R", "\x17", DOES_FIRE},
    {PAD_UP, "pad_up", "D-pad up", "\x12", DOES_WEAPONS},          {PAD_DOWN, "pad_down", "D-pad down", "\x13", DOES_SPRINT},
    {PAD_LEFT, "pad_left", "D-pad left", "\x14", DOES_INVENTORY},  {PAD_RIGHT, "pad_right", "D-pad right", "\x15", DOES_UTILITY},
    {PAD_START, "pad_start", "Start", 0, DOES_MENU},               {PAD_SELECT, "pad_select", "Select", 0, DOES_PDA},
    {PAD_BACK_LEFT, "pad_back_left", "Back touch, left", 0, DOES_LEAN_L}, {PAD_BACK_RIGHT, "pad_back_right", "Back touch, right", 0, DOES_LEAN_R},
};
const xr_pad_act xr_pad_acts[DOES_COUNT] = {
    {"nothing", "---", 0},             {"fire", "Fire", 0x1000},           {"aim", "Aim", 0x1001},               {"jump", "Jump", DIK_SPACE},
    {"crouch", "Crouch", 0},           {"sprint", "Sprint", 0},            {"reload", "Reload", DIK_R},          {"use", "Use", DIK_F},
    {"weapons", "Weapon wheel", 0},    {"utility", "Utility wheel", 0},    {"inventory", "Inventory", DIK_I},    {"pda", "PDA", DIK_P},
    {"menu", "Game menu", DIK_ESCAPE}, {"lean_left", "Lean left", 0},      {"lean_right", "Lean right", 0},      {"flashlight", "Flashlight", DIK_L},
    {"night_vision", "Night vision", DIK_N}, {"fire_mode", "Rate of fire", DIK_0}, {"knife", "Knife", DIK_1},    {"pistol", "Pistol", DIK_2},
    {"rifle", "Rifle", DIK_3},         {"grenades", "Grenades", DIK_4},    {"binoculars", "Binoculars", DIK_5},  {"bolts", "Bolts", DIK_6},
    {"empty_hands", "Empty hands", 0}, {"heal", "Heal", 0},                {"antirad", "Antirad", 0},            {"food", "Eat", 0},
    {"energy_drink", "Energy drink", 0},
};
unsigned xr_pad_action[PAD_BUTTONS] = {DOES_JUMP, DOES_CROUCH, DOES_RELOAD, DOES_USE, DOES_AIM, DOES_FIRE, DOES_WEAPONS, DOES_SPRINT, DOES_INVENTORY, DOES_UTILITY, DOES_MENU,
                                       DOES_PDA, DOES_LEAN_L, DOES_LEAN_R};
void xr_pad_standard() { for (int i = 0; i < PAD_BUTTONS; ++i) xr_pad_action[i] = xr_pad_buttons[i].standard; }
unsigned xr_pad_bits(int action) {
    unsigned bits = 0;
    for (int i = 0; i < PAD_BUTTONS; ++i) if (int(xr_pad_action[i]) == action) bits |= xr_pad_buttons[i].bit;
    return bits;
}
bool xr_buttons();  // GameFont.cpp: the buttons' pictures are there
const char* xr_pad_name(int action) {
    for (int i = 0; i < PAD_BUTTONS; ++i)
        if (int(xr_pad_action[i]) == action) return xr_pad_buttons[i].picture && xr_buttons() ? xr_pad_buttons[i].picture : xr_pad_buttons[i].label;
    return 0;
}
// xrGame/xr_dpad.cpp: the D-pad goes from one entry of a menu to the next. The pointer goes along unseen, so what is chosen is what it points at.
bool xr_dpad;
bool xr_dpad_frame(int right, int down, bool still, POINT& at);  // false: nothing there to choose
bool xr_dpad_slider();

namespace {
struct binding { u32 button; int key; const char* name; };
enum { mouse_left = 0x1000, mouse_right, wheel_up, wheel_down };
const binding in_menu[] = {
    {PAD_CROSS, mouse_left, "Cross"}, {PAD_SQUARE, mouse_right, "Square"}, {PAD_CIRCLE, DIK_ESCAPE, "Circle"},
    {PAD_TOUCH, mouse_left, "Touch"}, {PAD_DOWN, DIK_DOWN, "Down"},        {PAD_UP, wheel_up, "Up"},
    {PAD_LEFT, DIK_LEFT, "Left"},     {PAD_RIGHT, DIK_RIGHT, "Right"},     {PAD_TRIANGLE, DIK_RETURN, "Triangle"},
};

struct wanted { bool key[256], mouse[3]; int wheel; float x, y; } want;
u32 last_buttons;
bool last_menu;
xr_pad pad;

float curve(float v) {  // no drift near the centre, fine control after it
    const float a = _abs(v), dead = 0.15f;
    if (a < dead) return 0;
    const float t = (a - dead) / (1 - dead);
    return v < 0 ? -t * t : t * t;
}

void read_pad() {
    xr_pad_read(&pad);
    if (pad.back_left != pad.back_right) pad.buttons |= pad.back_left ? PAD_BACK_LEFT : PAD_BACK_RIGHT;
    ZeroMemory(&want, sizeof want);
    const bool menu = xr_pointer_frame + 2 >= Device.dwFrame;
    // A button held while the bindings change must be let go before it counts again
    static u32 ignore;
    if (menu != last_menu) ignore = pad.buttons;
    ignore &= pad.buttons;
    // L + Select: the performance overlay on or off (r_overlay, engine/xr_3da/Stats.cpp). That Select does not open the PDA
    if ((pad.buttons & PAD_L) && (pad.buttons & ~last_buttons & PAD_SELECT)) {
        xr_overlay = !xr_overlay;
        ignore |= PAD_SELECT;
    }
    last_menu = menu;
    u32 down = pad.buttons & ~ignore;
    // The D-pad in menus: one step for a press, more while it is held
    enum { directions = PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT };
    static u32 next_step;
    POINT entry;
    bool to_entry = false;
    if (menu && ((down & directions) || xr_dpad)) {
        const u32 d = down & directions, fresh = d & ~last_buttons, now = Device.dwTimeContinual;
        const bool step = fresh || (d && now >= next_step);
        if (step) next_step = now + (fresh ? 350 : 110);
        static u32 clicked;  // while a button is held and just after it the pointer stays: it has to be let go where it was pressed
        if (down & (PAD_CROSS | PAD_SQUARE | PAD_TOUCH)) clicked = Device.dwFrame;
        if (step) xr_dpad = true;
        const bool there = xr_dpad_frame(step ? !!(d & PAD_RIGHT) - !!(d & PAD_LEFT) : 0, step ? !!(d & PAD_DOWN) - !!(d & PAD_UP) : 0,
                                         !step && Device.dwFrame < clicked + 3, entry);
        to_entry = there;
        if (there) down &= ~directions;
    }
    if (menu) {
        for (const binding& b : in_menu) {
            if (!(down & b.button)) continue;
            if (b.key < 256) want.key[b.key] = true;
            else if (b.key < wheel_up) want.mouse[b.key - mouse_left] = true;
            else if (!(last_buttons & b.button)) want.wheel = b.key == wheel_up ? 1 : -1;
        }
        // What opens a window closes it too, unless that button has something else to do in menus
        for (int i = 0; i < PAD_BUTTONS; ++i) {
            const xr_pad_button& b = xr_pad_buttons[i];
            const int a = xr_pad_action[i];
            if ((down & b.bit & (PAD_L | PAD_R | PAD_START | PAD_SELECT)) && (a == DOES_INVENTORY || a == DOES_PDA || a == DOES_MENU)) want.key[xr_pad_acts[a].key] = true;
        }
        if (xr_dpad && xr_dpad_slider()) want.mouse[0] = false;  // left and right move it
    } else
        for (int i = 0; i < PAD_BUTTONS; ++i) {
            if (!(down & xr_pad_buttons[i].bit)) continue;
            const int key = xr_pad_acts[xr_pad_action[i]].key;
            if (key >= mouse_left) want.mouse[key - mouse_left] = true;
            else if (key) want.key[key] = true;
        }
    // A finger clicks one frame after the pointer has jumped to it: the click goes out before the move, so it would hit what was touched last.
    // The pointer stays where the finger came down until that has clearly moved, as no finger is quite still. A moment after it has gone the
    // pointer leaves too (into the corner), so that nothing looks pointed at; stick or button brings it back.
    static bool touched, click_due, away;
    static float from_x, from_y;
    static u32 let_go;
    const bool touch = menu && (down & PAD_TOUCH);
    if (touch && !touched) want.mouse[0] = false, click_due = true, xr_finger = true, xr_finger_moved = false, xr_dpad = false, from_x = pad.touch_x, from_y = pad.touch_y;
    else if (click_due) want.mouse[0] = true, click_due = false;  // also when the finger has gone already
    if (touch) {
        const float dx = pad.touch_x - from_x, dy = pad.touch_y - from_y;
        if (dx * dx + dy * dy > 14 * 14) xr_finger_moved = true;
        away = false, let_go = Device.dwFrame;
    }
    touched = touch;
    const bool wheel = xr_controls(pad, down, menu, want.key, Device.dwTimeContinual / 1000.f);
    last_buttons = pad.buttons;
    // The game's clock stops in the pause menu, so the pointer goes by one that does not
    static u32 last_time = Device.dwTimeContinual;
    const float real_dt = _min((Device.dwTimeContinual - last_time) / 1000.f, 0.1f);
    last_time = Device.dwTimeContinual;
    const float dt = _min(Device.fTimeDelta, 0.1f);
    const float held = xr_aim(menu || wheel, dt);
    if (menu) {
        want.x = (curve(pad.lx) + curve(pad.rx)) * 700 * real_dt;
        want.y = (curve(pad.ly) + curve(pad.ry)) * 700 * real_dt;
        if (want.x || want.y) xr_dpad = false;  // the arrow is back, where the D-pad was
        const bool other = (down & ~(PAD_TOUCH | PAD_BACK_LEFT | PAD_BACK_RIGHT)) || fabsf(want.x) + fabsf(want.y) > 0.f || pad.mouse_x || pad.mouse_y;
        static POINT last;
        POINT at;
        GetCursorPos(&at);
        if (touch) {  // the pointer jumps to the finger
            want.x = (xr_finger_moved ? pad.touch_x : from_x) - at.x;
            want.y = (xr_finger_moved ? pad.touch_y : from_y) - at.y;
        } else if (xr_finger && other) {
            if (away) {  // a button counts once the pointer is back
                want.x = float(last.x - at.x), want.y = float(last.y - at.y);
                for (auto& m : want.mouse) m = false;
            }
            xr_finger = away = false;
        } else if (xr_finger && !away && Device.dwFrame > let_go + 4) {
            last = at, away = true;
            want.x = float(-at.x), want.y = float(-at.y);
        }
        if (to_entry && xr_dpad && !touch) {
            want.x = float(entry.x - at.x), want.y = float(entry.y - at.y);
            xr_finger = away = false;
        }
    } else {
        if (pad.ly < -0.35f) want.key[DIK_W] = true;
        if (pad.ly > 0.35f) want.key[DIK_S] = true;
        if (pad.lx < -0.35f) want.key[DIK_A] = true;
        if (pad.lx > 0.35f) want.key[DIK_D] = true;
        if (!wheel) {
            want.x = curve(pad.rx) * 900 * dt * held;
            want.y = curve(pad.ry) * 600 * dt * held;
        }
    }
    for (u32 i = 0; i < pad.key_count; ++i) want.key[pad.keys[i]] = true;
    want.x += pad.mouse_x;
    want.y += pad.mouse_y;
}
}  // namespace

CInput::CInput(BOOL, int) {
    Log("Starting INPUT device...");
    pDI = NULL;
    pMouse = NULL;
    pKeyboard = NULL;
    mouse_property.mouse_dt = 25;
    ZeroMemory(mouseState, sizeof mouseState);
    ZeroMemory(KBState, sizeof KBState);
    ZeroMemory(timeStamp, sizeof timeStamp);
    ZeroMemory(timeSave, sizeof timeSave);
    ZeroMemory(offs, sizeof offs);
    iCapture(&dummyController);
    Device.seqAppActivate.Add(this);
    Device.seqAppDeactivate.Add(this);
    Device.seqFrame.Add(this, REG_PRIORITY_HIGH);
}

CInput::~CInput() {
    Device.seqFrame.Remove(this);
    Device.seqAppDeactivate.Remove(this);
    Device.seqAppActivate.Remove(this);
}

void CInput::SetAllAcquire(BOOL) {}
void CInput::SetMouseAcquire(BOOL) {}
void CInput::SetKBDAcquire(BOOL) {}
void CInput::exclusive_mode(const bool&) {}

void CInput::KeyUpdate() {
    for (int i = 0; i < COUNT_KB_BUTTONS; ++i) {
        if (!!KBState[i] == want.key[i]) continue;
        KBState[i] = want.key[i];
        if (KBState[i]) cbStack.back()->IR_OnKeyboardPress(i);
        else cbStack.back()->IR_OnKeyboardRelease(i);
    }
    for (int i = 0; i < COUNT_KB_BUTTONS; ++i)
        if (KBState[i]) cbStack.back()->IR_OnKeyboardHold(i);
}

void CInput::MouseUpdate() {
    static float rest_x, rest_y;  // less than a pixel, kept for the next frame
    rest_x += want.x;
    rest_y += want.y;
    offs[0] = int(rest_x);
    offs[1] = int(rest_y);
    offs[2] = want.wheel * 120;
    rest_x -= offs[0];
    rest_y -= offs[1];
    for (int i = 0; i < COUNT_MOUSE_BUTTONS; ++i) {
        const BOOL before = mouseState[i];
        mouseState[i] = want.mouse[i];
        if (mouseState[i] && !before) cbStack.back()->IR_OnMousePress(i);
        else if (!mouseState[i] && before) cbStack.back()->IR_OnMouseRelease(i);
        else if (mouseState[i]) cbStack.back()->IR_OnMouseHold(i);
    }
    if (offs[0] || offs[1]) {
        POINT at;
        GetCursorPos(&at);
        at.x += offs[0];
        at.y += offs[1];
        clamp(at.x, LONG(0), LONG(Device.dwWidth - 1));
        clamp(at.y, LONG(0), LONG(Device.dwHeight - 1));
        SetCursorPos(at.x, at.y);
        cbStack.back()->IR_OnMouseMove(offs[0], offs[1]);
    }
    if (offs[2]) cbStack.back()->IR_OnMouseWheel(offs[2]);
    for (int i = 0; i < 2; ++i) {
        if (offs[i]) timeStamp[i] = dwCurTime;
        else if (timeStamp[i] && dwCurTime - timeStamp[i] >= mouse_property.mouse_dt) {
            timeStamp[i] = 0;
            cbStack.back()->IR_OnMouseStop(i ? DIMOFS_Y : DIMOFS_X, 0);
        }
    }
}

// The button that presses this key, so that hints on the screen name what the player has
// What only a wheel has is named by the wheel's button.
bool CInput::get_dik_name(int dik, LPSTR dest, int size) {
    int action = DOES_NONE;
    switch (dik) {
    case DIK_LCONTROL: case DIK_LSHIFT: action = DOES_CROUCH; break;  // lower: the same button, held
    case DIK_X: action = DOES_SPRINT; break;
    case DIK_Q: action = DOES_LEAN_L; break;
    case DIK_E: action = DOES_LEAN_R; break;
    case DIK_W: strcpy_s(dest, size, xr_buttons() ? "\x18" : "Left stick"); return true;
    case DIK_S: strcpy_s(dest, size, xr_buttons() ? "\x19" : "Left stick"); return true;
    case DIK_A: strcpy_s(dest, size, xr_buttons() ? "\x1a" : "Left stick"); return true;
    case DIK_D: strcpy_s(dest, size, xr_buttons() ? "\x1b" : "Left stick"); return true;
    default:
        const int key = dik == 0xED + 100 ? mouse_left : dik == 0xED + 101 ? mouse_right : dik;  // MOUSE_1, MOUSE_2 of xr_level_controller.h
        for (int a = 1; a < DOES_COUNT; ++a) if (xr_pad_acts[a].key == key) action = a;
        if (!action) return false;  // the game then uses its own name of the key
    }
    if (const char* name = xr_pad_name(action)) { strcpy_s(dest, size, name); return true; }
    const int wheel = action >= DOES_KNIFE && action <= DOES_BOLTS ? DOES_WEAPONS : action >= DOES_TORCH && action <= DOES_FIREMODE ? DOES_UTILITY : DOES_NONE;
    const char* name = wheel ? xr_pad_name(wheel) : 0;
    strcpy_s(dest, size, name ? name : "---");
    return true;
}

BOOL CInput::iGetAsyncKeyState(int dik) { return !!KBState[dik]; }
BOOL CInput::iGetAsyncBtnState(int btn) { return !!mouseState[btn]; }

void CInput::iCapture(IInputReceiver* p) {
    if (!cbStack.empty()) cbStack.back()->IR_OnDeactivate();
    cbStack.push_back(p);
    cbStack.back()->IR_OnActivate();
    ZeroMemory(timeStamp, sizeof timeStamp);
    ZeroMemory(timeSave, sizeof timeSave);
    ZeroMemory(offs, sizeof offs);
}

void CInput::iRelease(IInputReceiver* p) {
    if (p == cbStack.back()) {
        cbStack.back()->IR_OnDeactivate();
        cbStack.pop_back();
        cbStack.back()->IR_OnActivate();
    } else {  // not the topmost receiver, so remove the nearest one
        for (u32 n = cbStack.size(); n > 0; --n)
            if (cbStack[n - 1] == p) { cbStack.erase(cbStack.begin() + (n - 1)); break; }
    }
}

void CInput::OnAppActivate() {
    if (CurrentIR()) CurrentIR()->IR_OnActivate();
    ZeroMemory(mouseState, sizeof mouseState);
    ZeroMemory(KBState, sizeof KBState);
}
void CInput::OnAppDeactivate() {
    if (CurrentIR()) CurrentIR()->IR_OnDeactivate();
    ZeroMemory(mouseState, sizeof mouseState);
    ZeroMemory(KBState, sizeof KBState);
}

void CInput::OnFrame() {
    Device.Statistic->Input.Begin();
    dwCurTime = Device.TimerAsync_MMT();
    read_pad();
    KeyUpdate();
    MouseUpdate();
    Device.Statistic->Input.End();
}

IInputReceiver* CInput::CurrentIR() { return cbStack.empty() ? NULL : cbStack.back(); }
