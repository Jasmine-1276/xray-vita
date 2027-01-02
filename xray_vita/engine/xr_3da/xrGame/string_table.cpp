#include "StdAfx.h"
#include "string_table.h"

#include "ui/xrUIXmlParser.h"
#include "xr_level_controller.h"

STRING_TABLE_DATA* CStringTable::pData = NULL;
BOOL CStringTable::m_bWriteErrorsToLog = FALSE;

CStringTable::CStringTable	()
{
	Init();
}

void CStringTable::Destroy	()
{
	xr_delete(pData);
}


void CStringTable::Init		()
{
	if(NULL != pData) return;
    
	pData				= xr_new<STRING_TABLE_DATA>();
	
	//имя языка, если не задано (NULL), то первый <text> в <string> в XML
	pData->m_sLanguage	= pSettings->r_string("string_table", "language");

	LPCSTR S			= pSettings->r_string("string_table", "files");
	if (S && S[0]) 
	{
		string128	xml_file;
		int			count = _GetItemCount	(S);
		for (int it=0; it<count; ++it)	
		{
			_GetItem	(S,it, xml_file);
			Load		(xml_file);
		}
#ifdef XR_PORT
		static const char* const	own[][2] = {{"ui_mm_frame_rate","Frame rate"},{"frame_rate_30","30 fps, v-sync"},{"frame_rate_free","Uncapped"},{"ui_mm_msaa","Smooth edges (restart)"},
			{"ui_mm_film_filter","Movie scaling"},{"film_bilinear","Smooth (bilinear)"},{"film_nearest","Sharp (nearest neighbor)"},
			{"st_xr_take","Take"},{"st_xr_put","Put away"},{"st_xr_sell","Sell"},{"st_xr_buy","Buy"},{"st_xr_back","Take back"},
			{"ui_mm_gameos_auto","Boot into GameOS automatically"},{"ui_mm_lamps","Stalkers' flashlights"},{"lamps_full","Full quality"},{"lamps_far","Impostor lights at distance"},{"lamps_off","Off"},
			{"ui_mm_camera_shake","Camera shake"},{"shake_camera","Camera only"},{"shake_model","View model only"},{"shake_off","Off"},
			{"ui_mm_gyro_aim","Gyro aim"},{"gyro_on","On"},{"gyro_aiming","Only when aiming"},{"gyro_off","Off"},{"ui_mm_gyro_sens","Gyro sensitivity"},{"ui_mm_aim_assist","Aim assist"},{"ui_mm_pad_setup","Controller settings"}};	// xrXMLParser.cpp
		for (int i=0; i<int(sizeof(own)/sizeof(own[0])); i++)	if (pData->m_StringTable.find(own[i][0])==pData->m_StringTable.end())	pData->m_StringTable[own[i][0]] = own[i][1];
		// "Exit to Windows", in whatever language
		static const char* const	exits[] = {"ui_mm_quit2windows","ui_mm_quit_windows_message"};
		for (int i=0; i<2; i++)
		{
			STRING_TABLE_MAP_IT	it	= pData->m_StringTable.find(exits[i]);
			LPCSTR	was				= it!=pData->m_StringTable.end() ? *it->second : NULL;
			LPCSTR	at				= was ? strstr(was,"Windows") : NULL;
			if (!at)	continue;
			string1024	now;
			sprintf_s	(now,"%.*sLiveArea%s",int(at-was),was,at+7);
			it->second	= now;
		}
#endif
	}
}

