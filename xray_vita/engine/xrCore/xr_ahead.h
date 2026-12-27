// Files read ahead by a thread on the fourth core, for models that will be needed in a moment (xrGame/xr_ahead_models.cpp). r_open takes them from here.
#pragma once
XRCORE_API bool		xr_ahead_ask		(LPCSTR name, bool model);		// the game's threads. False: no such file, or no place left
XRCORE_API int		xr_ahead_state		(LPCSTR name);					// 0: not here (never asked for, or taken), 1: still being read, 2: ready
XRCORE_API bool		xr_ahead_textures	(LPCSTR name, xr_vector<shared_str>& to);	// of a model that is ready: the textures it names
XRCORE_API IReader*	xr_ahead_take		(LPCSTR name);					// 0: not here. Waits if it is just being read
XRCORE_API void		xr_ahead_drop		();								// what nobody has taken
XRCORE_API u32		xr_ahead_bytes		();
extern XRCORE_API u32	xr_ahead_read, xr_ahead_taken, xr_ahead_waited;	// how many files; how long takers waited, in microseconds
