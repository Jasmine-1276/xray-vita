#include "stdafx.h"
#pragma hdrstop

#include "xrXMLParser.h"


XRXMLPARSER_API CXml::CXml()
	:	m_root			(NULL),
		m_pLocalRoot	(NULL)
{
#ifdef XR_PORT
	m_text_to				= 0;
	m_text_tag				= 0;
	m_Doc.pieces			= 0;
#endif
}

XRXMLPARSER_API CXml::~CXml()
{
	ClearInternal();
}

void CXml::ClearInternal()
{
	m_Doc.Clear();
#ifdef XR_PORT
	m_names.clear();
#endif
}

void ParseFile(LPCSTR path, CMemoryWriter& W, IReader *F, CXml* xml )
{
	string4096	str;
	
	while( !F->eof() ){
		F->r_string		(str,sizeof(str));

		if (str[0] && (str[0]=='#') && strstr(str,"#include") ){
			string256	inc_name;	
			if (_GetItem	(str,1,inc_name,'"'))
			{
				IReader* I 			= NULL;
				if(inc_name==strstr(inc_name,"ui\\"))
				{
					shared_str fn	= xml->correct_file_name("ui", strchr(inc_name,'\\')+1);
					string_path		buff;
					strconcat		(sizeof(buff),buff,"ui\\",fn.c_str());
					I 				= FS.r_open(path, buff);
				}

				if(!I)
					I 	= FS.r_open(path, inc_name);

				if(!I){
					string1024 str;
					sprintf(str,"XML file[%s] parsing failed. Can't find include file:[%s]",path,inc_name);
					R_ASSERT2(false,str);
				}
				ParseFile(path, W, I, xml);
				FS.r_close	(I);
			}
		}else
			W.w_string		(str);

	}
}

bool CXml::Init(LPCSTR path_alias, LPCSTR path, LPCSTR _xml_filename)
{
	shared_str fn			= correct_file_name(path, _xml_filename);

	string_path				str;
	sprintf					(str,"%s\\%s", path, *fn);
	return Init				(path_alias, str);
}

