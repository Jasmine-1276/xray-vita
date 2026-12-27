// The console's D-pad (platform/src/input_port.cpp calls xr_controls before the buttons become keys):
// up: weapon wheel, right: utility wheel (healing, flashlight, firing mode). The right stick points, letting the button go with the stick held selects.
// Choosing the weapon in hand puts it away, as its number key does on the PC.
// down: sprint, while moving; it ends crouching. Circle: crouch at once, held 0.25 s: low crouch; both stay. Pressed while down: up.
// These are the buttons at first: "Controls" in the options gives them other things to do (platform/include/xr_pad.h).
// Back touch panel while aiming: its left and right half lean.
// Order, places, sizes and colours are those of the Enhanced Edition (its wheel_menu_16.xml and what its program does with it): seven segments, the
// first below the right, then clockwise; only pictures in them, nothing in an empty one; a line of text at the bottom. Orange: pointed at, teal: in use.
// Its art is there if the player has made gamedata.dbv out of it (cordon_converter --enhanced). Without it: no segments, words for what that art shows
// (bolts, binoculars, empty hands, flashlight; the user's wish), and the inventory's icons for the rest.
#include "pch_script.h"
#include "Actor.h"
#include "Inventory.h"
#include "inventory_item.h"
#include "WeaponMagazined.h"
#include "HUDManager.h"
#include "ui_base.h"
#include "Level.h"
#include "xr_level_controller.h"
#include "ui/UIInventoryUtilities.h"
#include "../GameFont.h"
#include "ActorCondition.h"
#include "CustomOutfit.h"
#include "Torch.h"
#include <dinput.h>
#include "../../../platform/include/xr_pad.h"

int			xr_back_deadzone	= 15;		// "g_back_deadzone", used in app/game_main.cpp

