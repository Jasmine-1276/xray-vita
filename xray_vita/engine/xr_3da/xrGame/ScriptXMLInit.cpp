#include "pch_script.h"
#include "ScriptXMLInit.h"
#include "ui/UIXmlInit.h"
#include "ui/UITextureMaster.h"
#include "ui/UICheckButton.h" //#include "ui\UI3tButton.h"
#include "ui/UISpinNum.h"
#include "ui/UISpinText.h"
#include "ui/UIComboBox.h"
#include "ui/UIListWnd.h"
#include "ui/UITabControl.h"
#include "ui/UIFrameWindow.h"
#include "ui/UILabel.h"
#include "ui/UIMapList.h"
#include "ui/UIKeyBinding.h"
#include "ui/UIEditBox.h"
#include "ui/UIAnimatedStatic.h"
#include "ui/UITrackBar.h"
#include "ui/UIMapInfo.h"
#include "ui/UIMMShniaga.h"
#include "ui/UIScrollView.h"
#include "ui/UIProgressBar.h"

using namespace luabind;

void _attach_child(CUIWindow* _child, CUIWindow* _parent)
{
	if(!_parent)	return;
	CUIScrollView* _parent_scroll = smart_cast<CUIScrollView*>(_parent);
	if(_parent_scroll)
		_parent_scroll->AddWindow	(_child, true);
	else
		_parent->AttachChild		(_child);
}
CScriptXmlInit::CScriptXmlInit(){

}

CScriptXmlInit::CScriptXmlInit(const CScriptXmlInit&){
	// do nothing
}

CScriptXmlInit& CScriptXmlInit::operator =(const CScriptXmlInit& other){
	// do nothing
	return (*this);
}

void CScriptXmlInit::ParseFile(LPCSTR xml_file){
	m_xml.Init(CONFIG_PATH, UI_PATH, xml_file);
}

void CScriptXmlInit::InitWindow(LPCSTR path, int index, CUIWindow* pWnd){
	CUIXmlInit::InitWindow(m_xml, path, index, pWnd);
}


