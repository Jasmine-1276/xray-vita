// The small part of Win32 and the MSVC runtime that xrCore and xrCDB use, over POSIX.
// Not a general replacement: anything missing should fail to compile, not do nothing.
#pragma once
#include <ctype.h>
#include <errno.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include <fcntl.h>
#include <unistd.h>

// newlib's ctype.h defines these as macros, and the engine uses them as template
// parameter names. libstdc++ needs them once, so let it finish first.
#include <deque>
#include <functional>
#include <locale>
#include <map>
#include <set>
#undef _U
#undef _L
#undef _N
#undef _S
#undef _P
#undef _C
#undef _X
#undef _B

#define _WINDOWS_

// The game is built without exceptions, as the original release was: blocks that would catch
// one are never entered. (libstdc++ spells its own __try and __catch.)
#if !__cpp_exceptions
#include <exception>
#define try if (true)
#define catch(x) else if (false)
#undef __try
#define __try if (true)
#define __except(x) else if (false)
#endif

// Compiler keywords
#define __int64 long long
#define __cdecl
#define _cdecl
#define __stdcall
#define __fastcall
#define __thiscall
#define WINAPI
#define CALLBACK
#define __forceinline inline __attribute__((always_inline))
#define __declspec(x) XR_DECLSPEC_##x
#define XR_DECLSPEC_noinline __attribute__((noinline))
#define XR_DECLSPEC_align(n) __attribute__((aligned(n)))
#define XR_DECLSPEC_dllimport
#define XR_DECLSPEC_dllexport
#define XR_DECLSPEC_novtable
#define XR_DECLSPEC_nothrow
#define XR_DECLSPEC_thread __thread
#define _W64
#define __debugbreak() __builtin_trap()
inline void DebugBreak() { __builtin_trap(); }

typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef uint32_t DWORD;
typedef int32_t LONG;
typedef uint32_t ULONG;
typedef unsigned int UINT;
typedef int INT;
typedef float FLOAT;
typedef char CHAR;
typedef short SHORT;
typedef wchar_t WCHAR;
typedef long long LONGLONG;
typedef intptr_t INT_PTR, LONG_PTR;
typedef uintptr_t UINT_PTR, ULONG_PTR, DWORD_PTR;
typedef size_t SIZE_T;
typedef void *HANDLE, *HMODULE, *HINSTANCE, *HWND, *LPVOID, *PVOID;
typedef const void* LPCVOID;
typedef char *LPSTR, *PSTR;
typedef const char *LPCSTR, *PCSTR;
typedef const wchar_t* LPCWSTR;
typedef BYTE* LPBYTE;
typedef DWORD* LPDWORD;
typedef LONG HRESULT;
typedef struct tagRECT { LONG left, top, right, bottom; } RECT;
typedef struct tagPOINT { LONG x, y; } POINT;
typedef union { struct { DWORD LowPart; LONG HighPart; }; LONGLONG QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;

typedef UINT_PTR WPARAM;
typedef LONG_PTR LPARAM, LRESULT;
typedef WORD* LPWORD;
typedef WORD ATOM;
typedef void *HDC, *HFONT, *HBRUSH, *HICON, *HCURSOR, *HGLOBAL, *HMENU, *HBITMAP, *HKEY, *HRSRC, *HGDIOBJ, *HMONITOR;
typedef DWORD COLORREF;
typedef unsigned long long ULONGLONG, DWORD64, UINT64;
typedef unsigned char UCHAR;
typedef unsigned short USHORT;
typedef short* PSHORT;
typedef BOOL* LPBOOL;
typedef DWORD* PDWORD;
typedef RECT* LPRECT;
typedef const RECT* LPCRECT;
typedef POINT* LPPOINT;
struct SIZE { LONG cx, cy; };
struct GUID { DWORD Data1; WORD Data2, Data3; BYTE Data4[8]; };
inline bool operator==(const GUID& a, const GUID& b) { return !memcmp(&a, &b, sizeof a); }
inline bool operator!=(const GUID& a, const GUID& b) { return !(a == b); }
typedef GUID CLSID, IID;
typedef const GUID& REFGUID;
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };
void GetLocalTime(SYSTEMTIME* out);
#define WM_USER 0x0400
#define RGB(r, g, b) ((COLORREF)((BYTE)(r) | ((WORD)(BYTE)(g) << 8) | ((DWORD)(BYTE)(b) << 16)))
#define CP_ACP 0
#define E_NOTIMPL ((HRESULT)0x80004001)
#define E_OUTOFMEMORY ((HRESULT)0x8007000E)
#define S_FALSE 1
inline BOOL SetRect(RECT* r, int l, int t, int rt, int b) { r->left = l; r->top = t; r->right = rt; r->bottom = b; return 1; }
inline BOOL IsRectEmpty(const RECT* r) { return r->right <= r->left || r->bottom <= r->top; }
inline BOOL OffsetRect(RECT* r, int x, int y) { r->left += x; r->right += x; r->top += y; r->bottom += y; return 1; }
inline BOOL SwitchToThread() { sched_yield(); return 1; }
inline DWORD GetCurrentProcessId() { return 1; }
// The pointer the menus use, moved by the sticks or the touch screen
BOOL GetCursorPos(POINT* out);
BOOL SetCursorPos(int x, int y);
inline int ShowCursor(BOOL) { return 0; }

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define VOID void
#define CONST const
#define MAX_PATH 260
#define _MAX_PATH 260
#define _MAX_DRIVE 16   // device names such as "ux0:" are longer than "C:"
#define _MAX_DIR 256
#define _MAX_FNAME 256
#define _MAX_EXT 256
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define S_OK 0
#define E_FAIL ((HRESULT)0x80004005)
#define FAILED(hr) ((HRESULT)(hr) < 0)
#define SUCCEEDED(hr) ((HRESULT)(hr) >= 0)
#define LOWORD(l) ((WORD)((DWORD_PTR)(l) & 0xffff))
#define HIWORD(l) ((WORD)((DWORD_PTR)(l) >> 16))

