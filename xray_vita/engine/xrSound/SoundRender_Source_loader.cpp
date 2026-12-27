#include "stdafx.h"
#pragma hdrstop

#include <msacm.h>

#include "SoundRender_Core.h"
#include "SoundRender_Source.h"

//	SEEK_SET	0	File beginning
//	SEEK_CUR	1	Current file pointer position
//	SEEK_END	2	End-of-file
int ov_seek_func(void *datasource, s64 offset, int whence)	
{
	switch (whence){
	case SEEK_SET: ((IReader*)datasource)->seek((int)offset);	 break;
	case SEEK_CUR: ((IReader*)datasource)->advance((int)offset); break;
	case SEEK_END: ((IReader*)datasource)->seek((int)offset + ((IReader*)datasource)->length()); break;
	}
	return 0; 
}
size_t ov_read_func(void *ptr, size_t size, size_t nmemb, void *datasource)
{ 
	IReader* F			= (IReader*)datasource; 
	size_t exist_block	= _max(0ul,iFloor(F->elapsed()/(float)size));
	size_t read_block	= _min(exist_block,nmemb);
	F->r				(ptr,(int)(read_block*size));	
	return read_block;
}
int ov_close_func(void *datasource)									
{	
	return 0; 
}
long ov_tell_func(void *datasource)									
{	
	return ((IReader*)datasource)->tell(); 
}

void CSoundRender_Source::decompress		(u32 line, OggVorbis_File* ovf)
{
	VERIFY	(ovf);
	// decompression of one cache-line
	u32		line_size		= SoundRender->cache.get_linesize();
	char*	dest			= (char*)	SoundRender->cache.get_dataptr	(CAT,line);
#ifdef XR_PORT
	decompress_to			(dest,line,ovf);
}
void CSoundRender_Source::decompress_to		(char* dest, u32 line, OggVorbis_File* ovf)
{
	u32		line_size		= SoundRender->cache.get_linesize();
#endif
	u32		buf_offs		= (psSoundFreq==sf_22K)?(line*line_size):(line*line_size)/2;
	u32		left_file		= dwBytesTotal - buf_offs;
	u32		left			= (u32)_min	(left_file,line_size);
	// seek
	u32	cur_pos				= u32	(ov_pcm_tell(ovf));
	if (cur_pos!=buf_offs){
		ov_pcm_seek			(ovf,buf_offs);
	}
	// decompress
	if (psSoundFreq==sf_22K)i_decompress_hr(ovf,dest,left);
	else					i_decompress_fr(ovf,dest,left);
}