//инициализаци€ и загрузка XML файла
bool CXml::Init(LPCSTR path, LPCSTR  xml_filename)
{
	strcpy					(m_xml_file_name, xml_filename);
	// Load and parse xml file

	IReader *F				= FS.r_open(path, xml_filename);
	if(F==NULL)				return false;

	CMemoryWriter			W;
	ParseFile				(path, W, F, this);
	W.w_stringZ				("");
	FS.r_close				(F);
#ifdef XR_PORT
	if (strstr(xml_filename,"ui_mm_opt") && strstr((LPCSTR)W.pointer(),"<list_resolution"))	{	// the options menu: the console has one resolution, so its row is for the frame rate, and always a full screen: that one is for MSAA
		xr_string		text	= (LPCSTR)W.pointer();
		// One row more under the last: "Camera shake", a copy of the row with the resolutions. ScriptXMLInit.cpp makes it
		const size_t	from	= text.find("<cap_resolution"), to = text.find("</list_resolution>"), full = text.find("<check_fullscreen"), after = text.find("</check_fullscreen>"), above = text.find("<cap_brightness");
		if (from!=xr_string::npos && to!=xr_string::npos && to>from && full!=xr_string::npos && after!=xr_string::npos && above!=xr_string::npos)
		{
			struct y_of { static int get(const xr_string& t, size_t at)	{ const size_t y = t.find(" y=\"",at); return y==xr_string::npos ? 0 : atoi(t.c_str()+y+4); } };
			// and, if the films are there, one under that: "Movie scaling". The last: "Stalkers' flashlights"
			string_path	film;
			const bool	films	= !!FS.exist(film,"$game_textures$","intro\\intro_stalker",".film");
			const int	last	= y_of::get(text,full), step = last-y_of::get(text,above);
			string64	was, now;
			sprintf_s	(was,"y=\"%d\"",y_of::get(text,from));
			const xr_string	pattern	= text.substr(from,to-from)+"</list_resolution>";
			for (int n=3; n; n--)
			{
				if (n==2 && !films)	continue;
				sprintf_s	(now,"y=\"%d\"",last+step*(n==3 && !films?2:n));
				const char* const	swap[3][4][2] = {{{"_resolution","_shake"},{"ui_mm_shake","ui_mm_camera_shake"},{"\"vid_mode\"","\"g_camera_shake\""},{was,now}},
													 {{"_resolution","_film"},{"ui_mm_film","ui_mm_film_filter"},{"\"vid_mode\"","\"r_film_filter\""},{was,now}},
													 {{"_resolution","_lamps"},{">ui_mm_lamps<",">ui_mm_lamps<"},{"\"vid_mode\"","\"r1_lamps\""},{was,now}}};
				xr_string	row		= pattern;
				for (int i=0; i<4; i++)	{ const char* const* s = swap[n-1][i]; for (size_t at=0; (at = row.find(s[0],at))!=xr_string::npos; at += xr_strlen(s[1]))	row.replace(at,xr_strlen(s[0]),s[1]); }
				text.insert	(after+xr_strlen("</check_fullscreen>"),row);
			}
		}
		// Three rows more on the controls' page, between the mouse's and the keys: gyro aim, its sensitivity, aim assist. The list of keys gets shorter
		const size_t	page	= text.find("<tab_controls>"), track = text.find("<track_mousesens",page), track_end = text.find("</track_mousesens>",page), cap = text.find("<cap_mousesens",page), cap_end = text.find("</cap_mousesens>",page),
						list	= text.find("<list_resolution"), list_end = text.find("</list_resolution>");
		if (page!=xr_string::npos && track!=xr_string::npos && track_end!=xr_string::npos && cap!=xr_string::npos && cap_end!=xr_string::npos && list!=xr_string::npos && list_end!=xr_string::npos)
		{
			struct edit {
				static void all(xr_string& t, const char* was, const char* now, size_t at)	{ for (; (at = t.find(was,at))!=xr_string::npos; at += xr_strlen(now)) t.replace(at,xr_strlen(was),now); }
				static bool num(xr_string& t, const char* tag, const char* name, int was, int now, size_t at)	// a number of the first such tag from there on, if it is the one of the original file
				{
					string64	a, b;	sprintf_s(a," %s=\"%d\"",name,was);	sprintf_s(b," %s=\"%d\"",name,now);
					at			= t.find(tag,at);	if (at==xr_string::npos)	return false;
					const size_t	end = t.find(">",at), found = t.find(a,at);
					if (found==xr_string::npos || found>end)	return false;
					t.replace	(found,xr_strlen(a),b);
					return		true;
				}
			};
			const xr_string	a_cap = text.substr(cap,cap_end-cap)+"</cap_mousesens>\n", a_track = text.substr(track,track_end-track)+"</track_mousesens>\n";
			xr_string		c1 = a_cap, c2 = a_cap, c3 = a_cap, t2 = a_track, t3 = a_track, l = text.substr(list,list_end-list)+"</list_resolution>\n", changed = text;
			edit::all		(c1,"mousesens","gyro",0);		edit::all(c1,"ui_mm_mouse_sense","ui_mm_gyro_aim",0);
			edit::all		(c2,"mousesens","gyrosens",0);	edit::all(c2,"ui_mm_mouse_sense","ui_mm_gyro_sens",0);
			edit::all		(c3,"mousesens","assist",0);	edit::all(c3,"ui_mm_mouse_sense","ui_mm_aim_assist",0);
			edit::all		(t2,"mousesens","gyrosens",0);	edit::all(t2,"\"mouse_sens\"","\"g_gyro_sens\"",0);	edit::all(t2,"step=\"0.01\"","step=\"0.1\"",0);
			edit::all		(t3,"mousesens","assist",0);	edit::all(t3,"\"mouse_sens\"","\"g_aim_assist\"",0);	edit::all(t3,"step=\"0.01\"","step=\"0.05\"",0);
			edit::all		(l,"_resolution","_gyro",0);	edit::all(l,"\"vid_mode\"","\"g_gyro_aim\"",0);		edit::all(l,"mm_opt_video","mm_opt_controls",0);
			bool			fits	= edit::num(c1,"<cap","y",20,66,0) && edit::num(c2,"<cap","y",20,92,0) && edit::num(c3,"<cap","y",20,118,0) && edit::num(t2,"<track","y",20,92,0) && edit::num(t3,"<track","y",20,118,0) && edit::num(l,"<list","y",80,66,0);
			fits			= fits && edit::num(changed,"<cap_mousesens","y",20,14,page) && edit::num(changed,"<track_mousesens","y",20,14,page) && edit::num(changed,"<check_mouseinvert","y",55,40,page) && edit::num(changed,"<cap_keyboardsetup","y",95,144,page)
							&& edit::num(changed,"<key_binding","y",120,169,page) && edit::num(changed,"<key_binding","height",199,150,page) && edit::num(changed,"<frame ","height",181,132,changed.find("<key_binding",page))
							&& edit::num(changed,"<list ","height",181,132,changed.find("<key_binding",page)) && edit::num(changed,"<scroll_view ","height",181,132,changed.find("<key_binding",page));
			if (fits)		{ changed.insert(changed.find("<tab_controls>")+xr_strlen("<tab_controls>"),"\n"+c1+c2+c3+t2+t3+l); text = changed; }
			else			Msg("! the options menu's controls are not those of the original game: gyro aim and aim assist only as console commands");
		}
		// One more under the last of the game's page: "Start in GameOS by itself"
		const size_t	tips = text.find("<check_tips"), tips_end = text.find("</check_tips>");
		if (tips!=xr_string::npos && tips_end!=xr_string::npos && tips_end>tips)
		{
			xr_string	row		= text.substr(tips,tips_end-tips)+"</check_tips>";
			const char* const	swap[][2] = {{"check_tips","check_gameos"},{"\"hud_info\"","\"g_gameos_auto\""},{"ui_mm_tips","ui_mm_gameos_auto"},{" y=\"180\""," y=\"205\""}};
			for (int i=0; i<4; i++)	for (size_t at=0; (at = row.find(swap[i][0],at))!=xr_string::npos; at += xr_strlen(swap[i][1]))	row.replace(at,xr_strlen(swap[i][0]),swap[i][1]);
			if (row.find(" y=\"205\"")!=xr_string::npos)	text.insert(tips_end+xr_strlen("</check_tips>"),row);
		}
		static const char* const	change[][2] = {{">ui_mm_resolution<",">ui_mm_frame_rate<"},{"entry=\"vid_mode\"","entry=\"r_frame_rate\""},
												{">ui_mm_fullscreen<",">ui_mm_msaa<"},{"entry=\"rs_fullscreen\"","entry=\"r_msaa\""},{">ui_mm_keyboard_setup<",">ui_mm_pad_setup<"}};
		for (int i=0; i<5; i++)	{ const size_t at = text.find(change[i][0]); if (at!=xr_string::npos) text.replace(at,xr_strlen(change[i][0]),change[i][1]); }
		parse				(text.c_str());
		return				true;
	}
	parse					((LPCSTR)W.pointer());
	return true;
}
void CXml::parse(LPCSTR text, int encoding)
{
	m_Doc.Parse				(text,0,TiXmlEncoding(encoding));
	if (m_text_to && !m_Doc.Error())	keep_entries(text);
#else

	m_Doc.Parse				((LPCSTR )W.pointer());
#endif
	if (m_Doc.Error())
	{
		string1024			str;
		sprintf				(str, "XML file:%s value:%s errDescr:%s",m_xml_file_name,m_Doc.Value(), m_Doc.ErrorDesc());
		R_ASSERT2			(false, str);
	} 

	m_root					= m_Doc.FirstChildElement();
#ifdef XR_PORT
	m_names.clear();
#else
	return true;
#endif
}
#ifdef XR_PORT
void CXml::keep_entries(LPCSTR)
{
	xr_xml_text&			to = *m_text_to;
	const xr_vector<TiXmlDocument::piece>&	P = *m_Doc.pieces;
	XML_NODE*				root = m_Doc.FirstChildElement();
	u32						length = 0;
	for (int fill=0; fill<2; fill++)
	{
		if (fill)			{ to.text = xr_alloc<char>(length+1); to.text[length] = 0; }
		u32 at = 0;
		for (u32 i=0; i<P.size(); i++)
		{
			if (P[i].node->Parent()!=root || xr_strcmp(P[i].node->Value(),m_text_tag))	continue;
			const u32		size = u32(P[i].end-P[i].begin);
			if (fill)	{
				CopyMemory				(to.text+at,P[i].begin,size);
				xr_xml_text::entry		E;
				LPCSTR id				= static_cast<const TiXmlElement*>(P[i].node)->Attribute("id");
				E.id = id; E.begin = at; E.length = size;
				to.entries.push_back	(E);
				to.encoding				= P[i].encoding;
			}
			at				+= size;
		}
		length				= at;
	}
}
#ifndef __vita__
// XR_CHECK_XML=1: is each entry read by itself the same as in the whole file?
static bool same_nodes(const TiXmlNode* a, const TiXmlNode* b)
{
	if (a->Type()!=b->Type() || strcmp(a->Value(),b->Value()))	return false;
	if (a->ToElement())
	{
		const TiXmlAttribute	*x = a->ToElement()->FirstAttribute(), *y = b->ToElement()->FirstAttribute();
		for (; x && y; x=x->Next(),y=y->Next())	if (strcmp(x->Name(),y->Name()) || strcmp(x->Value(),y->Value()))	return false;
		if (x || y)			return false;
	}
	const TiXmlNode	*x = a->FirstChild(), *y = b->FirstChild();
	for (; x && y; x=x->NextSibling(),y=y->NextSibling())	if (!same_nodes(x,y))	return false;
	return !x && !y;
}
#endif
bool CXml::entries(LPCSTR path_alias, LPCSTR path, LPCSTR xml_filename, LPCSTR tag_name, xr_xml_text& to)
{
	xr_vector<TiXmlDocument::piece>	pieces;
	m_Doc.pieces			= &pieces;
	m_text_to				= &to;
	m_text_tag				= tag_name;
	const bool read			= Init(path_alias,path,xml_filename);
#ifndef __vita__
	if (getenv("XR_CHECK_XML") && read)
	{
		u32 number = 0, wrong = 0;
		for (u32 i=0; i<pieces.size(); i++)
		{
			if (pieces[i].node->Parent()!=m_root || xr_strcmp(pieces[i].node->Value(),tag_name))	continue;
			CXml			one;
			one.one_entry	(to,number++);
			if (!one.GetRoot() || !one.GetRoot()->FirstChild() || one.GetRoot()->FirstChild()->NextSibling() || !same_nodes(pieces[i].node,one.GetRoot()->FirstChild()))	wrong++;
		}
		Msg					("* [xml] %s: %d entries, %d in the file, %d differ, %d KB of text",m_xml_file_name,to.entries.size(),GetNodesNum(m_root,tag_name),wrong,to.entries.empty()?0:(to.entries.back().begin+to.entries.back().length)/1024);
	}
#endif
	m_Doc.pieces			= 0;
	m_text_to				= 0;
	strcpy_s				(to.name,m_xml_file_name);
	ClearInternal			();
	m_root = m_pLocalRoot	= NULL;
	return					read;
}
void CXml::one_entry(const xr_xml_text& from, u32 number)
{
	const xr_xml_text::entry&	E = from.entries[number];
	xr_vector<char>			text(E.length+8);
	CopyMemory				(&text[0],"<e>",3);
	CopyMemory				(&text[3],from.text+E.begin,E.length);
	CopyMemory				(&text[3+E.length],"</e>",5);
	strcpy_s				(m_xml_file_name,from.name);
	parse					(&text[0],from.encoding);
}
#endif

