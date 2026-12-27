// Vita port: a sound or mark of a contact with the level, noted on another thread and made later (Physics.cpp)
#pragma once
typedef void			xr_effect			(CDB::TRI* T, dContactGeom* c);
struct xr_effect_call	{ xr_effect* f; CDB::TRI* T; dContactGeom c; };
void					xr_level_note		(dGeomID mesh, xr_vector<xr_effect_call>* to);	// dTriList.cpp; 0: make them at once