CUIFrameWindow*	CScriptXmlInit::InitFrame(LPCSTR path, CUIWindow* parent){
	CUIFrameWindow* pWnd = xr_new<CUIFrameWindow>();
	CUIXmlInit::InitFrameWindow(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}


CUIFrameLineWnd* CScriptXmlInit::InitFrameLine(LPCSTR path, CUIWindow* parent){
	CUIFrameLineWnd* pWnd = xr_new<CUIFrameLineWnd>();
	CUIXmlInit::InitFrameLine(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

CUILabel* CScriptXmlInit::InitLabel(LPCSTR path, CUIWindow* parent){
	CUILabel* pWnd = xr_new<CUILabel>();
	CUIXmlInit::InitLabel(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}


CUIEditBox* CScriptXmlInit::InitEditBox(LPCSTR path, CUIWindow* parent){
	CUIEditBox* pWnd = xr_new<CUIEditBox>();
	CUIXmlInit::InitEditBox(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

// The options menu's rows for the deferred renderer and for gamma, contrast and brightness, which this port does not have. The game's own scripts make them and ask them for their
// values, so they are there but hidden, and the rows below take their place.
static bool xr_row_gone(CUIXml& xml, LPCSTR path)		// "tab_video:cap_renderer", or its "list_", "check_", "track_"
{
	LPCSTR			name	= strchr(path,':');
	LPCSTR			row		= name?strchr(name,'_'):NULL;
	if (!row || (strncmp(path,"tab_video:",10) && strncmp(path,"video_adv:",10)))	return false;
	static const char* const	kinds[] = {"list","check","track"};
	for (int i=0; i<3; i++)
	{
		string256			item;
		sprintf_s			(item,"%.*s:%s%s:options_item",int(name-path),path,kinds[i],row);
		if (xml.NavigateToNode(item,0) && CUIXmlInit::xr_setting_gone(xml.ReadAttrib(item,0,"entry","")))	return true;
	}
	return false;
}
static void xr_place_row(CUIXml& xml, LPCSTR path, CUIWindow* pWnd, CUIWindow* parent)
{
	if (xr_row_gone(xml,path))
	{
		pWnd->Show			(false);
		pWnd->Enable		(false);
		if (parent && !strncmp(path,"video_adv:",10))	{ parent->SetHeight(0.f); parent->Show(false); }	// its place in the list: CUIScrollView
	}
	else if (!strncmp(path,"tab_video:",10) && xml.NavigateToNode("tab_video:cap_renderer",0) && xml.NavigateToNode("tab_video:cap_preset",0))
	{
		const float	step	= xml.ReadAttribFlt("tab_video:cap_preset",0,"y")-xml.ReadAttribFlt("tab_video:cap_renderer",0,"y");
		static const char* const	rows[] = {"tab_video:cap_renderer","tab_video:cap_gamma","tab_video:cap_contrast","tab_video:cap_brightness"};
		const float	was		= pWnd->GetWndPos().y;
		int			above	= 0;	// rows that are gone above this one
		for (int i=0; i<4; i++)	if (xml.NavigateToNode(rows[i],0) && xr_row_gone(xml,rows[i]) && was>xml.ReadAttribFlt(rows[i],0,"y"))	above++;
		if (step>0.f)	pWnd->SetWndPos(pWnd->GetWndPos().x,was-step*above);
	}
}

CUIStatic* CScriptXmlInit::InitStatic(LPCSTR path, CUIWindow* parent){
	CUIStatic* pWnd = xr_new<CUIStatic>();
	CUIXmlInit::InitStatic(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
	xr_place_row(m_xml, path, pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

void CScriptXmlInit::InitAutoStaticGroup(LPCSTR path, CUIWindow* pWnd)
{
	CUIXmlInit::InitAutoStaticGroup(m_xml, path, 0, pWnd);
}

CUIStatic* CScriptXmlInit::InitAnimStatic(LPCSTR path, CUIWindow* parent){
	CUIAnimatedStatic* pWnd = xr_new<CUIAnimatedStatic>();
	CUIXmlInit::InitAnimatedStatic(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

CUIScrollView* CScriptXmlInit::InitScrollView(LPCSTR path, CUIWindow* parent){
	CUIScrollView* pWnd = xr_new<CUIScrollView>();
	CUIXmlInit::InitScrollView(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}



CUICheckButton* CScriptXmlInit::InitCheck(LPCSTR path, CUIWindow* parent){
	CUICheckButton* pWnd = xr_new<CUICheckButton>();
	CUIXmlInit::InitCheck(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
	xr_place_row(m_xml, path, pWnd, parent);
	if (!strcmp(path,"tab_gameplay:check_dist") && m_xml.NavigateToNode("tab_gameplay:check_gameos",0))	InitCheck("tab_gameplay:check_gameos",parent);
	if (!strcmp(path,"tab_video:check_fullscreen") && m_xml.NavigateToNode("tab_video:list_lamps",0))	// the lowest row first
	{
		InitStatic		("tab_video:cap_lamps",parent);
		InitComboBox	("tab_video:list_lamps",parent);
	}
	if (!strcmp(path,"tab_video:check_fullscreen") && m_xml.NavigateToNode("tab_video:list_film",0))	// before the row above it, whose open list then lies over this one
	{
		InitStatic		("tab_video:cap_film",parent);
		InitComboBox	("tab_video:list_film",parent);
	}
	if (!strcmp(path,"tab_video:check_fullscreen") && m_xml.NavigateToNode("tab_video:list_shake",0))	// the port's own row, xrXMLParser.cpp
	{
		InitStatic		("tab_video:cap_shake",parent);
		InitComboBox	("tab_video:list_shake",parent);
	}
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

CUISpinNum* CScriptXmlInit::InitSpinNum(LPCSTR path, CUIWindow* parent){
	CUISpinNum* pWnd = xr_new<CUISpinNum>();
	CUIXmlInit::InitSpin(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

CUISpinFlt* CScriptXmlInit::InitSpinFlt(LPCSTR path, CUIWindow* parent){
	CUISpinFlt* pWnd = xr_new<CUISpinFlt>();
	CUIXmlInit::InitSpin(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

CUISpinText* CScriptXmlInit::InitSpinText(LPCSTR path, CUIWindow* parent){
	CUISpinText* pWnd = xr_new<CUISpinText>();
	CUIXmlInit::InitSpin(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

CUIComboBox* CScriptXmlInit::InitComboBox(LPCSTR path, CUIWindow* parent){
	CUIComboBox* pWnd = xr_new<CUIComboBox>();
	CUIXmlInit::InitComboBox(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
	xr_place_row(m_xml, path, pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

CUIButton* CScriptXmlInit::InitButton(LPCSTR path, CUIWindow* parent){
	CUIButton* pWnd = xr_new<CUIButton>();
	CUIXmlInit::InitButton(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}


CUI3tButton* CScriptXmlInit::Init3tButton(LPCSTR path, CUIWindow* parent){
	CUI3tButton* pWnd = xr_new<CUI3tButton>();
	CUIXmlInit::Init3tButton(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;	
}


CUIListWnd* CScriptXmlInit::InitList(LPCSTR path, CUIWindow* parent){
	CUIListWnd* pWnd = xr_new<CUIListWnd>();
	CUIXmlInit::InitListWnd(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}


CUITabControl* CScriptXmlInit::InitTab(LPCSTR path, CUIWindow* parent){
	CUITabControl* pWnd = xr_new<CUITabControl>();
	CUIXmlInit::InitTabControl(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;	
}

void CScriptXmlInit::ParseShTexInfo(LPCSTR xml_file){
	CUITextureMaster::ParseShTexInfo(xml_file);
}

CUIMapList* CScriptXmlInit::InitMapList(LPCSTR path, CUIWindow* parent){
	CUIMapList* pWnd = xr_new<CUIMapList>();
	pWnd->InitFromXml(m_xml, path);	
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;	
}

CUIMMShniaga* CScriptXmlInit::InitMMShniaga(LPCSTR path, CUIWindow* parent){
	CUIMMShniaga* pWnd = xr_new<CUIMMShniaga>();
	pWnd->Init(m_xml, path);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;
}

CUIMapInfo* CScriptXmlInit::InitMapInfo(LPCSTR path, CUIWindow* parent){
	CUIMapInfo* pWnd = xr_new<CUIMapInfo>();
	CUIXmlInit::InitWindow(m_xml,path,0,pWnd);
	pWnd->SetAutoDelete(true);
	_attach_child(pWnd, parent);
//.	if(parent) parent->AttachChild(pWnd);
	return pWnd;	
}

CUIWindow* CScriptXmlInit::InitKeyBinding(LPCSTR path, CUIWindow* parent){
	CUIKeyBinding* pWnd				= xr_new<CUIKeyBinding>();
	pWnd->InitFromXml				(m_xml, path);	
	pWnd->SetAutoDelete				(true);
	_attach_child					(pWnd, parent);
	if (!strcmp(path,"tab_controls:key_binding") && m_xml.NavigateToNode("tab_controls:list_gyro",0))	// after the keys, so that the open list lies over them
	{
		InitStatic		("tab_controls:cap_gyro",parent);
		InitStatic		("tab_controls:cap_gyrosens",parent);
		InitStatic		("tab_controls:cap_assist",parent);
		InitTrackBar	("tab_controls:track_gyrosens",parent);
		InitTrackBar	("tab_controls:track_assist",parent);
		InitComboBox	("tab_controls:list_gyro",parent);
	}
	return							pWnd;
}

CUITrackBar* CScriptXmlInit::InitTrackBar(LPCSTR path, CUIWindow* parent){
	CUITrackBar* pWnd				= xr_new<CUITrackBar>();
	CUIXmlInit::InitTrackBar		(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete				(true);
	_attach_child					(pWnd, parent);
	xr_place_row					(m_xml, path, pWnd, parent);
	return							pWnd;	
}

CUIProgressBar* CScriptXmlInit::InitProgressBar(LPCSTR path, CUIWindow* parent)
{
	CUIProgressBar* pWnd			= xr_new<CUIProgressBar>();
	CUIXmlInit::InitProgressBar		(m_xml, path, 0, pWnd);
	pWnd->SetAutoDelete				(true);
	_attach_child					(pWnd, parent);
	return							pWnd;	
}

#pragma optimize("s",on)
void CScriptXmlInit::script_register(lua_State *L){
	module(L)
	[
		class_<CScriptXmlInit>			("CScriptXmlInit")
		.def(							constructor<>())
		.def("ParseFile",				&CScriptXmlInit::ParseFile)
		.def("ParseShTexInfo",			&CScriptXmlInit::ParseShTexInfo)
		.def("InitWindow",				&CScriptXmlInit::InitWindow)
		.def("InitFrame",				&CScriptXmlInit::InitFrame)
		.def("InitFrameLine",			&CScriptXmlInit::InitFrameLine)
		.def("InitLabel",				&CScriptXmlInit::InitLabel)
		.def("InitEditBox",				&CScriptXmlInit::InitEditBox)		
		.def("InitStatic",				&CScriptXmlInit::InitStatic)
		.def("InitAnimStatic",			&CScriptXmlInit::InitAnimStatic)		
		.def("InitCheck",				&CScriptXmlInit::InitCheck)
		.def("InitSpinNum",				&CScriptXmlInit::InitSpinNum)
		.def("InitSpinFlt",				&CScriptXmlInit::InitSpinFlt)
		.def("InitSpinText",			&CScriptXmlInit::InitSpinText)
		.def("InitComboBox",			&CScriptXmlInit::InitComboBox)		
		.def("InitButton",				&CScriptXmlInit::InitButton)
		.def("Init3tButton",			&CScriptXmlInit::Init3tButton)
		.def("InitList",				&CScriptXmlInit::InitList)
		.def("InitTab",					&CScriptXmlInit::InitTab)
		.def("InitMapList",				&CScriptXmlInit::InitMapList)
		.def("InitMapInfo",				&CScriptXmlInit::InitMapInfo)
		.def("InitTrackBar",			&CScriptXmlInit::InitTrackBar)
		.def("InitKeyBinding",			&CScriptXmlInit::InitKeyBinding)
		.def("InitMMShniaga",			&CScriptXmlInit::InitMMShniaga)
		.def("InitScrollView",			&CScriptXmlInit::InitScrollView)
		.def("InitAutoStaticGroup",		&CScriptXmlInit::InitAutoStaticGroup)
		.def("InitProgressBar",			&CScriptXmlInit::InitProgressBar)
	];

}