#ifdef XR_PORT
// map_spots.xml has some hundred entries, and one marker on the map asks for some forty values, each from the root on. Every hit on the player makes a marker.
static bool by_name(XML_NODE* a, XML_NODE* b)	{ return strcmp(a->Value(),b->Value()) < 0; }
XML_NODE* CXml::first_child(XML_NODE* node, LPCSTR name)
{
	if (node != m_root)		return node->FirstChild(name);
	if (m_names.empty())
	{
		for (XML_NODE* n = m_root->FirstChild(); n; n = n->NextSibling())	m_names.push_back(n);
		std::stable_sort	(m_names.begin(),m_names.end(),by_name);
	}
	u32 from = 0, to = m_names.size();
	while (from < to)
	{
		const u32 mid = (from + to)/2;
		if (strcmp(m_names[mid]->Value(),name) < 0)	from = mid + 1;
		else										to = mid;
	}
	return from < m_names.size() && !strcmp(m_names[from]->Value(),name) ? m_names[from] : NULL;
}
#endif
XML_NODE* CXml::NavigateToNode(XML_NODE* start_node, LPCSTR  path, int node_index)
{
	R_ASSERT3					(start_node && path, "NavigateToNode failed in XML file ",m_xml_file_name);
	XML_NODE*	node			= NULL;
	XML_NODE*	node_parent		= NULL;
	string_path					buf_str;
	VERIFY						(xr_strlen(path)<200);
	buf_str[0]					= 0;
	strcpy						(buf_str, path);

	char seps[]					= ":";
    char *token;
	int tmp						= 0;

    //разбить путь на отдельные подпути
	token = strtok( buf_str, seps );

	if( token != NULL )
	{
#ifdef XR_PORT
		node = first_child(start_node,token);
#else
		node = start_node->FirstChild(token);
#endif

		while (tmp++ < node_index && node)
		{
			node = start_node->IterateChildren(token, node);
		}
	}
	
    while( token != NULL )
    {
		// Get next token: 
		token = strtok( NULL, seps );

		if( token != NULL)
			if(node != 0) 
			{
				node_parent = node;
				node = node_parent->FirstChild(token);
			}

    }

	return node;
}