// What is left of the message loop: PostQuitMessage ends CRenderDevice::Run
struct MSG { UINT message; WPARAM wParam; LPARAM lParam; };
#define WM_QUIT 0x0012
#define WA_INACTIVE 0
#define PM_NOREMOVE 0
#define PM_REMOVE 1
BOOL PeekMessage(MSG* out, HWND, UINT, UINT, UINT);
void PostQuitMessage(int code);
inline void TranslateMessage(const MSG*) {}
inline void DispatchMessage(const MSG*) {}
#define MB_OK 0
#define MB_ICONERROR 0
int MessageBox(HWND, const char* text, const char* caption, UINT);
inline HANDLE GetCurrentProcess() { return (HANDLE)-1; }
inline BOOL TerminateProcess(HANDLE, UINT code) { _exit((int)code); }

// Files. Every path goes through xr_path, which turns '\' into '/'.
struct xr_path {
    char s[1024];
    explicit xr_path(const char* p);
    operator const char*() const { return s; }
};
FILE* xr_fopen(const char* name, const char* mode);
#define fopen xr_fopen
typedef int errno_t;
inline errno_t fopen_s(FILE** f, const char* name, const char* mode) {
    *f = xr_fopen(name, mode);
    return *f ? 0 : errno;
}
#define _SH_DENYNO 0
#define _SH_DENYWR 0
#define SH_DENYNO 0
#define SH_DENYWR 0
#ifndef O_BINARY
#define O_BINARY 0
#endif
#define O_SEQUENTIAL 0
#define _O_BINARY O_BINARY
#define _O_RDONLY O_RDONLY
#define _O_WRONLY O_WRONLY
#define _O_TRUNC O_TRUNC
#define _O_CREAT O_CREAT
#define _S_IREAD 0400
#define _S_IWRITE 0200
int _open(const char* name, int flags, int mode = 0666);
inline int _sopen(const char* name, int flags, int, int mode = 0666) { return _open(name, flags, mode); }
long _filelength(int fd);
#define filelength _filelength
#define _read read
#define _write write
#define _close close
#define _fdopen fdopen
#define FILE_ATTRIBUTE_READONLY 1
#define FILE_ATTRIBUTE_NORMAL 128
inline DWORD GetFileAttributes(const char*) { return 0; }  // there are no read-only files here
inline BOOL SetFileAttributes(const char*, DWORD) { return TRUE; }
inline FILE* _fsopen(const char* name, const char* mode, int) { return xr_fopen(name, mode); }
int _unlink(const char* name);
int _access(const char* name, int mode);
int _mkdir(const char* name);
int _rmdir(const char* name);
struct _utimbuf { time_t actime, modtime; };
int _utime(const char* name, const _utimbuf* times);
int xr_rename(const char* from, const char* to);
bool xr_write_file(const char* name, const void* const* parts, const unsigned* sizes, int count);
bool xr_put_in_place(const char* fresh, const char* name);
bool xr_file_info(const char* name, unsigned& size, unsigned& time);
BOOL CopyFile(const char* from, const char* to, BOOL fail_if_exists);
inline BOOL DeleteFile(const char* name) { return _unlink(name) == 0; }
DWORD GetCurrentDirectory(DWORD size, char* out);
BOOL SetCurrentDirectory(const char* name);

