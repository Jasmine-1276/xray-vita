#pragma once
// r__level.cpp: the level's pieces are drawn on the drawing thread
#include "r__dsgraph_types.h"
struct xr_level_test	{ IRender_Visual* V; ShaderElement* sh; float ssa; u32 at; };	// at: its number in the set
bool			xr_level_give	(R_dsgraph::mapNormalVS& map);
void			xr_level_forget	();
void			xr_level_drain	();
void			xr_level_seen	(IRender_Visual* V, float ssa);		// it goes into the lists
u32				xr_see_give		(xr_vector<xr_level_test>& to);		// r__see.cpp: the tests that are due, and their set