XML_NODE* CXml::NavigateToNode(LPCSTR  path, int node_index)
{
	return NavigateToNode(GetLocalRoot()?GetLocalRoot():GetRoot(), path, node_index);
}

XML_NODE* CXml::NavigateToNodeWithAttribute(LPCSTR tag_name, LPCSTR attrib_name, LPCSTR attrib_value)
{

	XML_NODE	*root		= GetLocalRoot() ? GetLocalRoot() : GetRoot();
	int			tabsCount	= GetNodesNum(root, tag_name);

	for (int i = 0; i < tabsCount; ++i)
	{
		LPCSTR result = ReadAttrib(root, tag_name, i, attrib_name, "");
		if (result && xr_strcmp(result, attrib_value) == 0)
		{
			return NavigateToNode(root, tag_name, i);
		}
	}
	return NULL;
}


LPCSTR CXml::Read(LPCSTR path, int index, LPCSTR   default_str_val)
{
	XML_NODE* node			= NavigateToNode(path, index);
	LPCSTR result			= Read(node,  default_str_val);
	return					result;
}

LPCSTR CXml::Read(XML_NODE* start_node,  LPCSTR path, int index, LPCSTR   default_str_val)
{
	XML_NODE* node			= NavigateToNode(start_node, path, index);
	LPCSTR result			= Read(node,  default_str_val);
	return					result;
}


