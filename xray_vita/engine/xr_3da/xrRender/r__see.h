#pragma once
// r__see.cpp: leaves out the pieces of the level that were hidden in the last frames
const unsigned	XR_SEE_TESTS	= 256;		// a frame; as in third_party/vitaGL-scene.c
extern int		xr_see_off;
extern bool		xr_see_on;
void			xr_see_forget	();
void			xr_see_collect	();
bool			xr_see_static	(IRender_Visual* V, ShaderElement* sh, float ssa);
void			xr_see_draw		();
extern bool		xr_see_things;				// what moves is being collected for the picture
bool			xr_see_other	(IRender_Visual* V, ShaderElement* sh, float ssa, const Fvector& P, const Fmatrix* M, IRenderable* O, ShaderElement* haze=0);
bool			xr_see_begins	(IRender_Visual* V);	// around the draw of such a piece
void			xr_see_ends		();
void			xr_see_late		();						// after all of them