#ifdef XR_PORT
#include "../xrCore/stream_reader.h"
extern size_t	xr_stream_read	(void* ptr, size_t size, size_t nmemb, void* source);	// SoundRender_Target.cpp
extern int		xr_stream_seek	(void* source, s64 offset, int whence);
extern int		xr_stream_close	(void*);
extern long		xr_stream_tell	(void* source);
// What LoadWave finds out about a sound: its length and the numbers in its comment. A level asks that of about 2000 sounds, and each was read
// from the memory card for it. Kept in $app_data_root$sound_facts.bin, for files in archives only: the archive's list has the checksum of the contents.
struct xr_sound_fact	{ u32 name, crc, real, packed, ptr; s64 pcm; float mn, mx, volume, ai; u32 type, sum; };
static xr_map<u64,xr_sound_fact>	facts;
static xrCriticalSection			facts_cs;
static bool							facts_read, facts_new;
static u32							facts_asked, facts_found, facts_wrong;
static const u32					facts_head[2] = {0x46535258,(1<<16)|u32(sizeof(xr_sound_fact))};
static u32		fact_sum			(const xr_sound_fact& f)	{ return crc32(&f,(u32)offsetof(xr_sound_fact,sum)); }
static u64		fact_key			(const xr_sound_fact& f)	{ return (u64(f.name)<<32)|f.crc; }
static bool		fact_begin			(LPCSTR name, const CLocatorAPI::file& found, xr_sound_fact& f)
{
	ZeroMemory		(&f,sizeof(f));
	if (0xffffffff==found.vfs || !found.crc)	return false;
	f.name = crc32(name,xr_strlen(name)); f.crc = found.crc; f.real = found.size_real; f.packed = found.size_compressed; f.ptr = found.ptr;
	return			true;
}
static bool		fact_find			(xr_sound_fact& f)
{
	facts_cs.Enter	();
	if (!facts_read)	{
		facts_read	= true;
		string_path	fn; FS.update_path(fn,"$app_data_root$","sound_facts.bin");
		if (FILE* in = fopen(fn,"rb"))	{
			u32		head[2] = {0,0}; xr_sound_fact r;
			if (1==fread(head,sizeof(head),1,in) && head[0]==facts_head[0] && head[1]==facts_head[1])
				while (1==fread(&r,sizeof(r),1,in))	if (r.sum==fact_sum(r))	facts[fact_key(r)] = r;
			fclose	(in);
		}
	}
	facts_asked++;
	xr_map<u64,xr_sound_fact>::iterator	i = facts.find(fact_key(f));
	const bool		ok = i!=facts.end() && i->second.real==f.real && i->second.packed==f.packed && i->second.ptr==f.ptr;
	if (ok)			{ f = i->second; facts_found++; }
	facts_cs.Leave	();
	return			ok;
}
static void		fact_keep			(xr_sound_fact& f)
{
	f.sum			= fact_sum(f);
	facts_cs.Enter	(); facts[fact_key(f)] = f; facts_new = true; facts_cs.Leave();
}
extern int		xr_rename			(const char* from, const char* to);	// win32_shim.cpp: knows the backslashes
void			xr_sound_facts_save	()		// Level.cpp: a level's objects are there
{
	facts_cs.Enter	();
	Msg				("* sounds: %u loaded, %u of them known from before%s",facts_asked,facts_found,getenv("XR_SOUND_CHECK")?(facts_wrong?", SOME WRONG":", none wrong"):"");
	if (facts_new)	{
		string_path	fn, part; FS.update_path(fn,"$app_data_root$","sound_facts.bin"); strconcat(sizeof(part),part,fn,".new");
		if (FILE* out = fopen(part,"wb"))	{
			bool	ok = 1==fwrite(facts_head,sizeof(facts_head),1,out);
			for (xr_map<u64,xr_sound_fact>::iterator i=facts.begin(); i!=facts.end(); ++i)	ok = 1==fwrite(&i->second,sizeof(i->second),1,out) && ok;
			ok		= !fclose(out) && ok;
			if (ok)	{ _unlink(fn); xr_rename(part,fn); } else _unlink(part);
		}
		facts_new	= false;
	}
	facts_cs.Leave	();
}
#endif
void CSoundRender_Source::LoadWave	(LPCSTR pName)
{
	pname					= pName;

	// Load file into memory and parse WAV-format
	OggVorbis_File			ovf;
	ov_callbacks ovc		= {ov_read_func,ov_seek_func,ov_close_func,ov_tell_func};
#ifdef XR_PORT
	// Only the start and the end are needed: a long file is not read whole for them
	string_path				found_name;
	CLocatorAPI::file		found;
	const bool				there	= FS.find_file(pname.c_str(),found_name,found);
	xr_sound_fact			fact, known;
	const bool				keep	= there && fact_begin(found_name,found,fact);
	known					= fact;
	const bool				have	= keep && fact_find(known);
	static const bool		check	= getenv("XR_SOUND_CHECK")!=0;
	if (have && !check)		{ TakeFacts(known.pcm,known.mn,known.mx,known.volume,known.type,known.ai); return; }
	CStreamReader*			window	= there && found.size_real>256*1024 ? FS.open_window(found,64*1024) : 0;
	IReader* wave			= window?0:FS.r_open	(pname.c_str());
	R_ASSERT3				(window||(wave&&wave->length()),"Can't open wave file:",pname.c_str());
	if (window)				{ ov_callbacks c = {xr_stream_read,xr_stream_seek,xr_stream_close,xr_stream_tell}; ov_open_callbacks(window,&ovf,NULL,0,c); }
	else					ov_open_callbacks	(wave,&ovf,NULL,0,ovc);
#else
	IReader* wave			= FS.r_open		(pname.c_str()); 
	R_ASSERT3				(wave&&wave->length(),"Can't open wave file:",pname.c_str());
	ov_open_callbacks		(wave,&ovf,NULL,0,ovc);
#endif

	vorbis_info* ovi		= ov_info(&ovf,-1);
	// verify
	R_ASSERT3				(ovi,"Invalid source info:",pName);
	R_ASSERT3				(ovi->channels==1,"Invalid source num channels:",pName);
	R_ASSERT3				(ovi->rate==44100,"Invalid source rate:",pName);

	WAVEFORMATEX wfxdest 	= SoundRender->wfm;
	wfxdest.nChannels		= u16(ovi->channels); 
	wfxdest.nBlockAlign		= wfxdest.nChannels * wfxdest.wBitsPerSample / 8;
	wfxdest.nAvgBytesPerSec = wfxdest.nSamplesPerSec * wfxdest.nBlockAlign;

	s64 pcm_total			= ov_pcm_total(&ovf,-1);
#ifdef XR_PORT
	fact.pcm				= pcm_total;
#endif
	if (psSoundFreq==sf_22K) pcm_total/=2;
	dwBytesTotal			= u32(pcm_total*wfxdest.nBlockAlign); 
	dwBytesPerMS			= wfxdest.nAvgBytesPerSec/1000;
//	dwBytesPerSec			= wfxdest.nAvgBytesPerSec;
	dwTimeTotal				= u32 ( sdef_source_footer + u64( (u64(dwBytesTotal)*u64(1000))/u64(wfxdest.nAvgBytesPerSec) ) );

	vorbis_comment*	ovm		= ov_comment(&ovf,-1);
#ifdef XR_PORT
	const bool	commented	= ovm->comments>0;
#endif
	if (ovm->comments){
		IReader F			(ovm->user_comments[0],ovm->comment_lengths[0]);
		u32 vers			= F.r_u32	();
        if (vers==0x0001){
			m_fMinDist		= F.r_float	();
			m_fMaxDist		= F.r_float	();
	        m_fBaseVolume	= 1.f;
			m_uGameType		= F.r_u32	();
			m_fMaxAIDist	= m_fMaxDist;
		}else if (vers==0x0002){
			m_fMinDist		= F.r_float	();
			m_fMaxDist		= F.r_float	();
			m_fBaseVolume	= F.r_float	();
			m_uGameType		= F.r_u32	();
			m_fMaxAIDist	= m_fMaxDist;
		}else if (vers==OGG_COMMENT_VERSION){
			m_fMinDist		= F.r_float	();
			m_fMaxDist		= F.r_float	();
            m_fBaseVolume	= F.r_float	();
			m_uGameType		= F.r_u32	();
			m_fMaxAIDist	= F.r_float	();
		}else{
			Log				("! Invalid ogg-comment version, file: ",pName);
		}
	}else{
		Log					("! Missing ogg-comment, file: ",pName);
	}
	R_ASSERT3((m_fMaxAIDist>=0.1f)&&(m_fMaxDist>=0.1f),"Invalid max distance.",pName);

	ov_clear				(&ovf);
#ifdef XR_PORT
	fact.mn = m_fMinDist; fact.mx = m_fMaxDist; fact.volume = m_fBaseVolume; fact.type = m_uGameType; fact.ai = m_fMaxAIDist;
	if (have)				{
		// test: what the table says is what the file says
		const u32			bytes = dwBytesTotal, per = dwBytesPerMS, time = dwTimeTotal;
		fact.sum			= fact_sum(fact);
		TakeFacts			(known.pcm,known.mn,known.mx,known.volume,known.type,known.ai);
		if (memcmp(&fact,&known,sizeof(fact)) || bytes!=dwBytesTotal || per!=dwBytesPerMS || time!=dwTimeTotal)	facts_wrong++;
	} else if (keep && commented)	fact_keep(fact);
	if (window)				FS.r_close	(window);	else
#endif
	FS.r_close				(wave);
}

