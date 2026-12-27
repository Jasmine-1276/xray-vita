// See xr_ahead.h. Looking a file up is done by the caller, as the list of files belongs to the game's threads; reading and unpacking by the thread.
#include "stdafx.h"
#pragma hdrstop
#include "xr_ahead.h"
#include <atomic>
#include <string>
#ifdef __vita__
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <pthread.h>
#include <semaphore.h>
#endif
XRCORE_API u32		xr_ahead_read = 0, xr_ahead_taken = 0, xr_ahead_waited = 0;
DWORD				xr_ahead_thread = 0;		// it must not look for what it reads itself
namespace {
struct piece
{
	string_path					name;
	CLocatorAPI::file			found;
	bool						model;
	IReader*					data;
	u32							size;
	std::atomic<int>			state;			// 0: free, 1: to be read, 2: ready
	std::vector<std::string>	textures;
};
const int			places = 24;
piece				pieces[places];
std::atomic<int>	used(0);					// r_open looks only at this while there is nothing
xrCriticalSection	lock;						// for "state" becoming 0 or 1 and for finding by name

piece*		find		(LPCSTR name)
{
	for (int i=0; i<places; i++)	if (pieces[i].state.load() && 0==strcmp(pieces[i].name,name))	return &pieces[i];
	return 0;
}
// The names in the chunks 2 (texture and shader) of an .ogf and of its parts (chunk 9). Packed chunks are left out: unpacking those is not for two threads at once
void		names		(const u8* p, const u8* end, int depth, std::vector<std::string>& to)
{
	while (end-p>=8)
	{
		u32			id, size;
		memcpy		(&id,p,4);	memcpy(&size,p+4,4);	p += 8;
		if (size>u32(end-p))	return;
		if (id==2 && depth!=1)	{ const void* z = memchr(p,0,size); if (z && z!=p) to.push_back(std::string((const char*)p)); }
		if ((id==9 && depth==0) || (depth==1 && !(id&0x80000000)))	names(p,p+size,depth+1,to);
		p			+= size;
	}
}
void		read		(piece& f)
{
	string_path		name;
	strcpy_s		(name,f.name);
	f.data			= FS.open_found(name,f.found);
	f.textures.clear	();
	if (f.data && f.model)	names((const u8*)f.data->pointer(),(const u8*)f.data->pointer()+f.data->length(),0,f.textures);
	f.size			= f.data?f.data->length():0;
	xr_ahead_read++;
	f.state.store	(2);
}
#ifdef __vita__
SceUID		wake = -1;
void		wait		()	{ sceKernelWaitSema(wake,1,0); }
void		rouse		()	{ sceKernelSignalSema(wake,1); }
#else
sem_t		wake;
void		wait		()	{ sem_wait(&wake); }
void		rouse		()	{ sem_post(&wake); }
#endif
void		work		()
{
	xr_ahead_thread	= GetCurrentThreadId();
	for (int next=0;;)
	{
		wait		();
		for (int i=0; i<places; i++, next=(next+1)%places)	if (pieces[next].state.load()==1)	read(pieces[next]);
	}
}
void		start		()
{
	static bool		started = false;
	if (started)	return;
	started			= true;
#ifdef __vita__
	wake			= sceKernelCreateSema("ahead",0,0,1000,0);
	const SceUID	thread = sceKernelCreateThread("ahead",[](SceSize,void*)->int { work(); return 0; },0x10000100+30,32<<10,0,SCE_KERNEL_CPU_MASK_USER_2,0);	// below the textures' and the gyro's
	const bool		fourth = sceKernelChangeThreadCpuAffinityMask(thread,SCE_KERNEL_CPU_MASK_SYSTEM)>=0;	// as in platform/src/xr_stream.cpp
	const int		error = sceKernelStartThread(thread,0,0);
	Msg				("* [ahead] models' files are read ahead on the %s core%s",fourth?"fourth":"third",error<0?": NOT STARTED":"");
#else
	sem_init		(&wake,0,0);
	pthread_t		thread;
	pthread_create	(&thread,0,[](void*)->void* { work(); return 0; },0);
#endif
}
}
bool		xr_ahead_ask		(LPCSTR name, bool model)
{
	string_path		full;
	CLocatorAPI::file	found;
	if (!FS.find_file(name,full,found))	return false;
	start			();
	lock.Enter		();
	piece*			f = find(full);
	const bool		there = f!=0;
	for (int i=0; i<places && !f; i++)	if (!pieces[i].state.load())	f = &pieces[i];
	if (f && !there)
	{
		strcpy_s	(f->name,full);
		f->found	= found;	f->found.name = f->name;
		f->model	= model;	f->data = 0;	f->size = 0;
		used++;
		f->state.store	(1);
	}
	lock.Leave		();
	if (f && !there)	rouse();
	return			f!=0;
}
static void	full_name			(LPCSTR name, string_path& full)	{ strcpy_s(full,name); xr_strlwr(full); }
int			xr_ahead_state		(LPCSTR name)
{
	if (!used.load())	return 0;
	string_path		full;	full_name(name,full);
	lock.Enter		();
	const piece*	f = find(full);
	const int		state = f?f->state.load():0;
	lock.Leave		();
	return			state;
}
bool		xr_ahead_textures	(LPCSTR name, xr_vector<shared_str>& to)
{
	string_path		full;	full_name(name,full);
	lock.Enter		();
	const piece*	f = find(full);
	const bool		ready = f && f->state.load()==2;
	if (ready)		for (u32 i=0; i<f->textures.size(); i++)	to.push_back(shared_str(f->textures[i].c_str()));
	lock.Leave		();
	return			ready;
}
IReader*	xr_ahead_take		(LPCSTR name)			// "name" as in the list of files
{
	if (!used.load())	return 0;
	lock.Enter		();
	piece*			f = find(name);
	IReader*		R = 0;
	if (f)
	{
		if (f->state.load()==1)
		{
			const u64	from = CPU::QPC();
			while (f->state.load()==1)	Sleep(1);
			xr_ahead_waited	+= u32((CPU::QPC()-from)*1000000/CPU::qpc_freq);
		}
		R			= f->data;	f->data = 0;
		if (R)		xr_ahead_taken++;
		f->state.store	(0);
		used--;
	}
	lock.Leave		();
	return			R;
}
void		xr_ahead_drop		()
{
	if (!used.load())	return;
	lock.Enter		();
	for (int i=0; i<places; i++)	if (pieces[i].state.load()==2)	{ xr_delete(pieces[i].data); pieces[i].state.store(0); used--; }
	lock.Leave		();
}
u32			xr_ahead_bytes		()
{
	u32				all = 0;
	for (int i=0; i<places; i++)	if (pieces[i].state.load()==2)	all += pieces[i].size;
	return			all;
}
