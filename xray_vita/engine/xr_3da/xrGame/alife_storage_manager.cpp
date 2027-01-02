////////////////////////////////////////////////////////////////////////////
//	Module 		: alife_storage_manager.cpp
//	Created 	: 25.12.2002
//  Modified 	: 12.05.2004
//	Author		: Dmitriy Iassenev
//	Description : ALife Simulator storage manager
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "alife_storage_manager.h"
#include "alife_simulator_header.h"
#include "alife_time_manager.h"
#include "alife_spawn_registry.h"
#include "alife_object_registry.h"
#include "alife_graph_registry.h"
#include "alife_group_registry.h"
#include "alife_registry_container.h"
#include "xrServer.h"
#include "Level.h"
#include "../x_ray.h"
#include "saved_game_wrapper.h"
#include "string_table.h"
#include "../IGame_Persistent.h"
#ifdef XR_PORT
#include "../../xrCore/xr_slow.h"
#endif

using namespace ALife;

extern string_path g_last_saved_game;

#ifdef XR_PORT
// A save needed two pieces of some 4 MB, for a moment. On the Vita the heap had 23 MB left in Pripyat, but none as large, and saving there crashed
// (2026-12-23). Now it needs one, as it is packed inside it (rt_compressor.cpp), and that is taken when a level has loaded and moved its geometry out of the
// heap, and given back when the level goes: the next one needs it. Without room the game goes on, and tries again when it saves.
extern void*	xr_try_malloc	(size_t size);		// xrMemory_subst_msvc.cpp
extern u32		rtc_gap			(u32 src_len);		// rt_compressor.cpp
extern u32		rtc_pack_inside	(void* buffer, u32 src_len);
static void*	room;
static u32		room_size;
bool			xr_saved;		// the last one worked. A change of level loads what it has saved, so it does not happen without
static u32		save_size;		// of the last one, not packed
void xr_save_room				(bool keep)
{
	if (!keep) {
		xr_free					(room);
		return;
	}
	if (room)					return;
	room_size					= _max(save_size + (512u<<10),(4u<<20) + (256u<<10));
	room_size					+= rtc_gap(room_size);
	room						= xr_try_malloc(room_size);
	if (!room)					Msg("! no room for a save, %d KB", room_size/1024);
	else						Msg("* room for a save: %d KB", room_size/1024);
}
#endif

CALifeStorageManager::~CALifeStorageManager	()
{
}

void CALifeStorageManager::save	(LPCSTR save_name, bool update_name)
{
#ifndef XR_PORT		// there only when the save is on the card: "Load last save" and user.ltx would name one that is not there
	strcpy_s					(g_last_saved_game,sizeof(g_last_saved_game),save_name);
#endif

	string_path					save;
	strcpy						(save,m_save_name);
	if (save_name) {
		strconcat				(sizeof(m_save_name),m_save_name,save_name,SAVE_EXTENSION);
	}
	else {
		if (!xr_strlen(m_save_name)) {
			Log					("There is no file name specified!");
			return;
		}
	}

	u32							source_count;
	u32							dest_count;
	void						*dest_data;
#ifdef XR_PORT
	xr_saved					= false;
	xr_save_room				(true);
	if (!room) {	// the file that is there stays as it is
		Msg						("! Game %s is NOT saved: no memory",m_save_name);
		strcpy					(m_save_name,save);
		return;
	}
#endif
	{
		CMemoryWriter			stream;
#ifdef XR_PORT
		stream.xr_take			(room,room_size);
		room					= 0;
#endif
		header().save			(stream);
		time_manager().save		(stream);
		spawns().save			(stream);
		objects().save			(stream);
		registry().save			(stream);

		source_count			= stream.tell();
		void					*source_data = stream.pointer();
		dest_count				= rtc_csize(source_count);
#ifdef XR_PORT
		save_size				= source_count;
		const u32	gap			= rtc_gap(source_count);
		const bool	inside		= stream.xr_room() >= source_count + gap;
		dest_data				= inside ? source_data : xr_try_malloc(dest_count);	// not inside: it is much larger than the last one was
		if (!dest_data) {
			Msg					("! Game %s is NOT saved: no memory",m_save_name);
			strcpy				(m_save_name,save);
			return;
		}
		if (inside) {
			memmove				((u8*)source_data + gap,source_data,source_count);
			dest_count			= rtc_pack_inside(source_data,source_count);
			room				= stream.xr_give(room_size);
		} else
#else
		dest_data				= xr_malloc(dest_count);
#endif
		dest_count				= rtc_compress(dest_data,dest_count,source_data,source_count);
	}

	string_path					temp;
	FS.update_path				(temp,"$game_saves$",m_save_name);
#ifdef XR_PORT
	// Beside the old save first, and put in its place when all of it is on the card: a crash, a full card or the battery leave the old one as it was
	const bool					xr_inside = dest_data==room;
	{
		string_path				fresh;
		strconcat				(sizeof(fresh),fresh,temp,".new");
		const u32				head[3]	= {u32(-1),ALIFE_VERSION,source_count};
		const void* const		parts[2]	= {head,dest_data};
		const u32				sizes[2]	= {sizeof(head),dest_count};
		const bool				written	= xr_write_file(fresh,parts,sizes,2) && xr_put_in_place(fresh,temp);
		if (!xr_inside)			xr_free(dest_data);
		if (!written) {
			Msg					("! Game %s is NOT saved: it cannot be written, is the memory card full?",m_save_name);
			strcpy				(m_save_name,save);
			return;
		}
		FS.xr_written			(temp);
	}
	if (save_name)				strcpy_s(g_last_saved_game,sizeof(g_last_saved_game),save_name);
	xr_saved					= true;
#else
	IWriter						*writer = FS.w_open(temp);
	writer->w_u32				(u32(-1));
	writer->w_u32				(ALIFE_VERSION);
	
	writer->w_u32				(source_count);
	writer->w					(dest_data,dest_count);
	xr_free						(dest_data);
	FS.w_close					(writer);
#endif
#ifdef DEBUG
	Msg							("* Game %s is successfully saved to file '%s' (%d bytes compressed to %d)",m_save_name,temp,source_count,dest_count + 4);
#else // DEBUG
	Msg							("* Game %s is successfully saved to file '%s'",m_save_name,temp);
#ifdef XR_PORT
	Msg							("* the save: %u KB, packed to %u KB %s",source_count/1024,dest_count/1024,xr_inside?"inside its room":"in a second piece");
#endif
#endif // DEBUG

	if (!update_name)
		strcpy					(m_save_name,save);
}

