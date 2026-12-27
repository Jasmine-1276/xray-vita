// The port has no online play. These stand in for the Windows registry, where the original keeps the player's name for it: nothing is stored.
#include "StdAfx.h"

int g_svTextConsoleUpdateRate = 1;

void ReadRegistry_StrValue(LPCSTR, char* value) { if (value) value[0] = 0; }
void WriteRegistry_StrValue(LPCSTR, const char*) {}
void ReadRegistry_DWValue(LPCSTR, DWORD&) {}
void WriteRegistry_DWValue(LPCSTR, const DWORD&) {}
