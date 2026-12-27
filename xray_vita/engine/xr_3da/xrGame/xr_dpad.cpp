// The D-pad in menus (platform/src/input_port.cpp calls this while the menus' pointer is there): it goes from one thing that can be chosen to the next.
// The pointer is put on it but not drawn (UICursor.cpp), so everything behaves as under the mouse; a frame shows where one is. The stick brings the
// arrow back at that place, a finger ends it as well.
#include "pch_script.h"
#include "UICursor.h"
#include "HUDManager.h"
#include "UI.h"
#include "Level.h"
#include "MainMenu.h"
#include "ui/UIDialogWnd.h"
#include "ui/UIButton.h"
#include "ui/UITrackBar.h"
#include "ui/UIComboBox.h"
#include "ui/UIListBox.h"
#include "ui/UIListBoxItem.h"
#include "ui/UIListWnd.h"
#include "ui/UIScrollBar.h"
#include "ui/UIScrollView.h"
#include "ui/UIDragDropListEx.h"
#include "ui/UICellItem.h"
#include "ui/UICustomEdit.h"
#include "ui/UIEditKeyBind.h"
#include "ui/UIKeyBinding.h"
#include "ui/UIMap.h"
#include "ui/UIMMShniaga.h"

namespace {
enum kind { ENTRY, SLIDER, MAIN };				// MAIN: the main menu's, whose bar shows which it is
struct target { CUIWindow* w; Frect r; CUIWindow* list; bool seen; kind what; };	// list: what scrolls it, seen: in that one's visible part
xr_vector<target>	all;
CUIWindow*			root_now;
struct memory { CUIWindow* root; Fvector2 at; };
memory				before[8];						// where one was in windows that others have covered since
u32					before_next;
Frect				shown;
bool				shown_there, slider;

Fvector2	middle			(const Frect& r)	{ return Fvector2().set((r.x1+r.x2)*.5f,(r.y1+r.y2)*.5f); }
void		add				(CUIWindow* w, const Frect& r, const Frect& clip, CUIWindow* list, kind what)
{
	if (r.x2-r.x1<4.f || r.y2-r.y1<4.f)	return;
	const Fvector2	m		= middle(r);
	target			t		= {w,r,list,m.x>clip.x1 && m.x<clip.x2 && (list?r.y1>clip.y1-2.f && r.y2<clip.y2+2.f:m.y>clip.y1 && m.y<clip.y2),what};
	if (!t.seen && !list)	return;
	all.push_back			(t);
}
Frect		common			(const Frect& a, const Frect& b)	{ Frect r; r.set(_max(a.x1,b.x1),_max(a.y1,b.y1),_min(a.x2,b.x2),_min(a.y2,b.y2)); return r; }
void		gather			(CUIWindow* w, const Frect& clip, CUIWindow* list)
{
	if (!w->IsShown() || !w->IsEnabled())	return;
	Frect			r;		w->GetAbsoluteRect(r);
	if (smart_cast<CUIScrollBar*>(w) || smart_cast<CUICustomMap*>(w))	return;
	if (CUIMMShniaga* M = smart_cast<CUIMMShniaga*>(w))
	{
		const xr_vector<CUIStatic*>&	e = M->xr_entries();
		for (u32 i=0; i<e.size(); i++)	{ e[i]->GetAbsoluteRect(r); add(e[i],r,clip,0,MAIN); }
		return;
	}
	if (CUIComboBox* C = smart_cast<CUIComboBox*>(w))
	{
		if (C->GetListWnd()->IsShown())	gather(C->GetListWnd(),clip,0);
		else				add(w,r,clip,list,ENTRY);
		return;
	}
	if (smart_cast<CUITrackBar*>(w))	{ add(w,r,clip,list,SLIDER); return; }
	if (smart_cast<CUICellItem*>(w) || smart_cast<CUICustomEdit*>(w) || smart_cast<CUIPadLabel*>(w))	{ add(w,r,clip,list,ENTRY); return; }
	if (CUIListWnd* L = smart_cast<CUIListWnd*>(w))
	{
		const int	first	= L->GetListPosition();
		for (int i=0; i<L->GetItemsCount(); i++)
		{
			CUIListItem*	I	= L->GetItem(i);
			Frect	at;		at.set(r.x1,r.y1+(i-first)*L->GetItemHeight(),r.x1+I->GetWidth(),r.y1+(i-first+1)*L->GetItemHeight());
			if (at.y1>r.y1-2.f && at.y2<r.y2+2.f && I->IsShown())	gather(I,common(clip,r),w);
			else			{ target t = {I,at,w,false,ENTRY}; all.push_back(t); }
		}
		return;
	}
	if (smart_cast<CUIButton*>(w) || smart_cast<CUIListBoxItem*>(w) || (list && smart_cast<CUISelectable*>(w)))	add(w,r,clip,list,ENTRY);
	const bool		scrolls	= smart_cast<CUIScrollView*>(w) || smart_cast<CUIDragDropListEx*>(w);
	const Frect		c		= scrolls?common(clip,r):clip;
	for (CUIWindow::WINDOW_LIST_it it=w->GetChildWndList().begin(); it!=w->GetChildWndList().end(); ++it)	gather(*it,c,scrolls?w:list);
}
CUIWindow*	top				()
{
	if (!g_pGamePersistent || !UI())	return 0;
	CUIWindow*		w		= 0;
	if (g_pGamePersistent->m_pMainMenu && MainMenu()->IsActive())	w = MainMenu()->MainInputReceiver();
	else if (g_pGameLevel && g_pGameLevel->pHUD && HUD().GetUI())						w = HUD().GetUI()->MainInputReceiver();
	if (!w)					return 0;
	Frect			screen;	screen.set(0.f,0.f,UI_BASE_WIDTH,UI_BASE_HEIGHT);
	// A list that has opened, or an item's menu, keeps the mouse to itself
	CUIWindow*		inner	= w;
	while (inner->GetMouseCapturer() && inner->GetMouseCapturer()!=inner)	inner = inner->GetMouseCapturer();
	all.clear_not_free		();
	gather					(inner,screen,0);
	if (all.empty() && inner!=w)	gather(inner=w,screen,0);
	return					inner;
}
target*		under			(const Fvector2& p)
{
	target*			best	= 0;
	float			least	= flt_max;
	for (u32 i=0; i<all.size(); i++)
	{
		const Frect&	r	= all[i].r;
		const float	size	= (r.x2-r.x1)*(r.y2-r.y1);
		if (all[i].seen && p.x>=r.x1 && p.x<=r.x2 && p.y>=r.y1 && p.y<=r.y2 && size<least)	{ least = size; best = &all[i]; }
	}
	return					best;
}
float		beside			(float a1, float a2, float b1, float b2)	{ return _max(_max(b1-a2,a1-b2),0.f); }
target*		nearest			(const Fvector2& p)
{
	target*			best	= 0;
	float			least	= flt_max;
	for (u32 i=0; i<all.size(); i++)
	{
		const Frect&	r	= all[i].r;
		const float	d		= _sqr(beside(p.x,p.x,r.x1,r.x2))+_sqr(beside(p.y,p.y,r.y1,r.y2));
		if (all[i].seen && d<least)	{ least = d; best = &all[i]; }
	}
	return					best;
}
target*		first			()
{
	if (all[0].what==MAIN)
	{
		CUIMMShniaga*	M	= 0;
		for (CUIWindow* w=all[0].w; w && !M; w=w->GetParent())	M = smart_cast<CUIMMShniaga*>(w);
		for (u32 i=0; M && i<all.size(); i++)	if (all[i].w==M->xr_selected())	return &all[i];
	}
	target*			best	= 0;
	for (u32 i=0; i<all.size(); i++)
	{
		if (!all[i].seen)	continue;
		CUIListBoxItem*	I	= smart_cast<CUIListBoxItem*>(all[i].w);
		if (I && I->GetSelected())	return &all[i];		// what a list that has just opened stands at
		if (!best || all[i].r.y1<best->r.y1-4.f || (all[i].r.y1<best->r.y1+4.f && all[i].r.x1<best->r.x1))	best = &all[i];
	}
	return					best;
}
// The next one in this direction. Beside the straight way counts three times
target*		next			(const target& from, int right, int down, bool in_list)
{
	const Fvector2	c		= middle(from.r);
	target*			best	= 0;
	float			least	= flt_max;
	for (u32 i=0; i<all.size(); i++)
	{
		target&		t		= all[i];
		if (&t==&from || t.w==from.w || (in_list?t.list!=from.list:!t.seen) || (right && !t.seen))	continue;
		const Fvector2	m	= middle(t.r);
		const float	ahead	= right?(m.x-c.x)*right:(m.y-c.y)*down;
		if (ahead<4.f)		continue;
		const float	gap		= right?(right>0?t.r.x1-from.r.x2:from.r.x1-t.r.x2):(down>0?t.r.y1-from.r.y2:from.r.y1-t.r.y2);
		if (gap<-.5f*(right?_min(t.r.x2-t.r.x1,from.r.x2-from.r.x1):_min(t.r.y2-t.r.y1,from.r.y2-from.r.y1)))	continue;	// it lies over it, not beyond
		const float	aside	= right?beside(from.r.y1,from.r.y2,t.r.y1,t.r.y2):beside(from.r.x1,from.r.x2,t.r.x1,t.r.x2);
		if (right && aside>_max(gap,0.f)*2.f+20.f)	continue;
		const float	off		= right?_abs(m.y-c.y):_abs(m.x-c.x);
		const float	d		= _max(gap,0.f)+3.f*aside+.1f*off;
		if (d<least)		{ least = d; best = &t; }
	}
	return					best;
}
void		reveal			(target& t)
{
	if (t.seen || !t.list)	return;
	if (CUIScrollView* S = smart_cast<CUIScrollView*>(t.list))				S->xr_reveal(t.r);
	else if (CUIDragDropListEx* D = smart_cast<CUIDragDropListEx*>(t.list))	D->xr_reveal(t.r);
	else if (CUIListWnd* L = smart_cast<CUIListWnd*>(t.list))
	{
		Frect		r;		L->GetAbsoluteRect(r);
		const int	rows	= _max(1,iFloor((r.y2-r.y1)/L->GetItemHeight())), i = L->GetListPosition()+iFloor((t.r.y1-r.y1)/L->GetItemHeight()+.5f);
		L->ScrollToPos		(t.r.y1<r.y1?i:i-rows+1);
	}
	t.w->GetAbsoluteRect	(t.r);
}
}
CUIWindow*	xr_dpad_to;					// a list has changed its rows: go on at this one
bool		xr_dpad_slider	()	{ return slider; }
// One step (or none: only looks that something is pointed at). "still": the pointer must not move now. at: where it belongs, in pixels
bool		xr_dpad_frame	(int right, int down, bool still, POINT& at)
{
	shown_there				= false;
	slider					= false;
	CUIWindow*		root	= top();
	if (!root || all.empty())	{ root_now = 0; return false; }
	const float		sx		= Device.dwWidth/UI_BASE_WIDTH, sy = Device.dwHeight/UI_BASE_HEIGHT;
	POINT			p;		GetCursorPos(&p);
	Fvector2		now;	now.set(p.x/sx,p.y/sy);
	target*			t		= under(now);
	static bool		was_dpad;
	static u32		last;
	const bool		goes_on	= was_dpad && last+2>=Device.dwFrame;	// else the arrow or a finger was used until now
	was_dpad = true;		last = Device.dwFrame;
	static Fvector2	stood;
	if (root!=root_now && !still)
	{
		if (goes_on)
		{
			before[before_next++%8] = memory{root_now,stood};
			t				= 0;
			for (int i=0; i<8 && !t; i++)	if (before[i].root==root)	{ t = under(before[i].at); before[i].root = 0; }
			if (!t)			t = first();
			right = down = 0;
		}
		root_now			= root;
	}
	if (xr_dpad_to && !still)
	{
		for (u32 i=0; i<all.size(); i++)	if (all[i].w==xr_dpad_to)	{ t = &all[i]; right = down = 0; }
		xr_dpad_to			= 0;
	}
	if (!t)					{ if (all[0].what==MAIN) t = first(); else { t = nearest(now); right = down = 0; } }
	if (!t)					return false;
	if (right || down)
	{
		CUITrackBar*	S	= smart_cast<CUITrackBar*>(t->w);
		if (right && S)		S->xr_step(right);
		else	{
			target*	n		= t->list?next(*t,right,down,true):0;
			if (!n)			n = next(*t,right,down,false);
			if (n)			t = n;
		}
	}
	reveal					(*t);
	shown					= t->r;
	shown_there				= t->what!=MAIN;
	slider					= t->what==SLIDER;
	stood					= middle(t->r);
	if (still)				{ at = p; return true; }
	at.x					= iFloor(stood.x*sx);
	at.y					= iFloor(stood.y*sy);
	return					true;
}

