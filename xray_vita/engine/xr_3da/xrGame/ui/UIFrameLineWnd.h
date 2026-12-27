#pragma once

#include "UIFrameLine.h"
#include "UIWindow.h"
#include "UIStatic.h"

class CUIFrameLineWnd: public CUIWindow
{
	typedef CUIWindow inherited;
public:
	CUIFrameLineWnd();
	virtual void Init(float x, float y, float width, float height);
	virtual void Init(LPCSTR base_name, float x, float y, float width, float height, bool horizontal = true);
	virtual void InitTexture(LPCSTR tex_name, bool horizontal = true);
	virtual void Draw();
	virtual void SetWidth(float width);
	virtual void SetHeight(float height);
	virtual void SetOrientation(bool horizontal);
			float GetTextureHeight();
	void SetColor(u32 cl);

	// Also we can display textual caption on the frame
	CUIStatic		UITitleText;
	CUIStatic*		GetTitleStatic(){return &UITitleText;};

protected:
	bool			bHorizontal;
	bool			m_bTextureAvailable;
	float			m_line_down = 0.f;		// XR_PORT: a list's highlight in the middle of a row higher than it
	CUIFrameLine	UIFrameLine;	
};
