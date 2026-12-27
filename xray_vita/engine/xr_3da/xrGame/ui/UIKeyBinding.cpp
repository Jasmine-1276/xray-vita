#include "StdAfx.h"
#include "UIKeyBinding.h"
#include "UIXmlInit.h"
#include "xrUIXmlParser.h"
#include "UIEditKeyBind.h"
#include "UIScrollView.h"
#include "../xr_level_controller.h"
#include "../string_table.h"

CUIKeyBinding::CUIKeyBinding()
{
	for (int i=0; i<3; i++)
		AttachChild		(&m_header[i]);

	AttachChild			(&m_frame);
}

void CUIKeyBinding::InitFromXml(CUIXml& xml_doc, LPCSTR path)
{
	CUIXmlInit::InitWindow		(xml_doc, path, 0, this);
	string256					buf;
	m_scroll_wnd				= xr_new<CUIScrollView>(); m_scroll_wnd->SetAutoDelete(true); AttachChild(m_scroll_wnd);
	CUIXmlInit::InitScrollView	(xml_doc, strconcat(sizeof(buf),buf,path,":scroll_view"),0, m_scroll_wnd);

	CUIXmlInit::InitFrameWindow	(xml_doc, strconcat(sizeof(buf),buf,path,":frame"),		0, &m_frame);
	CUIXmlInit::InitLabel		(xml_doc, strconcat(sizeof(buf),buf,path,":header_1"),	0, &m_header[0]);
	CUIXmlInit::InitLabel		(xml_doc, strconcat(sizeof(buf),buf,path,":header_2"),	0, &m_header[1]);
	CUIXmlInit::InitLabel		(xml_doc, strconcat(sizeof(buf),buf,path,":header_3"),	0, &m_header[2]);

	FillUpList					(xml_doc, path);
}

#include "../../../../platform/include/xr_pad.h"
#include "../../xr_input.h"
#include "../../XR_IOConsole.h"
extern bool	xr_buttons();		// GameFont.cpp
// The button's picture alone; its name only where there is no picture
static LPCSTR	xr_button_text(int i)
{
	return		xr_pad_buttons[i].picture && xr_buttons() ? xr_pad_buttons[i].picture : xr_pad_buttons[i].label;
}
void CUIKeyBinding::FillUpList(CUIXml& xml, LPCSTR path)
{
	const Fvector2	pos		= m_header[1].GetWndPos();
	const float		width	= m_header[2].GetWndPos().x+m_header[2].GetWidth()-pos.x;
	m_header[1].SetWidth	(width);
	m_header[2].Show		(false);
	m_header[1].SetText		("Action");
	string256		buf;
	m_choice				= xr_new<CUIScrollView>(); m_choice->SetAutoDelete(true); AttachChild(m_choice);
	CUIXmlInit::InitScrollView	(xml, strconcat(sizeof(buf),buf,path,":scroll_view"),0, m_choice);
	CGameFont*		font	= NULL;
	const float		height	= 27.f;			// the original's 18 are too low for a finger
	for (int i=0; i<PAD_BUTTONS; i++)
	{
		const char*	group	= i==0 ? "Buttons" : i==6 ? "D-pad" : i==10 ? "Start and Select" : i==12 ? "Back touch panel" : 0;
		if (group)
		{
			CUIStatic*	G	= xr_new<CUIStatic>();
			CUIXmlInit::InitStatic	(xml, strconcat(sizeof(buf),buf,path,":scroll_view:item_group"),0,G);
			G->SetText		(group);
			m_scroll_wnd->AddWindow	(G,true);
		}
		CUIStatic*	S		= xr_new<CUIStatic>();
		CUIXmlInit::InitStatic	(xml, strconcat(sizeof(buf),buf,path,":scroll_view:item_key"),0,S);
		S->SetHeight		(height);
		S->SetVTextAlignment(valCenter);
		S->SetText			(xr_button_text(i));
		m_scroll_wnd->AddWindow	(S,true);
		CUIPadLabel*	R	= xr_new<CUIPadLabel>(this,i,xr_pad_action[i]);	R->SetAutoDelete(true);
		R->Init				(pos.x,0,width-3.f,height);
		R->SetFont			(font = S->GetFont());
		R->Register			(xr_pad_buttons[i].command,"key_binding");
		S->AttachChild		(R);
		m_rows.push_back	(R);
	}
	for (int i=-1; i<DOES_COUNT; i++)
	{
		CUIPadLabel*	R	= xr_new<CUIPadLabel>(this,-1,u32(i));
		R->Init				(0,0,pos.x+width-3.f,height);
		R->SetFont			(font);
		R->ShowAction		();
		m_choice->AddWindow	(R,true);
		m_choices.push_back	(R);
	}
	xr_chosen				(-1);
}

extern CUIWindow*	xr_dpad_to;		// xr_dpad.cpp: where the D-pad goes on
void CUIKeyBinding::xr_choose(CUIPadLabel* row)
{
	m_row					= row;
	m_header[0].SetText		(xr_button_text(row->m_button));
	m_header[1].SetText		("Choose an action");
	for (u32 i=0; i<m_choices.size(); i++)
	{
		const bool	now		= m_choices[i]->m_action==row->m_action;
		m_choices[i]->SetTextColor(now ? color_rgba(255,153,68,255) : color_rgba(215,215,215,255));
		if (now)	xr_dpad_to	= m_choices[i];
	}
	m_scroll_wnd->Show		(false);
	m_choice->Show			(true);
	m_choice->ScrollToBegin	();
}