LPCSTR CXml::Read(XML_NODE* node,  LPCSTR   default_str_val)
{
	if(node == NULL)
		return default_str_val;
	else
	{
		node					= node->FirstChild();
		if (!node)				return default_str_val;

		TiXmlText *text			= node->ToText();
		if (text)				return text->Value();
		else 
			return				default_str_val;
	}
}

int CXml::ReadInt(XML_NODE* node, int default_int_val)
{
	LPCSTR result_str		= Read(node, NULL ); 

	if(result_str==NULL)
		return				default_int_val;

	return atoi				(result_str);
}

int CXml::ReadInt(LPCSTR path, int index, int default_int_val)
{
	LPCSTR result_str		= Read(path, index, NULL ); 
	if(result_str==NULL)
		return				default_int_val;

	return atoi				(result_str);
}

int CXml::ReadInt(XML_NODE* start_node, LPCSTR path, int index, int default_int_val)
{
	LPCSTR result_str		= Read(start_node, path, index, NULL ); 
	if(result_str==NULL)
		return				default_int_val;

	return atoi				(result_str);
}

float   CXml::ReadFlt(LPCSTR path, int index,  float default_flt_val)
{
	LPCSTR result_str		= Read(path, index, NULL ); 
	if(result_str==NULL)
		return				default_flt_val;

	return (float)atof		(result_str);
}

