#include "stdafx.h"
#pragma hdrstop

#include <time.h>
#include "resource.h"
#include "log.h"

extern BOOL					LogExecCB		= TRUE;
static string_path			logFName		= "engine.log";
static BOOL 				no_log			= TRUE;
#ifdef PROFILE_CRITICAL_SECTIONS
	static xrCriticalSection	logCS(MUTEX_PROFILE_ID(log));
#else // PROFILE_CRITICAL_SECTIONS
	static xrCriticalSection	logCS;
#endif // PROFILE_CRITICAL_SECTIONS
xr_vector<shared_str>*		LogFile			= NULL;
static LogCallback			LogCB			= 0;
#ifdef XR_PORT
void (*xr_log_echo)(LPCSTR) = 0;	// the program around the engine can follow the log
#include "xr_slow.h"
int			xr_slow;
int			xr_slow_least = 1000;	// "r_slow_least": steps shorter than so many microseconds are not kept
xr_slow_kept	xr_slow_steps[96];
volatile long	xr_slow_count;
void xr_slow_note		(const char* what, const char* name, u64 ticks)
{
	if (!xr_slow || ticks*1000000<u64(CPU::qpc_freq)*u64(xr_slow_least))	return;
	const long			i = __sync_fetch_and_add(&xr_slow_count,1);
	if (i>=96)			return;
	xr_slow_kept&		k = xr_slow_steps[i];
	k.what = what; k.ticks = ticks; k.thread = GetCurrentThreadId();
	strncpy				(k.name,name?name:"",sizeof(k.name)-1);
}
int			xr_loading;
u64			xr_load_inner;
DWORD		xr_load_thread;
static xr_load_kind	xr_load_kinds[96];
void xr_load_note		(const char* name, u64 own)
{
	for (int i=0; i<96; i++)	{
		xr_load_kind&	k = xr_load_kinds[i];
		if (!k.times)	strncpy(k.name,name,sizeof(k.name)-1);
		else if (strncmp(k.name,name,sizeof(k.name)-1))	continue;
		k.own += own; k.times++; return;
	}
}
void xr_load_report		()
{
	const float			ms = 1000.f/float(CPU::qpc_freq);
	for (int n=0; n<30; n++)	{
		int				b = -1;
		for (int i=0; i<96; i++)	if (xr_load_kinds[i].times && (b<0 || xr_load_kinds[i].own>xr_load_kinds[b].own))	b = i;
		if (b<0)		break;
		if (float(xr_load_kinds[b].own)*ms>=20.f)	Msg("* [load] %.0f ms, %u times: %s",float(xr_load_kinds[b].own)*ms,xr_load_kinds[b].times,xr_load_kinds[b].name);
		xr_load_kinds[b].times = 0; xr_load_kinds[b].own = 0;
	}
	for (int i=0; i<96; i++)	{ xr_load_kinds[i].times = 0; xr_load_kinds[i].own = 0; }
}
// the same for the platform's files, which do not know the engine's types
unsigned long long	xr_slow_now	()	{ return xr_slow?CPU::QPC():0; }
void	xr_slow_since	(const char* what, const char* name, unsigned long long began)	{ if (began) xr_slow_note(what,name,CPU::QPC()-began); }
#endif

#ifdef XR_PORT
// Writes only the lines that are not in the file yet. Other threads may log meanwhile.
void FlushLog			(LPCSTR file_name)
{
	static xrCriticalSection	fileCS;
	static string_path		written_to;
	static u32				written;
	if (no_log || !LogFile)
		return;

	fileCS.Enter		();
	xr_vector<char>		text;
	logCS.Enter			();
	const bool			more = !xr_strcmp(file_name,written_to) && written<=LogFile->size();
	if (!more)			written = 0;
	for (u32 it=written; it<LogFile->size(); it++)	{
		LPCSTR			s = *((*LogFile)[it]);
		if (s)			text.insert(text.end(),s,s+xr_strlen(s));
		text.push_back	('\r');
		text.push_back	('\n');
	}
	written				= LogFile->size();
	logCS.Leave			();

	if (!more)	{
		strcpy_s		(written_to,file_name);
		IWriter*		f = FS.w_open(file_name);
		if (f)	{ if (text.size()) f->w(&*text.begin(),text.size()); FS.w_close(f); }
	}
	else if (text.size())	{
		string_path		path;
		strcpy_s		(path,file_name);
		FILE*			f = fopen(xr_strlwr(path),"ab");
		if (f)	{ fwrite(&*text.begin(),1,text.size(),f); fclose(f); }
	}
	fileCS.Leave		();
}
#else
void FlushLog			(LPCSTR file_name)
{
	if (no_log)
		return;

	logCS.Enter			();
	
	IWriter				*f = FS.w_open(file_name);
    if (f) {
        for (u32 it=0; it<LogFile->size(); it++)	{
			LPCSTR		s	= *((*LogFile)[it]);
			f->w_string	(s?s:"");
		}
        FS.w_close		(f);
    }

	logCS.Leave			();
}
#endif