// Another button that did this gets what this one did, so nothing is lost by accident. The game's menu always stays on some button
void CUIKeyBinding::xr_chosen(int action)
{
	LPCSTR			note	= "Action";
	if (action>=0 && m_row)
	{
		CUIPadLabel*	other = 0;
		bool		menu	= m_row->m_action!=DOES_MENU;
		for (u32 i=0; i<m_rows.size(); i++)	if (m_rows[i]!=m_row)
		{
			if (action!=DOES_NONE && int(m_rows[i]->m_action)==action)	other = m_rows[i];
			if (m_rows[i]->m_action==DOES_MENU)	menu = true;
		}
		if (action!=DOES_MENU && !menu && !other)	note = "Put \"Game menu\" on another button first";
		else
		{
			if (other)		{ other->m_action = m_row->m_action; other->ShowAction(); }
			m_row->m_action	= action;
			m_row->ShowAction();
		}
	}
	if (m_row)				xr_dpad_to = m_row;
	m_row					= NULL;
	m_header[0].SetText		("Button");
	m_header[1].SetText		(note);
	m_choice->Show			(false);
	m_scroll_wnd->Show		(true);
}

bool CUIKeyBinding::OnKeyboard(int dik, EUIMessages keyboard_action)
{
	if (dik==DIK_ESCAPE && keyboard_action==WINDOW_KEY_PRESSED && IsShown() && m_row)	{ xr_chosen(-1); return true; }
	return					CUIWindow::OnKeyboard(dik,keyboard_action);
}

void CUIPadLabel::Init(float x, float y, float width, float height)
{
	CUILabel::Init			(x,y,width,height);
	InitTexture				("ui_options_string");
	SetVTextAlignment		(valCenter);
	SetTextColor			(color_rgba(215,215,215,255));
	SetTextPosX				(6.f);
}
void CUIPadLabel::ShowAction()		{ SetText(m_action==u32(-1) ? "Back" : xr_pad_acts[m_action].label); }
void CUIPadLabel::SetCurrentValue()	{ if (m_owner->m_row) m_owner->xr_chosen(-1); m_action = xr_pad_action[m_button]; ShowAction(); }
bool CUIPadLabel::IsChanged()		{ return m_action!=xr_pad_action[m_button]; }
void CUIPadLabel::SaveValue()
{
	string128		line;
	sprintf_s				(line,"%s %s",xr_pad_buttons[m_button].command,xr_pad_acts[m_action].token);
	Console->Execute		(line);
}
void CUIPadLabel::Update()			{ CUILabel::Update(); m_bTextureAvailable = m_bCursorOverWindow; }
bool CUIPadLabel::OnMouseDown(int mouse_btn)
{
	if (mouse_btn!=MOUSE_1 || !m_bCursorOverWindow)	return CUILabel::OnMouseDown(mouse_btn);
	if (m_button<0)			m_owner->xr_chosen(int(m_action));
	else					m_owner->xr_choose(this);
	return					true;
}

#ifdef DEBUG
void CUIKeyBinding::CheckStructure(CUIXml& xml_doc)
{
	bool first = true;
	CUIStatic*	pItem = false;
	
	for (int i=0; true; i++)
	{
		LPCSTR action_name = actions[i].action_name;
		if (action_name)
		{
			if (IsActionExist(action_name, xml_doc))
				continue;
			else
			{
				if (first)
				{
					pItem					= xr_new<CUIStatic>();
					pItem->SetWndPos		(Fvector2().set(0,0));
					pItem->SetWndSize		(Fvector2().set(m_scroll_wnd->GetWndSize().x,20.0f));
					pItem->SetText			("NEXT ITEMS NOT DESCRIBED IN COMMAND DESC LIST");
					m_scroll_wnd->AttachChild(pItem);
					first					= false;
				}

				pItem						= xr_new<CUIStatic>();
				pItem->SetWndPos			(Fvector2().set(0,0));
				pItem->SetWndSize			(Fvector2().set(m_scroll_wnd->GetWndSize().x,20.0f));
				pItem->SetText				(action_name);
				m_scroll_wnd->AttachChild	(pItem);
			}
		}
		else
			break;				
	}
}

bool CUIKeyBinding::IsActionExist(LPCSTR action, CUIXml& xml_doc)
{
	bool ret = false;
	int groupsCount = xml_doc.GetNodesNum("",0,"group");

	for (int i = 0; i<groupsCount; i++){
		// add group items
		int commandsCount = xml_doc.GetNodesNum("group",i,"command");
		XML_NODE* tab_node = xml_doc.NavigateToNode("group",i);
		xml_doc.SetLocalRoot(tab_node);

		for (int j = 0; j<commandsCount; j++){
			// first field of list item
			shared_str command_id = xml_doc.ReadAttrib("command",j,"exe");
			if (0 == xr_strcmp(action, *command_id))
			{
				ret = true;
				break;
			}
		}
		xml_doc.SetLocalRoot(xml_doc.GetRoot());
		if (ret)
			break;
	}
	return ret;
}
#endif
