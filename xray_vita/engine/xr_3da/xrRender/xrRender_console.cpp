#include	"stdafx.h"
#pragma		hdrstop

#include	"xrRender_console.h"

u32			ps_Preset				=	2	;
xr_token							qpreset_token							[ ]={
	{ "Minimum",					0											},
	{ "Low",						1											},
	{ "Default",					2											},
	{ "High",						3											},
	{ "Extreme",					4											},
	{ 0,							0											}
};

// Common
//int		ps_r__Supersample			= 1		;
int			ps_r__LightSleepFrames		= 10	;

float		ps_r__Detail_l_ambient		= 0.9f	;
float		ps_r__Detail_l_aniso		= 0.25f	;
float		ps_r__Detail_density		= 0.3f	;
float		ps_r__Detail_rainbow_hemi	= 0.75f	;

float		ps_r__Tree_w_rot			= 10.0f	;
float		ps_r__Tree_w_speed			= 1.00f	;
float		ps_r__Tree_w_amp			= 0.005f;
Fvector		ps_r__Tree_Wave				= {.1f, .01f, .11f};
float		ps_r__Tree_SBC				= 1.5f	;	// scale bias correct

float		ps_r__WallmarkTTL			= 300.f	;
float		ps_r__WallmarkSHIFT			= 0.0001f;
float		ps_r__WallmarkSHIFT_V		= 0.0001f;

float		ps_r__GLOD_ssa_start		= 256.f	;
float		ps_r__GLOD_ssa_end			=  64.f	;
float		ps_r__LOD					=  1.f	;
//. float		ps_r__LOD_Power				=  1.5f	;
float		ps_r__ssaDISCARD			=  3.5f	;					//RO
float		ps_r__ssaDONTSORT			=  32.f	;					//RO
float		ps_r__ssaHZBvsTEX			=  96.f	;					//RO

int			ps_r__tf_Anisotropic		= 4		;

// R1
float		ps_r1_ssaLOD_A				= 64.f	;
float		ps_r1_ssaLOD_B				= 48.f	;
float		ps_r1_tf_Mipbias			= 0.0f	;
Flags32		ps_r1_flags					= { R1FLAG_DLIGHTS };		// r1-only
float		ps_r1_lmodel_lerp			= 0.1f	;
float		ps_r1_dlights_clip			= 30.f	;
float		ps_r1_pps_u					= 0.f	;
float		ps_r1_pps_v					= 0.f	;

// R1-specific
int			ps_r1_GlowsPerFrame			= 16	;					// r1-only

#ifndef _EDITOR
#include	"../XR_IOConsole.h"
#include	"../xr_ioc_cmd.h"

//-----------------------------------------------------------------------
class CCC_tf_Aniso		: public CCC_Integer
{
public:
	void	apply	()	{
		if (0==HW.pDevice)	return	;
		int	val = *value;	clamp(val,1,16);
		for (u32 i=0; i<HW.Caps.raster.dwStages; i++)
			CHK_DX(HW.pDevice->SetSamplerState( i, D3DSAMP_MAXANISOTROPY, val	));
	}
	CCC_tf_Aniso(LPCSTR N, int*	v) : CCC_Integer(N, v, 1, 16)		{ };
	virtual void Execute	(LPCSTR args)
	{
		CCC_Integer::Execute	(args);
		apply					();
	}
	virtual void	Status	(TStatus& S)
	{	
		CCC_Integer::Status		(S);
		apply					();
	}
};
class CCC_tf_MipBias: public CCC_Float
{
public:
	void	apply	()	{
		if (0==HW.pDevice)	return	;
		for (u32 i=0; i<HW.Caps.raster.dwStages; i++)
			CHK_DX(HW.pDevice->SetSamplerState( i, D3DSAMP_MIPMAPLODBIAS, *((LPDWORD) value)));
	}

