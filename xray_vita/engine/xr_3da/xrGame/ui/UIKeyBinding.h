#pragma once
#include "UIWindow.h"
#include "UILabel.h"
#include "UIListWnd.h"
#include "UIFrameWindow.h"
#include "UIEditBox.h"
#include "UIOptionsItem.h"

class CUIXml;
class CUIScrollView;

// XR_PORT: the console's buttons in place of the keys. A row that can be chosen: a button with what it does, or one of the things it may do
class CUIKeyBinding;
class CUIPadLabel : public CUILabel, public CUIOptionsItem
{
public:
	CUIKeyBinding*	m_owner;
	int				m_button;			// -1: in the list to choose from
	u32				m_action;
					CUIPadLabel		(CUIKeyBinding* owner, int button, u32 action) : m_owner(owner), m_button(button), m_action(action) {}
	virtual void	SetCurrentValue	();
	virtual void	SaveValue		();
	virtual bool	IsChanged		();
	virtual void	Init			(float x, float y, float width, float height);
	virtual void	Update			();
	virtual bool	OnMouseDown		(int mouse_btn);
	void			ShowAction		();
};

class CUIKeyBinding : public CUIWindow 
{
public:
	virtual bool	OnKeyboard				(int dik, EUIMessages keyboard_action);
	void			xr_choose				(CUIPadLabel* row);		// opens the list of what it may do
	void			xr_chosen				(int action);			// -1: nothing changes
	CUIPadLabel*	m_row;
	CUIScrollView*	m_choice;
	xr_vector<CUIPadLabel*>	m_rows, m_choices;
					CUIKeyBinding			();
	void			InitFromXml				(CUIXml& xml_doc, LPCSTR path);
#ifdef DEBUG
	void			CheckStructure			(CUIXml& xml_doc);
	bool			IsActionExist			(LPCSTR action, CUIXml& xml_doc);
#endif
protected:
	void			FillUpList				(CUIXml& xml_doc, LPCSTR path);

	CUILabel		m_header[3];
	CUIFrameWindow	m_frame;
	CUIScrollView*	m_scroll_wnd;
};