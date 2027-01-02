#include "StdAfx.h"
#include <dinput.h>
#include "UIPadKeys.h"
#include "UICustomEdit.h"
#include "../HUDManager.h"
#include "../UIDialogHolder.h"
#include "../string_table.h"

// What a file's name may hold; the console makes small letters of the others
static const char	letters[]	= "1234567890" "qwertyuiop" "asdfghjkl-" "zxcvbnm_+=";
static const float	WIDE = 42.f, HIGH = 32.f, EDGE = 18.f, BUTTON = 119.f, APART = 14.f;
extern CUIWindow*	xr_dpad_to;		// xr_dpad.cpp: where the D-pad goes on
static CUIPadKeys*	keys;						// made when it is first needed

CUIPadKeys::CUIPadKeys		() : m_edit(0)
{
	const float	width		= COLUMNS*WIDE+2*EDGE, height = (ROWS+1)*HIGH+APART+2*EDGE;
	CUIDialogWnd::Init		(0,0,width,height);
	m_bWorkInPause			= true;
	AttachChild				(&m_frame);
	m_frame.Init			(0,0,width,height);
	m_frame.InitTexture		("ui_tablist_textbox");
	for (int i=0; i<LETTERS; i++)
	{
		const char	text[2]	= {letters[i],0};
		place				(i,EDGE+(i%COLUMNS)*WIDE,EDGE+(i/COLUMNS)*HIGH,WIDE,text);
	}
	const float	part		= COLUMNS*WIDE/3.f, at = EDGE+(part-BUTTON)/2.f, low = EDGE+ROWS*HIGH+APART;	// apart, or the D-pad goes from one of them to a letter above
	place					(SPACE,at,low,BUTTON,"Space");
	place					(ERASE,at+part,low,BUTTON,*CStringTable().translate("ui_mm_delete"));
	place					(DONE,at+2*part,low,BUTTON,*CStringTable().translate("ui_st_btn_ok"));
}
void	CUIPadKeys::place	(int key, float x, float y, float width, LPCSTR text)
{
	CUI3tButton&	K		= m_keys[key];
	AttachChild				(&K);
	K.Init					(x+1.f,y+1.f,width-2.f,HIGH-2.f);
	if (key>=LETTERS)		K.InitTexture("ui_button_ordinary");		// a picture of one width, which a letter has no room for
	K.SetFont				(UI()->Font()->pFontLetterica18Russian);
	K.SetTextAlignment		(CGameFont::alCenter);
	K.SetVTextAlignment		(valCenter);
	K.SetTextColor			(color_argb(255,216,186,140));
	K.SetTextColorT			(color_argb(255,255,255,255));
	K.SetText				(text);
	K.SetMessageTarget		(this);
}
void	CUIPadKeys::open	(CUICustomEdit* edit)
{
	CUIDialogWnd*	D		= 0;
	for (CUIWindow* w=edit; w; w=w->GetParent())	if (CUIDialogWnd* d = smart_cast<CUIDialogWnd*>(w))	D = d;
	if (!D || !D->GetHolder() || (keys && keys->IsShown()))	return;
	if (!keys)				keys = xr_new<CUIPadKeys>();
	Frect			r;		edit->GetAbsoluteRect(r);
	const float	width		= keys->GetWidth(), height = keys->GetHeight();
	float			x		= r.x1, y = r.y2+10.f;
	if (y+height>UI_BASE_HEIGHT)	y = r.y1-10.f-height;
	clamp					(x,0.f,UI_BASE_WIDTH-width);
	clamp					(y,0.f,UI_BASE_HEIGHT-height);
	keys->SetWndPos			(x,y);
	keys->m_edit			= edit;
	edit->CaptureFocus		(true);			// only shows where the next letter goes
	D->GetHolder()->StartStopMenu	(keys,false);
}
void	CUIPadKeys::close	()
{
	if (m_edit)				m_edit->CaptureFocus(false);
	m_edit					= 0;
	if (GetHolder())		GetHolder()->StartStopMenu(this,false);
}
void	CUIPadKeys::gone	(CUICustomEdit* edit)	{ if (keys && keys->m_edit==edit) keys->m_edit = 0; }
void	CUIPadKeys::SendMessage	(CUIWindow* w, s16 msg, void* data)
{
	if (msg!=BUTTON_CLICKED)	{ inherited::SendMessage(w,msg,data); return; }
	const int		key		= int(static_cast<CUI3tButton*>(w)-m_keys);
	if (key==DONE || !m_edit)
	{
		CUIWindow*	top		= m_edit;		// on with the button that saves, by the name the game's script gives it
		while (top && top->GetParent())	top = top->GetParent();
		close				();
		if (CUIWindow* ok = top?top->FindChild("button_ok"):0)	xr_dpad_to = ok;
	}
	else if (key==ERASE)	m_edit->xr_erase();
	else					m_edit->xr_type(key==SPACE?' ':letters[key]);
}
bool	CUIPadKeys::OnKeyboard	(int dik, EUIMessages action)
{
	// When it is let go: the window behind would get that otherwise, and close as well
	if (action==WINDOW_KEY_RELEASED && dik==DIK_ESCAPE)	{ close(); return true; }
	inherited::OnKeyboard	(dik,action);
	return					true;			// nothing for the window behind it
}