float   CXml::ReadFlt(XML_NODE* start_node,  LPCSTR path, int index,  float default_flt_val)
{
	LPCSTR result_str		= Read(start_node, path, index, NULL ); 
	if(result_str==NULL)
		return				default_flt_val;

	return (float)atof		(result_str);
}

float   CXml::ReadFlt(XML_NODE* node,  float default_flt_val)
{
	LPCSTR result_str		= Read(node, NULL ); 

	if(result_str==NULL)
		return				default_flt_val;

	return (float)atof		(result_str);
}

LPCSTR CXml::ReadAttrib(XML_NODE* start_node, LPCSTR path,  int index, 
					LPCSTR attrib, LPCSTR   default_str_val)
{
	XML_NODE* node			= NavigateToNode(start_node, path, index);
	LPCSTR result			= ReadAttrib(node, attrib, default_str_val);

	return					result;
}


LPCSTR CXml::ReadAttrib(LPCSTR path,  int index, 
					LPCSTR attrib, LPCSTR   default_str_val)
{
	XML_NODE* node			= NavigateToNode(path, index);
	LPCSTR result			= ReadAttrib(node, attrib, default_str_val);
	return					result;
}

LPCSTR CXml::ReadAttrib(XML_NODE* node, LPCSTR attrib, LPCSTR default_str_val)
{
	if(node == NULL)
		return default_str_val;
	else
	{
/*
		//об€зательно делаем ref_str, а то 
		//не сможем запомнить строку и return вернет левый указатель
		shared_str result_str;
*/
		LPCSTR result_str = NULL;
		//  астаем ниже по иерархии

		TiXmlElement *el = node->ToElement(); 
		
		if(el)
		{
			result_str = el->Attribute(attrib);
			if (result_str)
				return result_str;
			else
				return default_str_val;
		}
		else
		{
			return default_str_val;
		}
	}
}


int CXml::ReadAttribInt(XML_NODE* node, LPCSTR attrib, int default_int_val)
{
	LPCSTR result_str		= ReadAttrib(node, attrib, NULL); 

	if(result_str==NULL)
		return				default_int_val;

	return atoi				(result_str);
}

int CXml::ReadAttribInt(LPCSTR path, int index, LPCSTR attrib, int default_int_val)
{
	LPCSTR result_str		= ReadAttrib(path, index, attrib, NULL); 

	if(result_str==NULL)
		return				default_int_val;

	return atoi				(result_str);
}


int CXml::ReadAttribInt(XML_NODE* start_node, LPCSTR path, int index, LPCSTR attrib, int default_int_val)
{
	LPCSTR result_str		= ReadAttrib(start_node, path, index, attrib, NULL); 

	if(result_str==NULL)
		return				default_int_val;
	return atoi				(result_str);
}

float   CXml::ReadAttribFlt(LPCSTR path,	int index,  LPCSTR attrib, float default_flt_val)
{
	LPCSTR result_str		= ReadAttrib(path, index, attrib, NULL); 

	if(result_str==NULL)
		return				default_flt_val;

	return (float)atof		(result_str);
}

