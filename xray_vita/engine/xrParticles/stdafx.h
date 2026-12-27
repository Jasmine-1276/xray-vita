// stdafx.h : include file for standard system include files,
//  or project specific include files that are used frequently, but
//      are changed infrequently
//
// Third generation by Oles.

#ifndef stdafxH
#define stdafxH

#pragma once

#include "../xrCore/xrCore.h"

#include "psystem.h"

#ifdef __BORLANDC__
#pragma comment( lib, "x:\\xrCoreB.lib"	)
#else
#pragma comment( lib, "xrCore.lib"	)
#endif

#endif //stdafxH

#ifndef XR_PARTICLES_RANDOM
#define XR_PARTICLES_RANDOM
#ifdef XR_PORT
// rand() is shared with the scripts on another thread. With "-fixed" (xrCore/FTimer.h) the common Random, which each thread then has for itself.
#include <stdlib.h>
extern int xr_fixed;
static inline int xr_rand() { return xr_fixed ? ::Random.randI() : rand(); }
#endif
#endif