typedef int64_t __time64_t;
struct _finddata_t {
    unsigned attrib;
    time_t time_write;
    unsigned size;
    char name[MAX_PATH];
};
typedef _finddata_t _finddata32_t;
#define _A_SUBDIR 0x10
#define _A_HIDDEN 0x02
intptr_t _findfirst(const char* pattern, _finddata_t* out);
int _findnext(intptr_t handle, _finddata_t* out);
int _findclose(intptr_t handle);

// Read-only file mappings. The engine maps archives in windows of a few hundred KB.
// There is no mmap here, so a view is a buffer filled by reading the file.
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1
#define FILE_SHARE_WRITE 2
#define FILE_FLAG_NO_BUFFERING 0
#define FILE_MAP_ALL_ACCESS 0xf001f
#define PAGE_READWRITE 4
#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define INVALID_SET_FILE_POINTER ((DWORD)-1)
#define OPEN_EXISTING 3
#define FILE_MAP_READ 4
#define PAGE_READONLY 2
struct SYSTEM_INFO { DWORD dwAllocationGranularity; DWORD dwPageSize; DWORD dwNumberOfProcessors; };
void GetSystemInfo(SYSTEM_INFO* out);
HANDLE CreateFile(const char* name, DWORD access, DWORD share, void*, DWORD disposition, DWORD, HANDLE);
DWORD SetFilePointer(HANDLE file, LONG distance, LONG* high, DWORD from);
BOOL ReadFile(HANDLE file, void* out, DWORD size, DWORD* done, void*);
DWORD GetFileSize(HANDLE file, DWORD* high);
HANDLE CreateFileMapping(HANDLE file, void*, DWORD protect, DWORD, DWORD, const char*);
void* MapViewOfFile(HANDLE mapping, DWORD access, DWORD offset_high, DWORD offset_low, SIZE_T size);
BOOL UnmapViewOfFile(const void* view);
BOOL CloseHandle(HANDLE handle);

// Time
BOOL QueryPerformanceCounter(LARGE_INTEGER* out);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* out);
DWORD timeGetTime();
inline DWORD GetTickCount() { return timeGetTime(); }
void Sleep(DWORD ms);

// Threads
struct CRITICAL_SECTION { pthread_mutex_t mutex; };
void InitializeCriticalSection(CRITICAL_SECTION* cs);
inline void DeleteCriticalSection(CRITICAL_SECTION* cs) { pthread_mutex_destroy(&cs->mutex); }
inline void EnterCriticalSection(CRITICAL_SECTION* cs) { pthread_mutex_lock(&cs->mutex); }
inline void LeaveCriticalSection(CRITICAL_SECTION* cs) { pthread_mutex_unlock(&cs->mutex); }
inline BOOL TryEnterCriticalSection(CRITICAL_SECTION* cs) { return pthread_mutex_trylock(&cs->mutex) == 0; }
uintptr_t _beginthread(void (*entry)(void*), unsigned stack, void* arg);
DWORD GetCurrentThreadId();
inline LONG InterlockedExchange(volatile LONG* v, LONG n) { return __atomic_exchange_n(v, n, __ATOMIC_SEQ_CST); }
inline LONG InterlockedIncrement(volatile LONG* v) { return __sync_add_and_fetch(v, 1); }
inline LONG InterlockedDecrement(volatile LONG* v) { return __sync_sub_and_fetch(v, 1); }

// What the program is. The app sets these before it starts the engine.
extern const char* xr_module_path;
extern const char* xr_command_line;
extern const char* xr_base_path;  // in front of every relative path: the Vita has no current directory
inline const char* GetCommandLine() { return xr_command_line; }
inline HMODULE GetModuleHandle(const char*) { return 0; }
inline DWORD GetModuleFileName(HMODULE, char* out, DWORD size) { return (DWORD)snprintf(out, size, "%s", xr_module_path); }
inline BOOL GetUserName(char* out, DWORD* size) { return snprintf(out, *size, "player") > 0; }
inline BOOL GetComputerName(char* out, DWORD* size) { return snprintf(out, *size, "vita") > 0; }