// Plain coloured quads, corners in pixels: left top, right top, right bottom, left bottom
void		xr_fill			(const Fvector2* c, const u32* colours, int n)
{
	static ref_geom&	geom	= *xr_new<ref_geom>();		// never freed: at the program's end the renderer goes first
	static ref_shader&	shader	= *xr_new<ref_shader>();
	if (!geom)				{ geom.create(FVF::F_TL0uv,RCache.Vertex.Buffer(),RCache.QuadIB); shader.create("hud\\crosshair"); }
	u32				at;
	FVF::TL0uv*		v		= (FVF::TL0uv*)RCache.Vertex.Lock(n*4,geom.stride(),at);
	static const int	order[4] = {3,0,2,1};
	for (int k=0; k<n; k++)	for (int j=0; j<4; j++)	{ const int i = k*4+order[j]; v->set(c[i].x,c[i].y,colours[i]); v++; }
	RCache.Vertex.Unlock	(n*4,geom.stride());
	RCache.set_Shader		(shader);
	RCache.set_Geometry		(geom);
	RCache.Render			(D3DPT_TRIANGLELIST,at,0,n*4,0,n*2);
}
void		xr_dpad_draw	()							// UICursor.cpp, in place of the arrow
{
	if (!shown_there)		return;
	const float		sx		= Device.dwWidth/UI_BASE_WIDTH, sy = Device.dwHeight/UI_BASE_HEIGHT, b = 2.f;
	const float		x1 = floorf(shown.x1*sx)-1.f, y1 = floorf(shown.y1*sy)-1.f, x2 = ceilf(shown.x2*sx)+1.f, y2 = ceilf(shown.y2*sy)+1.f;
	const float		q[4][4]	= {{x1,y1,x2,y1+b},{x1,y2-b,x2,y2},{x1,y1+b,x1+b,y2-b},{x2-b,y1+b,x2,y2-b}};
	Fvector2		c[16];	u32 colours[16];
	for (int k=0; k<4; k++)
	{
		c[k*4].set(q[k][0],q[k][1]);	c[k*4+1].set(q[k][2],q[k][1]);	c[k*4+2].set(q[k][2],q[k][3]);	c[k*4+3].set(q[k][0],q[k][3]);
		for (int j=0; j<4; j++)	colours[k*4+j] = color_rgba(255,153,68,230);	// the wheels' orange
	}
	xr_fill					(c,colours,4);
}
