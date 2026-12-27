// The few engine calls that the program around the game needs.
#include "../engine/xr_3da/stdafx.h"
#include "../engine/xr_3da/XR_IOConsole.h"

void xr_script_run(const char* command) { Console->Execute(command); }
double xr_script_time() { return Device.fTimeGlobal; }