void CStringTable::Load	(LPCSTR xml_file)
{
	CUIXml						uiXml;
	string_path					xml_file_full;
	strconcat					(sizeof(xml_file_full),xml_file_full, xml_file, ".xml");
	string_path					_s;
	strconcat					(sizeof(_s),_s, STRING_TABLE_PATH, "\\", *(pData->m_sLanguage) );

	bool xml_result				= uiXml.Init(CONFIG_PATH, _s, xml_file_full);
	if(!xml_result)
		Debug.fatal(DEBUG_INFO,"string table xml file not found %s, for language %s", xml_file_full, *(pData->m_sLanguage));

	//общий список всех записей таблицы в файле
	int string_num = uiXml.GetNodesNum		(uiXml.GetRoot(), "string");

	for(int i=0; i<string_num; ++i)
	{
		LPCSTR string_name = uiXml.ReadAttrib(uiXml.GetRoot(), "string", i, "id", NULL);

		VERIFY3					(pData->m_StringTable.find(string_name) == pData->m_StringTable.end(), "duplicate string table id", string_name);

		LPCSTR string_text		= uiXml.Read(uiXml.GetRoot(), "string:text", i,  NULL);

		if(m_bWriteErrorsToLog && string_text)
			Msg("[string table] '%s' no translation in '%s'", string_name, *(pData->m_sLanguage));
		
		VERIFY3						(string_text, "string table entry does not has a text", string_name);
		
#ifdef XR_PORT
		// The tutorial about crouching: lower is the same button, held, not a second key (which the original names in two ways)
		xr_string	mended;
		if (string_text && strstr(string_name,"crouch") && strstr(string_name,"tutorial"))
		{
			static const char* const	keys[] = {"press ($$ACTION_crouch$$) + ($$ACTION_accel$$)","press ($$ACTION_crouch$$) + (Shift)","($$ACTION_crouch$$) + ($$ACTION_accel$$)","($$ACTION_crouch$$) + (Shift)"};
			mended				= string_text;
			for (int k=0; k<4; k++)
			{
				const size_t at	= mended.find(keys[k]);
				if (at!=xr_string::npos)	{ mended.replace(at,xr_strlen(keys[k]),k<2 ? "hold ($$ACTION_crouch$$)" : "($$ACTION_crouch$$)"); break; }
			}
			string_text			= mended.c_str();
		}
#endif
		STRING_VALUE str_val		= ParseLine(string_text, string_name, true);
		
		pData->m_StringTable[string_name] = str_val;
	}
}
void CStringTable::ReparseKeyBindings()
{
	if(!pData)					return;
	STRING_TABLE_MAP_IT it		= pData->m_string_key_binding.begin();
	STRING_TABLE_MAP_IT it_e	= pData->m_string_key_binding.end();

	for(;it!=it_e;++it)
	{
		pData->m_StringTable[it->first]			= ParseLine(*it->second, *it->first, false);
	}
}


STRING_VALUE CStringTable::ParseLine(LPCSTR str, LPCSTR skey, bool bFirst)
{
//	LPCSTR str = "1 $$action_left$$ 2 $$action_right$$ 3 $$action_left$$ 4";
	xr_string			res;
	int k = 0;
	const char*			b;
	#define ACTION_STR "$$ACTION_"

//.	int LEN				= (int)xr_strlen(ACTION_STR);
	#define LEN			9

	string256				buff;
	string256				srcbuff;
	bool	b_hit			= false;

	while( (b = strstr( str+k,ACTION_STR)) !=0 )
	{
		buff[0]				= 0;
		srcbuff[0]			= 0;
		res.append			(str+k, b-str-k);
		const char* e		= strstr( b+LEN,"$$" );

		int len				= (int)(e-b-LEN);

		strncpy				(srcbuff,b+LEN, len);
		srcbuff[len]		= 0;
		GetActionAllBinding	(srcbuff, buff, sizeof(buff) );
		res.append			(buff, xr_strlen(buff) );

		k					= (int)(b-str);
		k					+= len;
		k					+= LEN;
		k					+= 2;
		b_hit				= true;
	};

	if(k<(int)xr_strlen(str)){
		res.append(str+k);
	}

	if(b_hit&&bFirst) pData->m_string_key_binding[skey] = str;

	return STRING_VALUE(res.c_str());
}

STRING_VALUE CStringTable::translate (const STRING_ID& str_id) const
{
	VERIFY					(pData);

	STRING_VALUE res =  pData->m_StringTable[str_id];

	if(!res)
	{
		if(m_bWriteErrorsToLog && *str_id != NULL && xr_strlen(*str_id)>0)
			Msg("[string table] '%s' has no entry", *str_id);
		return str_id;
	}
	return					pData->m_StringTable[str_id];
}
