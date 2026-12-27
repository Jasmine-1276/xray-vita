#include "pch_script.h"
#include "UIListWnd.h"
#include "UIListItemEx.h"
#include "UIMapList.h"
#include "UISpinText.h"
#include "UIMapInfo.h"
#include "UIComboBox.h"

using namespace luabind;

bool CUIListWnd::AddItem_script(CUIListItem* item){
	return AddItem(item, -1);
}

// The options menu's script asks whether the screen can do the deferred renderer, and else sets the row for it, which has no choices here
bool xrRender_test_hw_script()	{ return true; }

struct CUIListItemWrapper : public CUIListItem, public luabind::wrap_base {};

struct CUIListItemExWrapper : public CUIListItemEx, public luabind::wrap_base {};


#pragma optimize("s",on)
void CUIListWnd::script_register(lua_State *L)
{

	module(L)
	[

		class_<CUIListWnd, CUIWindow>("CUIListWnd")
		.def(							constructor<>())
//		.def("AddText",					&CUIListWnd::AddText_script)
		.def("AddItem",                 &CUIListWnd::AddItem_script, adopt(_2))
		.def("RemoveItem",				&CUIListWnd::RemoveItem)
		.def("RemoveAll",				&CUIListWnd::RemoveAll)
		.def("EnableScrollBar",			&CUIListWnd::EnableScrollBar)
		.def("IsScrollBarEnabled",		&CUIListWnd::IsScrollBarEnabled)
		.def("ScrollToBegin",			&CUIListWnd::ScrollToBegin)
		.def("ScrollToEnd",				&CUIListWnd::ScrollToEnd)
		.def("SetItemHeight",			&CUIListWnd::SetItemHeight)
		.def("GetItem",					&CUIListWnd::GetItem)
		.def("GetItemPos",				&CUIListWnd::GetItemPos)
		.def("GetSize",					&CUIListWnd::GetItemsCount)
		.def("ScrollToBegin",			&CUIListWnd::ScrollToBegin)
		.def("ScrollToEnd",				&CUIListWnd::ScrollToEnd)
		.def("ScrollToPos",				&CUIListWnd::ScrollToPos)
		.def("SetWidth",				&CUIListWnd::SetWidth)
		.def("SetTextColor",			&CUIListWnd::SetTextColor)
		.def("ActivateList",			&CUIListWnd::ActivateList)
		.def("IsListActive",			&CUIListWnd::IsListActive)
		.def("SetVertFlip",				&CUIListWnd::SetVertFlip)
		.def("GetVertFlip",				&CUIListWnd::GetVertFlip)
		.def("SetFocusedItem",			&CUIListWnd::SetFocusedItem)
		.def("GetFocusedItem",			&CUIListWnd::GetFocusedItem)
		.def("ShowSelectedItem",		&CUIListWnd::ShowSelectedItem)

		.def("GetSelectedItem",			&CUIListWnd::GetSelectedItem)
		.def("ResetFocusCapture",		&CUIListWnd::ResetFocusCapture),

		class_<CUIListItem, CUIButton, CUIListItemWrapper>("CUIListItem")
		.def(							constructor<>()),

		class_<CUIListItemEx, CUIListItem/**/, CUIListItemExWrapper/**/>("CUIListItemEx")
		.def(							constructor<>())
		.def("SetSelectionColor",		&CUIListItemEx::SetSelectionColor),

		class_<CUIMapList, CUIWindow>("CUIMapList")
		.def(							constructor<>())
		.def("SetWeatherSelector",		&CUIMapList::SetWeatherSelector)
		.def("SetModeSelector",			&CUIMapList::SetModeSelector)
		.def("OnModeChange",			&CUIMapList::OnModeChange)
		.def("LoadMapList",				&CUIMapList::LoadMapList)
		.def("SaveMapList",				&CUIMapList::SaveMapList)
		.def("GetCommandLine",			&CUIMapList::GetCommandLine)
		.def("SetServerParams",			&CUIMapList::SetServerParams)
		.def("GetCurGameType",			&CUIMapList::GetCurGameType)
		.def("StartDedicatedServer",	&CUIMapList::StartDedicatedServer)
		.def("SetMapPic",				&CUIMapList::SetMapPic)
		.def("SetMapInfo",				&CUIMapList::SetMapInfo)
		.def("IsEmpty",					&CUIMapList::IsEmpty),
		
		class_<enum_exporter<EGameTypes> >("GAME_TYPE")
		.enum_("gametype")
		[
			value("GAME_UNKNOWN",			int(GAME_ANY)),
			value("GAME_DEATHMATCH",		int(GAME_DEATHMATCH)),
			value("GAME_TEAMDEATHMATCH",	int(GAME_TEAMDEATHMATCH)),
			value("GAME_ARTEFACTHUNT",		int(GAME_ARTEFACTHUNT))
		],
		def("xrRender_test_r2_hw",			&xrRender_test_hw_script)
		
	];
}