	CCC_tf_MipBias(LPCSTR N, float*	v) : CCC_Float(N, v, -0.5f, +0.5f)	{ };
	virtual void Execute(LPCSTR args)
	{
		CCC_Float::Execute	(args);
		apply				();
	}
	virtual void	Status	(TStatus& S)
	{	
		CCC_Float::Status	(S);
		apply				();
	}
};
class CCC_Screenshot : public IConsole_Command
{
public:
	CCC_Screenshot(LPCSTR N) : IConsole_Command(N)  { };
	virtual void Execute(LPCSTR args) {
		string_path	name;	name[0]=0;
		sscanf		(args,"%s",	name);
		LPCSTR		image	= xr_strlen(name)?name:0;
		::Render->Screenshot(IRender_interface::SM_NORMAL,image);
	}
};
class CCC_ModelPoolStat : public IConsole_Command
{
public:
	CCC_ModelPoolStat(LPCSTR N) : IConsole_Command(N)  { bEmptyArgsHandled = TRUE; };
	virtual void Execute(LPCSTR args) {
		RImplementation.Models->dump();
	}
};
//-----------------------------------------------------------------------
class	CCC_Preset		: public CCC_Token
{
public:
	CCC_Preset(LPCSTR N, u32* V, xr_token* T) : CCC_Token(N,V,T)	{}	;

	virtual void	Execute	(LPCSTR args)	{
		CCC_Token::Execute	(args);
		string_path		_cfg;
		string_path		cmd;
		
		switch	(*value)	{
			case 0:		strcpy(_cfg, "rspec_minimum.ltx");	break;
			case 1:		strcpy(_cfg, "rspec_low.ltx");		break;
			case 2:		strcpy(_cfg, "rspec_default.ltx");	break;
			case 3:		strcpy(_cfg, "rspec_high.ltx");		break;
			case 4:		strcpy(_cfg, "rspec_extreme.ltx");	break;
		}
		FS.update_path			(_cfg,"$game_config$",_cfg);
		strconcat				(sizeof(cmd),cmd,"cfg_load", " ", _cfg);
		Console->Execute		(cmd);
	}
};