namespace {
enum { HANDS = -2, HEAL = -3, FOOD = -4 };			// cmd: not keys
struct sector { const char* label; int cmd; int slot; const char* section; };		// slot: weapons, section: what is used up
const sector	weapons[]	= {
	{"Bolts",kWPN_6,BOLT_SLOT,0}, {"Binoculars",kWPN_5,APPARATUS_SLOT,0}, {"Empty hands",HANDS,-1,0}, {"Knife",kWPN_1,KNIFE_SLOT,0},
	{"Pistol",kWPN_2,PISTOL_SLOT,0}, {"Rifle",kWPN_3,RIFLE_SLOT,0}, {"Grenades",kWPN_4,GRENADE_SLOT,0} };
const sector	utility[]	= {
	{"Night vision",kNIGHT_VISION,-1,0}, {"Firing mode",kWPN_FIREMODE_NEXT,-1,0}, {"Flashlight",kTORCH,-1,0}, {"Energy drink",0,-1,"energy_drink"},
	{"Healing",HEAL,-1,0}, {"Antirad",0,-1,"antirad"}, {"Food",FOOD,-1,0} };
const float		first_angle	= .48f, gap = .035f;		// where the first segment begins, clockwise from the right, and what lies between two
int			wheel;				// 0: none, 1: weapons, 2: utility
int			pointed	= -1;
bool		stick_held;			// a wheel has closed and the stick is not back yet: the camera must not jump
float		pressed, sprint_until;
bool		sprint_done;
int			circle;				// crouch's button. 0: not pressed, 1: pressed while up, 2: pressed while down, 3: pressed in a menu, does nothing here
float		sprint_wanted;		// until then: sprint as soon as the actor stands
int			posture;			// 0: up, 1: crouch, 2: low
u32			last_actor;

const sector*	sectors		(int& n)	{ n = wheel==1?int(sizeof weapons/sizeof *weapons):int(sizeof utility/sizeof *utility); return wheel==1?weapons:utility; }
CWeaponMagazined* gun		()						// in the hand
{
	const u32		slot	= Actor()->inventory().GetActiveSlot();
	PIItem			I		= slot==PISTOL_SLOT || slot==RIFLE_SLOT?Actor()->inventory().ActiveItem():0;
	return			I?smart_cast<CWeaponMagazined*>(I):0;
}
bool		has_modes		()						{ CWeaponMagazined* W = gun(); return W && W->HasFireModes() && W->xr_modes()>1; }
PIItem		carried			(const char* section)	{ return Actor()->inventory().GetAny(section); }
// Of things that do the same more or less strongly, weakest first: the weakest that is enough, else the strongest there is
PIItem		enough			(const char* const* sections, int n, const char* effect, float need)
{
	PIItem			best	= 0;
	for (int k=0; k<n; k++)	if (PIItem I = carried(sections[k]))	{ best = I; if (pSettings->r_float(sections[k],effect)>=need) break; }
	return					best;
}
// What fits the wounds best. Bleeding without much harm: a bandage. Else the smallest medkit that makes up for the harm. Of the two that heal all,
// the army's stops the bleeding, the scientists' takes the radiation away. What is not there is replaced by the next best.
PIItem		healing			()
{
	CActorCondition&	C	= Actor()->conditions();
	const float		need	= 1.f-C.GetHealth();
	const bool		bleeds	= C.BleedingSpeed()>0.f;
	PIItem			bandage	= carried("bandage");
	if (bleeds && bandage && need<.5f*pSettings->r_float("medkit","eat_health"))	return bandage;
	static const char* const	kits[2][3] = {{"medkit","medkit_army","medkit_scientic"},{"medkit","medkit_scientic","medkit_army"}};
	PIItem			kit		= enough(kits[!bleeds && C.GetRadiation()>.05f],3,"eat_health",need);
	return					kit?kit:bandage;
}
PIItem		food			()
{
	static const char* const	all[] = {"bread","kolbasa","conserva"};
	return					enough(all,3,"eat_satiety",1.f-Actor()->conditions().GetSatiety());
}
CTorch*		torch			()	{ PIItem I = Actor()->inventory().ItemFromSlot(TORCH_SLOT); return I?smart_cast<CTorch*>(I):0; }
PIItem		item			(const sector& s)
{
	if (s.slot>=0)			return Actor()->inventory().ItemFromSlot(s.slot);
	if (s.cmd==kTORCH)		return Actor()->inventory().ItemFromSlot(TORCH_SLOT);
	if (s.cmd==HANDS)		return 0;
	if (s.cmd==HEAL)		return healing();
	if (s.cmd==FOOD)		return food();
	if (s.cmd==kNIGHT_VISION)	{		// it is part of some suits
		PIItem		I		= Actor()->inventory().ItemFromSlot(OUTFIT_SLOT);
		CCustomOutfit*	O	= I?smart_cast<CCustomOutfit*>(I):0;
		return				O && O->m_NightVisionSect.size() && torch()?I:0;
	}
	if (s.cmd==kWPN_FIREMODE_NEXT)	{ CWeaponMagazined* W = gun(); return W?smart_cast<PIItem>(W):0; }
	return					Actor()->inventory().GetAny(s.section);
}
void		choose			(const sector& s)
{
	if (s.cmd==HANDS)		{ Actor()->inventory().Activate(NO_ACTIVE_SLOT); return; }
	PIItem			I		= item(s);
	if (!I || (s.cmd==kWPN_FIREMODE_NEXT && !has_modes()))	return;
	if (s.cmd>0)			{ Actor()->IR_OnKeyboardPress(s.cmd); return; }
	Actor()->inventory().Eat(I);
}
}
// True: a wheel is open, the right stick does not turn the camera
extern bool	g_bDisableAllInput;
bool		xr_controls		(const xr_pad& pad, unsigned down, bool menu, bool* key, float now)
{
	CActor*			A		= g_pGameLevel?smart_cast<CActor*>(Level().CurrentEntity()):0;
	if (!A || !A->g_Alive())	{ wheel = 0; pointed = -1; posture = 0; circle = 3; sprint_done = true; return false; }
	if (A->ID()!=last_actor)	{ last_actor = A->ID(); posture = 0; }
	if (menu || g_bDisableAllInput)	{ wheel = 0; pointed = -1; circle = 3; sprint_done = true; return false; }
	// Wheels
	const unsigned	button	= xr_pad_bits(wheel==1?DOES_WEAPONS:DOES_UTILITY);
	if (wheel)	{
		int			n;		const sector* S = sectors(n);
		const float	length	= _sqrt(pad.rx*pad.rx+pad.ry*pad.ry);
		if (length>.5f)		pointed = iFloor((atan2f(pad.ry,pad.rx)+PI_MUL_2-first_angle)/PI_MUL_2*n)%n;
		else				pointed = -1;
		if (!(down&button))	{ if (pointed>=0) { choose(S[pointed]); stick_held = true; } wheel = 0; pointed = -1; }
	} else if (down&xr_pad_bits(DOES_WEAPONS))	wheel = 1;
	else if (down&xr_pad_bits(DOES_UTILITY))	wheel = 2;
	// What a wheel has, straight on a button
	static unsigned	last;
	static const struct { int action; const sector* what; }	straight[] = {{DOES_HANDS,weapons+2},{DOES_ENERGY,utility+3},{DOES_HEAL,utility+4},{DOES_ANTIRAD,utility+5},{DOES_FOOD,utility+6}};
	for (int i=0; i<5; i++)	if (down&~last&xr_pad_bits(straight[i].action))	choose(*straight[i].what);
	last					= down;
	// Sprint, once for each press, as soon as the actor moves. Crouching ends with it, and the actor has to be up before he can run
	const bool		moving	= pad.lx*pad.lx+pad.ly*pad.ly>.35f*.35f, low = (A->xr_moves()&mcCrouch)!=0;
	if (!(down&xr_pad_bits(DOES_SPRINT)))	sprint_done = false;
	else if (!sprint_done)
	{
		if (posture || low)	{ posture = 0; sprint_wanted = now+1.5f; sprint_done = true; }
		else if (moving)	{ sprint_done = true; sprint_until = now+.05f; }
	}
	if (now<sprint_wanted && moving && !low && !posture)	{ sprint_wanted = 0.f; sprint_until = now+.05f; }
	if (now<sprint_until)	key[DIK_X] = true;
	// Crouch at once, low after 0.25 s; pressed while down, for however long: up
	if (!(down&xr_pad_bits(DOES_CROUCH)))	circle = 0;
	else if (!circle)		{ circle = posture?2:1; posture = posture?0:1; pressed = now; sprint_wanted = 0.f; }
	else if (circle==1 && posture && now-pressed>=.25f)	posture = 2;
	key[DIK_LCONTROL]		= false;
	if (posture)			key[DIK_LCONTROL] = true;
	if (posture==2)			key[DIK_LSHIFT] = true;
	// Leaning
	const unsigned	panel	= A->IsZoomAimingMode()?0:PAD_BACK_LEFT|PAD_BACK_RIGHT;		// the panel leans only while aiming, buttons always
	const bool		left	= (down&~panel&xr_pad_bits(DOES_LEAN_L))!=0, right = (down&~panel&xr_pad_bits(DOES_LEAN_R))!=0;
	if (left!=right)		key[left?DIK_Q:DIK_E] = true;
	if (stick_held && pad.rx*pad.rx+pad.ry*pad.ry<.3f*.3f)	stick_held = false;
	return					wheel!=0 || stick_held;
}
namespace {
bool		in_use			(const sector& s)
{
	if (s.cmd==HANDS)		return Actor()->inventory().GetActiveSlot()==NO_ACTIVE_SLOT;
	if (s.slot>=0)			return Actor()->inventory().GetActiveSlot()==u32(s.slot);
	CTorch*			T		= s.cmd==kTORCH || s.cmd==kNIGHT_VISION?torch():0;
	return					T && (s.cmd==kTORCH?T->xr_shines():T->xr_night_vision());
}
struct corner { float x, y, u, v; };			// screen and texture pixels; left top, right top, right bottom, left bottom
struct quads
{
	ref_geom		geom;
	void			draw	(ref_shader& shader, const corner* c, int n, const u32* colour)
	{
		if (!geom)			geom.create	(FVF::F_TL,RCache.Vertex.Buffer(),RCache.QuadIB);
		RCache.set_Shader	(shader);
		CTexture*	T		= RCache.get_ActiveTexture(0);
		const float	w = float(T->get_Width()), h = float(T->get_Height());
		u32			at;		FVF::TL* v = (FVF::TL*)RCache.Vertex.Lock(n*4,geom.stride(),at);
		static const int	order[4] = {3,0,2,1};
		for (int k=0; k<n; k++)	for (int j=0; j<4; j++)	{ const corner& p = c[k*4+order[j]]; v->set(p.x,p.y,colour[k],p.u/w,p.v/h); v++; }
		RCache.Vertex.Unlock	(n*4,geom.stride());
		RCache.set_Geometry	(geom);
		RCache.Render		(D3DPT_TRIANGLELIST,at,0,n*4,0,n*2);
	}
};
}
bool		xr_buttons		();						// GameFont.cpp
static const float	larger	= 1.3f;				// the pictures against the Enhanced Edition's, which are too small on this screen. There they are also a third see-through
void		xr_wheel_draw	()						// HUDManager.cpp
{
	if (!wheel || !Actor())	return;
	static quads&	Q		= *xr_new<quads>();			// never freed: at the program's end the renderer goes first
	static ref_shader&	art	= *xr_new<ref_shader>();
	static ref_shader&	things	= *xr_new<ref_shader>();	// the bolt and the sign for empty hands
	static int		there	= -1;
	if (there<0)	{
		string_path	f;
		there				= FS.exist(f,"$game_textures$","ui\\ui_vita_wheel",".dds") && FS.exist(f,"$game_textures$","ui\\ui_vita_items",".dds")?1:0;
		if (there)	{ art.create("hud\\default","ui\\ui_vita_wheel"); things.create("hud\\default","ui\\ui_vita_items"); }
	}
	CGameFont*		F		= HUD().Font().pFontGraffiti22Russian;
	F->SetAligment			(CGameFont::alCenter);
	int				n;		const sector* S = sectors(n);
	const float		H		= float(Device.dwHeight), cx = Device.dwWidth*.5f, cy = H*.5f;
	const float		outer	= H*(.5f-.09f), step = PI_MUL_2/n;
	PIItem			I[8];
	for (int k=0; k<n; k++)	I[k] = item(S[k]);
	if (there)	{
		// A square picture for each: its side and how far its middle is from the wheel's, of 768 lines
		const float	side	= 614.4f*sinf(PI/n), away = (367.2f-side*.5f)*H/768.f, scale = side*H/768.f/256.f;
		corner		c[4*9];	u32 colours[9];
		int			m		= 0;
		for (int k=0; k<=n; k++)	{						// all of them, then the light on the one pointed at
			const int	which = k<n?k:pointed;
			if (k==n && (which<0 || (!I[which] && S[which].cmd!=HANDS)))	break;
			const float	angle = step*(which+1), s = sinf(angle), o = cosf(angle);
			const float	u0 = k==n?256.f:0.f, v0 = in_use(S[which])?256.f:0.f;
			static const float	ex[] = {1,255,255,1}, ey[] = {40,40,214,214};
			for (int j=0; j<4; j++)	{
				const float	x = (ex[j]-128.f)*scale, y = away-(ey[j]-128.f)*scale;	// along the rim, outwards
				c[m*4+j].x	= cx+y*o-x*s;	c[m*4+j].y = cy+y*s+x*o;
				c[m*4+j].u	= u0+ex[j];		c[m*4+j].v = v0+ey[j];
			}
			colours[m++]	= color_rgba(255,255,255,255);
		}
		Q.draw				(art,c,m,colours);
	}
	string256		text;
	bool			lamp	= false;						// an older package of the art has no picture of it
	if (there)		{ RCache.set_Shader(things); lamp = RCache.get_ActiveTexture(0)->get_Height()>=256; }
	for (int k=0; k<n; k++)	{
		const bool	hands	= S[k].cmd==HANDS;
		if (!I[k] && !hands)	continue;
		const float	angle	= first_angle+(step-gap)*.5f+step*k, far_off = outer*.56f+H/12.f;
		float		x		= cx+cosf(angle)*far_off, y = cy+sinf(angle)*far_off;
		const bool	blocked	= S[k].slot>=0 && Actor()->inventory().m_slots[S[k].slot].IsBlocked();
		const bool	grey	= S[k].cmd==kWPN_FIREMODE_NEXT && !has_modes();		// the weapon can only fire one way
		const u32	white	= grey?color_rgba(150,150,150,0xb0):color_rgba(255,255,255,blocked?0x80:0xff);
		const bool	bolt	= S[k].slot==BOLT_SLOT;
		// The way of firing shows the weapon in the hand (the user's wish). Without the art, bolts, binoculars and empty hands are words. That of its lamp shows night vision
		// goggles, so it stands for those here. The lamp's own came from the user and is with the art; without that it is a word
		if ((S[k].cmd==kTORCH && !lamp) || (!there && (bolt || hands || S[k].slot==APPARATUS_SLOT)))	{
			for (int j=0; j<2; j++)	{						// with a shadow: there may be no segment behind it
				F->SetColor	(j?white:color_rgba(0,0,0,200));
				F->OutSet	(x+(j?0.f:1.f),y-F->CurrentHeight_()*.5f+(j?0.f:1.f));
				F->OutNext	("%s",S[k].label);
			}
			continue;
		}
		// All from the inventory's pictures, but for the two that the original does not have
		float		l, t, pw, ph;							// in the texture
		const bool	torch_there	= S[k].cmd==kTORCH, enhanced = bolt || hands || torch_there;
		if (torch_there)	{ l = 0; t = 128; pw = 64; ph = 40; }
		else if (hands)		{ l = 128; t = 0; pw = ph = 100; }
		else if (bolt)		{ l = t = 0; pw = ph = 64; }
		else	{
			PIItem	P		= S[k].cmd==kNIGHT_VISION?Actor()->inventory().ItemFromSlot(TORCH_SLOT):I[k];
			l = float(P->GetXPos()*INV_GRID_WIDTH);				t = float(P->GetYPos()*INV_GRID_HEIGHT);
			pw = float(P->GetGridWidth()*INV_GRID_WIDTH);		ph = float(P->GetGridHeight()*INV_GRID_HEIGHT);
		}
		const float	r = l+pw, b = t+ph;
		float		w		= outer/(bolt?7.f:3.5f)*(!enhanced && pw<=float(INV_GRID_WIDTH)?.6f:1.f)*.5f*larger;
		if (torch_there)	{ w = 32.f*H/544.f; x = floorf(x); y = floorf(y); }			// made for this size, dot for dot
		const float	h		= w*ph/pw;
		const corner	i[4] = {{x-w,y-h,l,t},{x+w,y-h,r,t},{x+w,y+h,r,b},{x-w,y+h,l,b}};
		ref_shader	icons	= enhanced?things:InventoryUtilities::GetEquipmentIconsShader();
		Q.draw				(icons,i,1,&white);
	}
	// The line at the bottom: the name of what is pointed at, and how much of it there is
	text[0]					= 0;
	if (pointed>=0 && pointed<n && (I[pointed] || S[pointed].cmd==HANDS))	{
		const sector&	P	= S[pointed];
		if (P.slot>=0)		strcpy_s(text,I[pointed]->NameShort());
		else if (P.cmd>0 || P.cmd==HANDS)	strcpy_s(text,P.label);
		else	{
			const u32	many	= Actor()->inventory().dwfGetSameItemCount(*I[pointed]->object().cNameSect(),true);
			sprintf_s		(text,many>1?"%s x%d":"%s",I[pointed]->NameShort(),many);
		}
	}
	const float		ly		= H*745.f/768.f-F->CurrentHeight_()*.5f;
	for (int j=0; j<2; j++)	{								// with a shadow, to be read on bright ground
		F->SetColor			(j?color_rgba(255,255,255,255):color_rgba(0,0,0,200));
		F->OutSet			(cx+(j?0.f:1.f),ly+(j?0.f:1.f));
		F->OutNext			("%s",text);
	}
	F->SetAligment			(CGameFont::alLeft);
}