void FlushLog			()
{
	FlushLog		(logFName);
}

void AddOne				(const char *split) 
{
	if(!LogFile)		
						return;

	logCS.Enter			();

#ifdef DEBUG
	OutputDebugString	(split);
	OutputDebugString	("\n");
#endif

//	DUMP_PHASE;
	{
		shared_str			temp = shared_str(split);
//		DUMP_PHASE;
		LogFile->push_back	(temp);
	}

	//exec CallBack
	if (LogExecCB&&LogCB)LogCB(split);
#ifdef XR_PORT
	if (xr_log_echo) xr_log_echo(split);
#endif

	logCS.Leave				();
}

void Log				(const char *s) 
{
	int		i,j;
	char	split[1024];

	for (i=0,j=0; s[i]!=0; i++) {
		if (s[i]=='\n') {
			split[j]=0;	// end of line
			if (split[0]==0) { split[0]=' '; split[1]=0; }
			AddOne(split);
			j=0;
		} else {
			split[j++]=s[i];
		}
	}
	split[j]=0;
	AddOne(split);
}

void __cdecl Msg		( const char *format, ...)
{
	va_list mark;
	string1024	buf;
	va_start	(mark, format );
	int sz		= _vsnprintf(buf, sizeof(buf)-1, format, mark ); buf[sizeof(buf)-1]=0;
    va_end		(mark);
	if (sz)		Log(buf);
}

void Log				(const char *msg, const char *dop) {
	char buf[1024];

	if (dop)	sprintf_s(buf,sizeof(buf),"%s %s",msg,dop);
	else		sprintf_s(buf,sizeof(buf),"%s",msg);

	Log		(buf);
}

void Log				(const char *msg, u32 dop) {
	char buf[1024];

	sprintf_s	(buf,sizeof(buf),"%s %d",msg,dop);
	Log			(buf);
}

void Log				(const char *msg, int dop) {
	char buf[1024];

	sprintf_s	(buf, sizeof(buf),"%s %d",msg,dop);
	Log		(buf);
}

void Log				(const char *msg, float dop) {
	char buf[1024];

	sprintf_s	(buf, sizeof(buf),"%s %f",msg,dop);
	Log		(buf);
}

void Log				(const char *msg, const Fvector &dop) {
	char buf[1024];

	sprintf_s	(buf,sizeof(buf),"%s (%f,%f,%f)",msg,dop.x,dop.y,dop.z);
	Log		(buf);
}

void Log				(const char *msg, const Fmatrix &dop)	{
	char	buf	[1024];

	sprintf_s	(buf,sizeof(buf),"%s:\n%f,%f,%f,%f\n%f,%f,%f,%f\n%f,%f,%f,%f\n%f,%f,%f,%f\n",msg,dop.i.x,dop.i.y,dop.i.z,dop._14_
																				,dop.j.x,dop.j.y,dop.j.z,dop._24_
																				,dop.k.x,dop.k.y,dop.k.z,dop._34_
																				,dop.c.x,dop.c.y,dop.c.z,dop._44_);
	Log		(buf);
}

void LogWinErr			(const char *msg, long err_code)	{
	Msg					("%s: %s",msg,Debug.error2string(err_code)	);
}

void SetLogCB			(LogCallback cb)
{
	LogCB				= cb;
}

LPCSTR log_name			()
{
	return				(logFName);
}

void InitLog()
{
	R_ASSERT			(LogFile==NULL);
	LogFile				= xr_new< xr_vector<shared_str> >();
}

void CreateLog			(BOOL nl)
{
    no_log				= nl;
	strconcat			(sizeof(logFName),logFName,Core.ApplicationName,"_",Core.UserName,".log");
	if (FS.path_exist("$logs$"))
		FS.update_path	(logFName,"$logs$",logFName);
	if (!no_log){
        IWriter *f		= FS.w_open	(logFName);
        if (f==NULL){
#ifdef XR_PORT
        	OutputDebugString	("Can't create log file.\n");
#else
        	MessageBox	(NULL,"Can't create log file.","Error",MB_ICONERROR);
#endif // XR_PORT
        	abort();
        }
        FS.w_close		(f);
    }
	LogFile->reserve		(128);
}

void CloseLog(void)
{
	FlushLog		();
 	LogFile->clear	();
	xr_delete		(LogFile);
}
