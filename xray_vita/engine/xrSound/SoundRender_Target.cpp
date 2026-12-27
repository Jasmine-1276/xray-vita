#include "stdafx.h"
#pragma hdrstop

#include "SoundRender_Target.h"
#include "SoundRender_Core.h"
#include "SoundRender_Emitter.h"
#include "SoundRender_Source.h"

CSoundRender_Target::CSoundRender_Target(void)
{
	pEmitter		= 0;
	rendering		= FALSE;
	wave			= 0;
#ifdef XR_PORT
	stream			= 0;
#endif
}

CSoundRender_Target::~CSoundRender_Target(void)
{
	VERIFY				(wave==0);
}

BOOL CSoundRender_Target::_initialize()
{
	// Calc format
	wfx.wFormatTag			= WAVE_FORMAT_PCM;
	wfx.nChannels			= 1;
	wfx.nSamplesPerSec		= SoundRender->wfm.nSamplesPerSec;
	wfx.wBitsPerSample		= 16;
	wfx.nBlockAlign			= wfx.nChannels * wfx.wBitsPerSample / 8;
	wfx.nAvgBytesPerSec		= wfx.nSamplesPerSec * wfx.nBlockAlign;
	wfx.cbSize				= 0;
    return					TRUE;
}

void	CSoundRender_Target::start			(CSoundRender_Emitter* E)
{
	R_ASSERT		(E);

	// *** Initial buffer startup ***
	// 1. Fill parameters
	// 4. Load 2 blocks of data (as much as possible)
	// 5. Deferred-play-signal (emitter-exist, rendering-false)
	pEmitter		= E;
	rendering		= FALSE;
	//attach		();
}

void	CSoundRender_Target::render			()
{
	rendering		= TRUE;
}

void	CSoundRender_Target::stop			()
{
	dettach			();
	pEmitter		= NULL;
	rendering		= FALSE;
}

void	CSoundRender_Target::rewind			()
{
	R_ASSERT		(rendering);
}

void	CSoundRender_Target::update			()
{
	R_ASSERT		(pEmitter);
}

void	CSoundRender_Target::fill_parameters()
{
	VERIFY			(pEmitter);
//.	if (pEmitter->b2D){
//.		pEmitter->set_position(SoundRender->listener_position());
//.	}
}

extern int		ov_seek_func	(void *datasource, s64 offset, int whence);
extern size_t	ov_read_func	(void *ptr, size_t size, size_t nmemb, void *datasource);
extern int		ov_close_func	(void *datasource);
extern long		ov_tell_func	(void *datasource);