void OutputDebugString(const char* text);
inline DWORD GetLastError() { return (DWORD)errno; }

struct xr_errlist { const char* operator[](int e) const { return strerror(e); } };
#define _sys_errlist xr_errlist()
#define __assume(x) ((x) ? (void)0 : __builtin_unreachable())

// MSVC string functions
void _strdate(char* out);
void _strtime(char* out);
#define _tzset tzset
#define _vsnprintf vsnprintf
#define _snprintf snprintf
#define stricmp strcasecmp
#define _stricmp strcasecmp
#define strcmpi strcasecmp
#define _strcmpi strcasecmp
#define strnicmp strncasecmp
#define _strnicmp strncasecmp
#define _strdup strdup
#define _isnan(x) __builtin_isnan(x)
#define _finite(x) __builtin_isfinite(x)
enum { _FPCLASS_SNAN = 1, _FPCLASS_QNAN = 2, _FPCLASS_NINF = 4, _FPCLASS_NN = 8, _FPCLASS_ND = 16, _FPCLASS_NZ = 32,
       _FPCLASS_PZ = 64, _FPCLASS_PD = 128, _FPCLASS_PN = 256, _FPCLASS_PINF = 512 };
inline int _fpclass(double v) {
    const bool neg = __builtin_signbit(v);
    switch (__builtin_fpclassify(0, 1, 2, 3, 4, v)) {
    case 0: return _FPCLASS_QNAN;
    case 1: return neg ? _FPCLASS_NINF : _FPCLASS_PINF;
    case 2: return neg ? _FPCLASS_NN : _FPCLASS_PN;
    case 3: return neg ? _FPCLASS_ND : _FPCLASS_PD;
    }
    return neg ? _FPCLASS_NZ : _FPCLASS_PZ;
}
#define _copysign copysign
#define _hypot hypot
#define _fileno fileno
#define _stat stat
#define _atoi64 atoll
#define _alloca alloca
#define _TRUNCATE ((size_t)-1)
#define __max(a, b) ((a) > (b) ? (a) : (b))
#define __min(a, b) ((a) < (b) ? (a) : (b))

char* strlwr(char* s);
char* strupr(char* s);
#define _strlwr strlwr
#define _strupr strupr
char* itoa(int value, char* out, int base);
#define _itoa itoa
char* _i64toa(long long value, char* out, int base);
char* _ui64toa(unsigned long long value, char* out, int base);
void _splitpath(const char* path, char* drive, char* dir, char* name, char* ext);

// The checked functions: they stop on overflow, as the originals do.
void xr_crt_overflow(const char* function);
inline errno_t strcpy_s(char* out, size_t size, const char* in) {
    const size_t n = strlen(in);
    if (n >= size) xr_crt_overflow("strcpy_s");
    memmove(out, in, n + 1);
    return 0;
}
inline errno_t strcat_s(char* out, size_t size, const char* in) {
    const size_t n = strlen(out);
    return strcpy_s(out + n, size - n, in);
}
inline errno_t strncpy_s(char* out, size_t size, const char* in, size_t count) {
    size_t n = strnlen(in, count == _TRUNCATE ? size : count);
    if (n >= size) {
        if (count != _TRUNCATE) xr_crt_overflow("strncpy_s");
        n = size - 1;
    }
    memcpy(out, in, n);
    out[n] = 0;
    return 0;
}
int vsprintf_s(char* out, size_t size, const char* format, va_list args);
int sprintf_s(char* out, size_t size, const char* format, ...) __attribute__((format(printf, 3, 4)));
inline errno_t _strlwr_s(char* s, size_t = 0) { strlwr(s); return 0; }
inline errno_t _strupr_s(char* s, size_t = 0) { strupr(s); return 0; }
inline errno_t _itoa_s(int v, char* out, size_t, int base) { itoa(v, out, base); return 0; }
inline char* strtok_s(char* s, const char* sep, char** next) { return strtok_r(s, sep, next); }
template <size_t N> errno_t strcpy_s(char (&out)[N], const char* in) { return strcpy_s(out, N, in); }
template <size_t N> errno_t strcat_s(char (&out)[N], const char* in) { return strcat_s(out, N, in); }
template <size_t N, class... A> int sprintf_s(char (&out)[N], const char* format, A... a) {
    return sprintf_s(out, N, format, a...);
}