float   CXml::ReadAttribFlt(XML_NODE* start_node, LPCSTR path, int index,  LPCSTR attrib, float default_flt_val)
{
	LPCSTR result_str		= ReadAttrib(start_node, path, index, attrib, NULL); 

	if(result_str==NULL)
		return				default_flt_val;

	return (float)atof		(result_str);
}

float   CXml::ReadAttribFlt(XML_NODE* node,	LPCSTR attrib, float default_flt_val)
{
	LPCSTR result_str		= ReadAttrib(node, attrib, NULL); 

	if(result_str==NULL)
		return				default_flt_val;

	return (float)atof		(result_str);
}

int CXml::GetNodesNum(LPCSTR path, int index, LPCSTR  tag_name)
{
	XML_NODE* node			= NULL;
	
	XML_NODE *root			= GetLocalRoot()?GetLocalRoot():GetRoot();
	if(path!=NULL)
	{
		node				= NavigateToNode(path, index);

		if(node==NULL) 
			node			= root;
	}
	else
		node = root;
	
	if(node == NULL) return 0;

	return GetNodesNum		(node, tag_name);
}

int CXml::GetNodesNum(XML_NODE* node, LPCSTR  tag_name)
{
	if(node == NULL)		return 0;

	XML_NODE *el			= NULL;

	if (!tag_name)
		el = node->FirstChild();
	else
		el = node->FirstChild(tag_name);

	int result = 0;

	while (el)
	{
		++result;
		if (!tag_name)
			el = el->NextSibling();
		else
			el = el->NextSibling(tag_name);
	}
	
	return result;
}

//нахождение элемнета по его атрибуту
XML_NODE* CXml::SearchForAttribute(LPCSTR path, int index, LPCSTR tag_name, LPCSTR attrib, LPCSTR attrib_value_pattern)
{
	XML_NODE* start_node			= NavigateToNode(path, index);
	XML_NODE* result				= SearchForAttribute(start_node, tag_name, attrib, attrib_value_pattern);
	return	result;
}

XML_NODE* CXml::SearchForAttribute(XML_NODE* start_node, LPCSTR tag_name, LPCSTR attrib, LPCSTR attrib_value_pattern)
{
	while (start_node)
	{
		TiXmlElement *el			= start_node->ToElement();
		if (el)
		{
			LPCSTR attribStr		= el->Attribute(attrib);
			LPCSTR valueStr			= el->Value();

			if (attribStr &&  0 == xr_strcmp(attribStr, attrib_value_pattern) &&
				valueStr && 0 == xr_strcmp(valueStr, tag_name))
			{
				return el;
			}
		}

		XML_NODE *newEl				= start_node->FirstChild(tag_name);
		newEl						= SearchForAttribute(newEl, tag_name, attrib, attrib_value_pattern);
		if (newEl)
			return					newEl;

		start_node					= start_node->NextSibling(tag_name);
	}
	return NULL;
}

#ifdef DEBUG // debug & mixed

LPCSTR CXml::CheckUniqueAttrib (XML_NODE* start_node, LPCSTR tag_name, LPCSTR attrib_name)
{
	m_AttribValues.clear_not_free	();

	int tags_num					= GetNodesNum(start_node, tag_name);

	for(int i=0; i<tags_num; i++)
	{
		LPCSTR attrib				= ReadAttrib(start_node, tag_name, i, attrib_name, NULL);
		
		xr_vector<shared_str>::iterator it = std::find(m_AttribValues.begin(), m_AttribValues.end(), attrib);

		 if(m_AttribValues.end() != it) 
			 return	attrib;
		 
		 m_AttribValues.push_back	(attrib);
	}
	return NULL;
}
#endif

#ifndef XR_PORT
BOOL APIENTRY DllMain( HANDLE hModule, 
                       u32  ul_reason_for_call, 
                       LPVOID lpReserved
					 )
{
	switch (ul_reason_for_call)
	{
	case DLL_PROCESS_ATTACH: {
		break;
	}
	case DLL_PROCESS_DETACH:
		break;
	}
    return TRUE;
}
#endif // XR_PORT