#ifdef XR_PORT
bool	xr_sound_log	= getenv("XR_SOUND_LOG")!=0;	// each sound file read when a sound starts
u64		xr_sound_open_count, xr_sound_open_ticks, xr_sound_open_longest, xr_sound_open_kb;
#endif
#ifdef XR_PORT
#include "../xrCore/stream_reader.h"
size_t	xr_stream_read	(void* ptr, size_t size, size_t nmemb, void* source)
{
	CStreamReader*	F		= (CStreamReader*)source;
	const size_t	blocks	= _min(size_t(F->elapsed())/size,nmemb);
	if (blocks)		F->r	(ptr,u32(blocks*size));
	return			blocks;
}
int		xr_stream_seek	(void* source, s64 offset, int whence)
{
	CStreamReader*	F		= (CStreamReader*)source;
	s64				to		= offset;
	if (whence==SEEK_CUR)	to += F->tell();
	if (whence==SEEK_END)	to += F->length();
	if (to<0 || to>s64(F->length()))	return -1;
	F->seek			(int(to));
	return			0;
}
int		xr_stream_close	(void*)			{ return 0; }
long		xr_stream_tell	(void* source)	{ return long(((CStreamReader*)source)->tell()); }
#endif
void	CSoundRender_Target::attach()
{
	VERIFY			(0==wave);
	VERIFY			(pEmitter);
	ov_callbacks ovc= {ov_read_func,ov_seek_func,ov_close_func,ov_tell_func};
#ifdef XR_PORT
	extern bool		xr_sound_log;
	const u64		began	= CPU::QPC();
#endif
#ifdef XR_PORT
	VERIFY			(0==stream);
	// 64 KB at a time: a long sound (4.5 MB at Cordon) was read whole from the card each time it started, 0.4 s
	stream			= FS.rs_open_window	(0,pEmitter->source->pname.c_str(),64*1024);
#ifndef __vita__
	// Test (XR_SOUND_CHECK): the sound decoded from the stream is the one decoded from the whole file
	static bool		check	= getenv("XR_SOUND_CHECK")!=0;
	if (stream && check)	{
		ov_callbacks	svc	= {xr_stream_read,xr_stream_seek,xr_stream_close,xr_stream_tell};
		ov_callbacks	ovc	= {ov_read_func,ov_seek_func,ov_close_func,ov_tell_func};
		IReader*		whole	= FS.r_open(pEmitter->source->pname.c_str());
		OggVorbis_File	a, b;
		ov_open_callbacks	(stream,&a,NULL,0,svc);
		ov_open_callbacks	(whole,&b,NULL,0,ovc);
		static char		ba[4096], bb[4096];
		long			total = 0; bool same = ov_pcm_total(&a,-1)==ov_pcm_total(&b,-1);
		for (int s; same;)	{
			int			na	= ov_read(&a,ba,sizeof(ba),0,2,1,&s), nb = 0;
			while (nb<na)	{ const int r = ov_read(&b,bb+nb,na-nb,0,2,1,&s); if (r<=0) break; nb += r; }
			if (na<=0)	{ same = nb==0 && ov_read(&b,bb,sizeof(bb),0,2,1,&s)<=0; break; }
			same		= na==nb && !memcmp(ba,bb,na); total += na;
		}
		// and a seek into the middle, as the cache does
		const s64		mid	= ov_pcm_total(&a,-1)/2;
		if (same && mid>0)	{ ov_pcm_seek(&a,mid); ov_pcm_seek(&b,mid); int s; const int na = ov_read(&a,ba,sizeof(ba),0,2,1,&s), nb = ov_read(&b,bb,sizeof(bb),0,2,1,&s); same = na==nb && !memcmp(ba,bb,na); }
		Msg				("* sound check: %s %s, %ld bytes",same?"same":"DIFFERENT",pEmitter->source->pname.c_str(),total);
		ov_clear		(&a); ov_clear(&b); FS.r_close(whole);
		stream->seek	(0);
	}
#endif
	if (stream)		{
		ov_callbacks	svc	= {xr_stream_read,xr_stream_seek,xr_stream_close,xr_stream_tell};
		ov_open_callbacks	(stream,&ovf,NULL,0,svc);
		const u64		d	= CPU::QPC()-began;
		xr_sound_open_count++; xr_sound_open_ticks += d; xr_sound_open_kb += 64;
		if (d>xr_sound_open_longest)	xr_sound_open_longest = d;
		if (xr_sound_log)	Msg("* sound streamed: %s, %d KB, %.1f ms",pEmitter->source->pname.c_str(),stream->length()/1024,float(d)*1000.f/float(CPU::qpc_freq));
		return;
	}
#endif
	wave			= FS.r_open		(pEmitter->source->pname.c_str()); 
	R_ASSERT3		(wave&&wave->length(),"Can't open wave file:",pEmitter->source->pname.c_str());
#ifdef XR_PORT
	{
		const u64	d	= CPU::QPC()-began;
		xr_sound_open_count++; xr_sound_open_ticks += d; xr_sound_open_kb += wave->length()/1024;
		if (d>xr_sound_open_longest)	xr_sound_open_longest = d;
	}
	if (xr_sound_log)	Msg("* sound opened: %s, %d KB, %.1f ms",pEmitter->source->pname.c_str(),wave->length()/1024,float(CPU::QPC()-began)*1000.f/float(CPU::qpc_freq));
#endif
 	ov_open_callbacks(wave,&ovf,NULL,0,ovc);
	VERIFY			(0!=wave);
}

void	CSoundRender_Target::dettach()
{
	if (wave)		{
		ov_clear		(&ovf);
		FS.r_close		(wave);
	}
#ifdef XR_PORT
	if (stream)		{
		ov_clear		(&ovf);
		FS.r_close		(stream);
		stream			= 0;
	}
#endif
}

