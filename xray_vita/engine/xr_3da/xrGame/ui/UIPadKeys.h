#pragma once
#include "UIDialogWnd.h"
#include "UIFrameWindow.h"
#include "UI3tButton.h"

class CUICustomEdit;
// Letters to choose with the D-pad, the arrow or a finger, for a text field (names of saved games). The system's own keyboard is a dialog, and GameOS has none.
// Everything on it is the game's: its buttons, a frame and its font.
class CUIPadKeys : public CUIDialogWnd
{
	typedef CUIDialogWnd	inherited;
	enum					{ ROWS = 4, COLUMNS = 10, LETTERS = ROWS*COLUMNS, SPACE = LETTERS, ERASE, DONE, KEYS };
	CUIFrameWindow			m_frame;
	CUI3tButton				m_keys[KEYS];
	CUICustomEdit*			m_edit;
			void			place			(int key, float x, float y, float width, LPCSTR text);
			void			close			();
public:
							CUIPadKeys		();
	static	void			open			(CUICustomEdit* edit);	// beside that field, in front of its window
	static	void			gone			(CUICustomEdit* edit);	// the field is being deleted
	virtual void			SendMessage		(CUIWindow* w, s16 msg, void* data = 0);
	virtual bool			OnKeyboard		(int dik, EUIMessages action);
};