void CALifeStorageManager::load	(void *buffer, const u32 &buffer_size, LPCSTR file_name)
{
	IReader						source(buffer,buffer_size);
	header().load				(source);
	time_manager().load			(source);
#ifdef XR_PORT
	{ xr_load_part part("spawn points");
#endif
	spawns().load				(source,file_name);
#ifdef XR_PORT
	}
#endif

#ifdef PRIQUEL
	graph().on_load				();
#endif // PRIQUEL

#ifdef XR_PORT
	{ xr_load_part part("objects of the save");
#endif
	objects().load				(source);
#ifdef XR_PORT
	}
#endif

	VERIFY						(can_register_objects());
	can_register_objects		(false);
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator	B = objects().objects().begin();
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator	E = objects().objects().end();
	CALifeObjectRegistry::OBJECT_REGISTRY::iterator	I;
#ifdef XR_PORT
	{ xr_load_part part("registering the objects");
#endif
	for (I = B; I != E; ++I) {
		ALife::_OBJECT_ID		id = (*I).second->ID;
		(*I).second->ID			= server().PerformIDgen(id);
		VERIFY					(id == (*I).second->ID);
		register_object			((*I).second,false);
	}
#ifdef XR_PORT
	}
#endif

#ifdef XR_PORT
	{ xr_load_part part("registry");
#endif
	registry().load				(source);
#ifdef XR_PORT
	}
#endif

	can_register_objects		(true);

#ifdef XR_PORT
	{ xr_load_part part("on_register of the objects");
#endif
	for (I = B; I != E; ++I)
		(*I).second->on_register();
#ifdef XR_PORT
	}
#endif
}

bool CALifeStorageManager::load	(LPCSTR save_name)
{
	CTimer						timer;
	timer.Start					();
#ifdef XR_PORT
	xr_load_stage				stage("the save");
#endif
	string256					save;
	strcpy						(save,m_save_name);
	if (!save_name) {
		if (!xr_strlen(m_save_name))
			R_ASSERT2			(false,"There is no file name specified!");
	}
	else
		strconcat				(sizeof(m_save_name),m_save_name,save_name,SAVE_EXTENSION);
	string_path					file_name;
	FS.update_path				(file_name,"$game_saves$",m_save_name);

	IReader						*stream;
	stream						= FS.r_open(file_name);
	if (!stream) {
		Msg						("* Cannot find saved game %s",file_name);
		strcpy					(m_save_name,save);
		return					(false);
	}

	CHECK_OR_EXIT				(CSavedGameWrapper::valid_saved_game(*stream),make_string("%s\nSaved game version mismatch or saved game is corrupted",file_name));

	string512					temp;
	strconcat					(sizeof(temp),temp,CStringTable().translate("st_loading_saved_game").c_str()," \"",save_name,SAVE_EXTENSION,"\"");
	g_pGamePersistent->LoadTitle(temp);

	unload						();
#ifdef XR_PORT
	{ xr_load_part part("simulator made anew");
#endif
	reload						(m_section);
#ifdef XR_PORT
	}
#endif

	u32							source_count = stream->r_u32();
#ifdef XR_PORT
	save_size					= source_count;
#endif
	void						*source_data = xr_malloc(source_count);
#ifdef XR_PORT
	{ xr_load_part part("unpacking the save");
#endif
	rtc_decompress				(source_data,source_count,stream->pointer(),stream->length() - 3*sizeof(u32));
#ifdef XR_PORT
	}
#endif
	FS.r_close					(stream);
	load						(source_data, source_count, file_name);
	xr_free						(source_data);

#ifdef XR_PORT
	{ xr_load_part part("groups");
#endif
	groups().on_after_game_load	();
#ifdef XR_PORT
	}
#endif

	VERIFY						(graph().actor());
	
	Msg							("* Game %s is successfully loaded from file '%s' (%.3fs)",save_name, file_name,timer.GetElapsed_sec());

	return						(true);
}

void CALifeStorageManager::save	(NET_Packet &net_packet)
{
	prepare_objects_for_save	();

	shared_str					game_name;
	net_packet.r_stringZ		(game_name);
	save						(*game_name,!!net_packet.r_u8());
}

void CALifeStorageManager::prepare_objects_for_save	()
{
	Level().ClientSend			();
	Level().ClientSave			();
}