#ifdef XR_PORT
#include "../xrCore/xr_slow.h"
void CSoundRender_Source::TakeFacts	(s64 pcm_total, float mn, float mx, float volume, u32 type, float ai)	// the same sums as in LoadWave
{
	WAVEFORMATEX wfxdest 	= SoundRender->wfm;
	wfxdest.nChannels		= 1;
	wfxdest.nBlockAlign		= wfxdest.nChannels * wfxdest.wBitsPerSample / 8;
	wfxdest.nAvgBytesPerSec = wfxdest.nSamplesPerSec * wfxdest.nBlockAlign;
	if (psSoundFreq==sf_22K) pcm_total/=2;
	dwBytesTotal			= u32(pcm_total*wfxdest.nBlockAlign);
	dwBytesPerMS			= wfxdest.nAvgBytesPerSec/1000;
	dwTimeTotal				= u32 ( sdef_source_footer + u64( (u64(dwBytesTotal)*u64(1000))/u64(wfxdest.nAvgBytesPerSec) ) );
	m_fMinDist = mn; m_fMaxDist = mx; m_fBaseVolume = volume; m_uGameType = type; m_fMaxAIDist = ai;
}
#endif
void CSoundRender_Source::load(LPCSTR name)
{
#ifdef XR_PORT
	xr_load_part	part("sounds");
#endif
	string_path			fn,N;
	strcpy				(N,name);
	strlwr				(N);
	if (strext(N))		*strext(N) = 0;

	fname				= N;

	strconcat			(sizeof(fn),fn,N,".ogg");
	if (!FS.exist("$level$",fn))	FS.update_path	(fn,"$game_sounds$",fn);


	if (!FS.exist(fn)){ 
		FS.update_path	(fn,"$game_sounds$","$no_sound.ogg");
    }

	LoadWave			(fn);		//.R_ASSERT(wave);
	SoundRender->cache.cat_create	(CAT, dwBytesTotal);

//	if (dwTimeTotal<100)					{
//		Msg	("! WARNING: Invalid wave length (must be at least 100ms), file: %s",fn);
//	}
}

void CSoundRender_Source::unload()
{
	SoundRender->cache.cat_destroy	(CAT);
    dwTimeTotal						= 0;
    dwBytesTotal					= 0;
    dwBytesPerMS					= 0;
}