//-----------------------------------------------------------------------
void		xrRender_initconsole	()
{
	CMD3(CCC_Preset,	"_preset",				&ps_Preset,	qpreset_token	);

// Common
	CMD1(CCC_Screenshot,"screenshot"			);
#ifdef DEBUG
	CMD4(CCC_Integer,	"r__lsleep_frames",		&ps_r__LightSleepFrames,	4,		30		);
	CMD4(CCC_Float,		"r__ssa_glod_start",	&ps_r__GLOD_ssa_start,		128,	512		);
	CMD4(CCC_Float,		"r__ssa_glod_end",		&ps_r__GLOD_ssa_end,		16,		96		);
	CMD4(CCC_Float,		"r__wallmark_shift_pp",	&ps_r__WallmarkSHIFT,		0.0f,	1.f		);
	CMD4(CCC_Float,		"r__wallmark_shift_v",	&ps_r__WallmarkSHIFT_V,		0.0f,	1.f		);
#ifdef XR_PORT
	extern int	xr_marks_most;	// WallmarksEngine.cpp
	CMD4(CCC_Integer,	"r__wallmark_max",		&xr_marks_most,				0,		20000);
#endif
	CMD4(CCC_Float,		"r__wallmark_ttl",		&ps_r__WallmarkTTL,			1.0f,	5.f*60.f);
	CMD1(CCC_ModelPoolStat,"stat_models"		);
#endif // DEBUG
#ifdef XR_PORT
	extern int	xr_hom_on;	// HOM.cpp
	CMD4(CCC_Integer,	"r_hom",				&xr_hom_on,					0,		1		);
#endif

//	CMD4(CCC_Integer,	"r__supersample",		&ps_r__Supersample,			1,		4		);

	Fvector	tw_min,tw_max;
	
#ifdef XR_PORT
	extern float	ps_r__small_static, ps_r__small_moving, ps_r__small_people;
	extern int		ps_r__bone_steps;
	{ extern float	ps_r__bone_pixels; CMD4(CCC_Float, "r__bone_pixels", &ps_r__bone_pixels, 16.f, 400.f); }
	CMD4(CCC_Float,		"r__small_static",		&ps_r__small_static,		0.f,	32.f		);
	CMD4(CCC_Float,		"r__small_moving",		&ps_r__small_moving,		0.f,	32.f		);
	CMD4(CCC_Float,		"r__small_people",		&ps_r__small_people,		0.f,	32.f		);
	extern int		xr_stream_on;
	CMD4(CCC_Integer,	"r_stream",				&xr_stream_on,				0,		1			);
	extern int		xr_ground_near;		// platform/src/d3d9_gl.cpp
	CMD4(CCC_Integer,	"r_ground_near",		&xr_ground_near,			0,		1			);
	CMD4(CCC_Integer,	"r__bone_steps",		&ps_r__bone_steps,			0,		1			);
#endif
	CMD4(CCC_Float,		"r__geometry_lod",		&ps_r__LOD,					0.1f,	1.2f		);
//.	CMD4(CCC_Float,		"r__geometry_lod_pow",	&ps_r__LOD_Power,			0,		2		);

//.	CMD4(CCC_Float,		"r__detail_density",	&ps_r__Detail_density,		.05f,	0.99f	);
	CMD4(CCC_Float,		"r__detail_density",	&ps_r__Detail_density,		.2f,	0.6f	);

#ifdef DEBUG
	CMD4(CCC_Float,		"r__detail_l_ambient",	&ps_r__Detail_l_ambient,	.5f,	.95f	);
	CMD4(CCC_Float,		"r__detail_l_aniso",	&ps_r__Detail_l_aniso,		.1f,	.5f		);

	CMD4(CCC_Float,		"r__d_tree_w_amp",		&ps_r__Tree_w_amp,			.001f,	1.f		);
	CMD4(CCC_Float,		"r__d_tree_w_rot",		&ps_r__Tree_w_rot,			.01f,	100.f	);
	CMD4(CCC_Float,		"r__d_tree_w_speed",	&ps_r__Tree_w_speed,		1.0f,	10.f	);

	tw_min.set			(EPS,EPS,EPS);
	tw_max.set			(2,2,2);
	CMD4(CCC_Vector3,	"r__d_tree_wave",		&ps_r__Tree_Wave,			tw_min, tw_max	);
#endif // DEBUG

	CMD2(CCC_tf_Aniso,	"r__tf_aniso",			&ps_r__tf_Anisotropic		); //	{1..16}

	// R1
#ifdef XR_PORT
	extern int	xr_light_log, xr_light_test;
	{ extern int xr_gl_cut; CMD4(CCC_Integer,"r_view_cut",&xr_gl_cut,0,1); }
	{ extern int xr_light_first; CMD4(CCC_Integer,"r1_light_first",&xr_light_first,0,1); }
	{ extern u32 xr_lamps; static xr_token lamps[] = {{"lamps_full",0},{"lamps_far",1},{"lamps_off",2},{0,0}}; CMD3(CCC_Token,"r1_lamps",&xr_lamps,lamps); }	// LightPPA.cpp
	{ extern int xr_lamp_cut, xr_lamp_log, xr_lamp_glow, xr_lamp_far, xr_lamp_gain; CMD4(CCC_Integer,"r1_lamp_far",&xr_lamp_far,0,100); CMD4(CCC_Integer,"r1_lamp_gain",&xr_lamp_gain,0,1000); CMD4(CCC_Integer,"r1_lamp_glow",&xr_lamp_glow,0,100); CMD4(CCC_Integer,"r1_lamp_cut",&xr_lamp_cut,0,15); CMD4(CCC_Integer,"r1_lamp_log",&xr_lamp_log,0,1000); }	// xrRender_R1/LightPPA.cpp
	CMD4(CCC_Integer,	"r1_light_log",			&xr_light_log,				0,		1000	);
	CMD4(CCC_Integer,	"r1_light_test",		&xr_light_test,				0, 15);
	extern int	xr_shadow_keep, xr_see_others, xr_see_few, xr_light_each;
extern int		xr_see_cut, xr_see_all;
	CMD4(CCC_Integer,	"r1_light_each",		&xr_light_each,				0,		16		);	// xrRender_R1/LightProjector.cpp
	{ extern int xr_level_core; CMD4(CCC_Integer,	"r_level_core",	&xr_level_core,	0,	1	); }	// r__level.cpp: the level is drawn by the drawing thread
	CMD4(CCC_Integer,	"r__see_others",		&xr_see_others,				0,		1		);	// xrRender/r__see.cpp
	CMD4(CCC_Integer,	"r__see_few",			&xr_see_few,				0,		200		);
	CMD4(CCC_Integer,	"r__see_cut",			&xr_see_cut,				0,		1		);	// d3d9_gl.cpp
	CMD4(CCC_Integer,	"r__see_all",			&xr_see_all,				0,		1		);
	extern int	xr_beside_on, xr_bones_ahead, xr_shadow_share, xr_marks_ahead;
	CMD4(CCC_Integer,	"r__marks_ahead",		&xr_marks_ahead,			0,		1		);	// WallmarksEngine.cpp
	{ extern int xr_shadow_late, xr_find_share;
	CMD4(CCC_Integer,	"r1_shadow_late",		&xr_shadow_late,			0,		1		);		// xrRender_R1/LightShadows.cpp
	CMD4(CCC_Integer,	"r__find_share",		&xr_find_share,				0,		1		); }	// xrRender_R1/FStaticRender.cpp
	{ extern ENGINE_API int xr_sector_keep; CMD4(CCC_Integer,"r__sector_keep",&xr_sector_keep,0,2); }	// ISpatial.cpp
	{ extern int xr_sector_share; CMD4(CCC_Integer,"r__sector_share",&xr_sector_share,0,1); }
	{ extern int xr_find_quick; CMD4(CCC_Integer,"r__find_quick",&xr_find_quick,0,3); }	// xrRender_R1/FStaticRender.cpp
	CMD4(CCC_Integer,	"r1_shadow_share",		&xr_shadow_share,			0,		1		);	// xrRender_R1/LightShadows.cpp
	CMD4(CCC_Integer,	"r__bones_ahead",		&xr_bones_ahead,			0,		1		);	// SkeletonRigid.cpp
	CMD4(CCC_Integer,	"r__beside",			&xr_beside_on,				0,		1		);	// grass and the ground under shadows on other cores (platform/src/xr_pool.cpp)
	CMD4(CCC_Integer,	"r1_shadow_keep",		&xr_shadow_keep,			0,		8		);	// xrRender_R1/LightShadows.cpp
#endif
	CMD4(CCC_Float,		"r1_ssa_lod_a",			&ps_r1_ssaLOD_A,			16,		96		);
	CMD4(CCC_Float,		"r1_ssa_lod_b",			&ps_r1_ssaLOD_B,			16,		64		);
	CMD4(CCC_Float,		"r1_lmodel_lerp",		&ps_r1_lmodel_lerp,			0,		0.333f	);
	CMD2(CCC_tf_MipBias,"r1_tf_mipbias",		&ps_r1_tf_Mipbias			);//	{-3 +3}
	CMD3(CCC_Mask,		"r1_dlights",			&ps_r1_flags,				R1FLAG_DLIGHTS	);
	CMD4(CCC_Float,		"r1_dlights_clip",		&ps_r1_dlights_clip,		10.f,	150.f	);
	CMD4(CCC_Float,		"r1_pps_u",				&ps_r1_pps_u,				-1.f,	+1.f	);
	CMD4(CCC_Float,		"r1_pps_v",				&ps_r1_pps_v,				-1.f,	+1.f	);
	CMD4(CCC_Float,		"r1_dlights_clip",		&ps_r1_dlights_clip,		10.f,	150.f	);

	// R1-specific
	CMD4(CCC_Integer,	"r1_glows_per_frame",	&ps_r1_GlowsPerFrame,		2,		32		);

}

void	xrRender_apply_tf		()
{
	Console->Execute	("r__tf_aniso"	);
	Console->Execute	("r1_tf_mipbias");
}

#endif
