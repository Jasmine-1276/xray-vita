// Implementation of include/windows.h over POSIX. Runs on the Vita and on Linux.
#include <malloc.h>
#if defined(__x86_64__)
#include <sys/mman.h>
#include <algorithm>
#endif
#include <windows.h>

#include <dirent.h>
#include <errno.h>
#include <utime.h>
#include <string>
#include <vector>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#endif

#undef fopen

const char* xr_module_path = "";
const char* xr_command_line = "";
const char* xr_base_path = "";

xr_path::xr_path(const char* p) {
    size_t n = 0;
    const bool absolute = p[0] == '/' || p[0] == '\\' || strchr(p, ':');
    const char* const parts[] = {absolute ? "" : xr_base_path, p};
    for (const char* part : parts)
        for (; *part; ++part) {
            if (n + 1 >= sizeof s) xr_crt_overflow("xr_path");
            s[n++] = *part == '\\' ? '/' : *part;
        }
    s[n] = 0;
}

void xr_crt_overflow(const char* function) {
    char text[128];
    snprintf(text, sizeof text, "FATAL: buffer overflow stopped in %s\n", function);
    OutputDebugString(text);
    abort();
}

// Files -----------------------------------------------------------------------
FILE* xr_fopen(const char* name, const char* mode) { return fopen(xr_path(name), mode); }
int _open(const char* name, int flags, int mode) { return open(xr_path(name), flags, mode); }
int _unlink(const char* name) { return unlink(xr_path(name)); }
int _access(const char* name, int) {
    struct stat st;
    return stat(xr_path(name), &st);
}
int _mkdir(const char* name) { return mkdir(xr_path(name), 0777); }
int _rmdir(const char* name) { return rmdir(xr_path(name)); }
int _utime(const char* name, const _utimbuf* t) {
    utimbuf times;
    times.actime = t->actime;
    times.modtime = t->modtime;
    return utime(xr_path(name), &times);
}
int xr_rename(const char* from, const char* to) { return rename(xr_path(from), xr_path(to)); }

// Writes a whole file and waits until it is on the card. False if any of it failed; nothing is left behind then
bool xr_write_file(const char* name, const void* const* parts, const unsigned* sizes, int count) {
    const int fd = _open(name, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    bool ok = true;
    for (int i = 0; i < count && ok; i++) {
        const char* data = (const char*)parts[i];
        for (size_t left = sizes[i]; left && ok;) {
            const ssize_t n = write(fd, data, left);
            ok = n > 0;
            if (ok) data += n, left -= n;
        }
    }
    ok = fsync(fd) == 0 && ok;
    ok = close(fd) == 0 && ok;
    if (!ok) _unlink(name);
    return ok;
}
bool xr_file_info(const char* name, unsigned& size, unsigned& time) {
    struct stat st;
    if (stat(xr_path(name), &st)) return false;
    size = unsigned(st.st_size), time = unsigned(st.st_mtime);
    return true;
}
// Gives a finished file the name of an older one. The Vita's rename refuses a name that is taken
bool xr_put_in_place(const char* fresh, const char* name) {
    if (xr_rename(fresh, name) == 0) return true;
    _unlink(name);
    return xr_rename(fresh, name) == 0;
}

long _filelength(int fd) {
    struct stat st;
    return fstat(fd, &st) ? -1 : (long)st.st_size;
}

BOOL CopyFile(const char* from, const char* to, BOOL fail_if_exists) {
    if (fail_if_exists && _access(to, 0) == 0) return FALSE;
    FILE* in = xr_fopen(from, "rb");
    if (!in) return FALSE;
    FILE* out = xr_fopen(to, "wb");
    if (!out) {
        fclose(in);
        return FALSE;
    }
    std::vector<char> buffer(64 * 1024);
    bool ok = true;
    for (size_t n; (n = fread(buffer.data(), 1, buffer.size(), in)) > 0;) ok &= fwrite(buffer.data(), 1, n, out) == n;
    ok &= !ferror(in);
    fclose(in);
    return fclose(out) == 0 && ok;
}

// The Vita has no current directory, so the engine's is kept here.
static char current_directory[MAX_PATH] = "";
DWORD GetCurrentDirectory(DWORD size, char* out) {
    strcpy_s(out, size, current_directory);
    return (DWORD)strlen(out);
}
BOOL SetCurrentDirectory(const char* name) {
    strcpy_s(current_directory, sizeof current_directory, name);
    return TRUE;
}

struct FindHandle {
    DIR* dir;
    std::string folder;
};

int _findnext(intptr_t handle, _finddata_t* out) {
    FindHandle* h = (FindHandle*)handle;
    while (dirent* e = readdir(h->dir)) {
        if (strlen(e->d_name) >= sizeof out->name) continue;
        struct stat st;
        if (stat((h->folder + e->d_name).c_str(), &st)) continue;
        strcpy(out->name, e->d_name);
        out->attrib = S_ISDIR(st.st_mode) ? _A_SUBDIR : 0;
        out->size = (unsigned)st.st_size;
        out->time_write = st.st_mtime;
        return 0;
    }
    return -1;
}

// The engine only ever asks for "folder\*.*".
intptr_t _findfirst(const char* pattern, _finddata_t* out) {
    std::string folder = (const char*)xr_path(pattern);
    const size_t slash = folder.rfind('/');
    folder.erase(slash == std::string::npos ? 0 : slash + 1);
    DIR* dir = opendir(folder.empty() ? "." : folder.c_str());
    if (!dir) return -1;
    FindHandle* h = new FindHandle{dir, folder};
    if (_findnext((intptr_t)h, out) == 0) return (intptr_t)h;
    _findclose((intptr_t)h);
    return -1;
}

int _findclose(intptr_t handle) {
    FindHandle* h = (FindHandle*)handle;
    closedir(h->dir);
    delete h;
    return 0;
}

// A file and its mapping: the mapping reads through the file, which the engine closes after it. Several threads read at once.
// Of the files that are only read (the 22 archives) no more than FILES_OPEN are open at a time: an open file takes memory of the
// console's kernel, which has little, and only a few are read in the same minutes. The others are opened again when they are read.
const int FILES_OPEN = 8;
struct FileHandle {
    int fd = -1;
    FileHandle* file = nullptr;  // for a mapping: whose
    std::string name;            // of a file that is only read
    off_t at = 0;                // for ReadFile
    unsigned used = 0;
    FileHandle *next = nullptr;  // in read_files
    pthread_mutex_t lock;
    FileHandle() { pthread_mutex_init(&lock, 0); }
    ~FileHandle() { pthread_mutex_destroy(&lock); }
};
static pthread_mutex_t files_lock = PTHREAD_MUTEX_INITIALIZER;  // for read_files and "used"; taken with a file's own lock held
static FileHandle* read_files;
static unsigned files_used;

void __cdecl Msg(const char* format, ...);
// With h's lock held: its descriptor
static int descriptor(FileHandle* h) {
    if (h->name.empty()) return h->fd;
    pthread_mutex_lock(&files_lock);
    h->used = ++files_used;
    if (h->fd < 0) {
        for (;;) {
            int count = 0;
            FileHandle* oldest = nullptr;
            for (FileHandle* f = read_files; f; f = f->next)
                if (f != h && f->fd >= 0 && ++count && (!oldest || f->used < oldest->used)) oldest = f;
            if (count < FILES_OPEN || pthread_mutex_trylock(&oldest->lock)) break;  // one that is being read stays: one more for now
            close(oldest->fd);
            oldest->fd = -1;
            pthread_mutex_unlock(&oldest->lock);
        }
        h->fd = open(h->name.c_str(), O_RDONLY);
        if (h->fd < 0) {
            const int error = errno;
            pthread_mutex_unlock(&files_lock);
            Msg("! Cannot open %s: error %d", h->name.c_str(), error);
            return -1;
        }
    }
    const int fd = h->fd;
    pthread_mutex_unlock(&files_lock);
    return fd;
}

HANDLE CreateFile(const char* name, DWORD access, DWORD, void*, DWORD, DWORD, HANDLE) {
    FileHandle* h = new FileHandle;
    if (access & GENERIC_WRITE) h->fd = open(xr_path(name), O_RDWR);
    else h->name = xr_path(name);
    pthread_mutex_lock(&h->lock);
    const int fd = descriptor(h);
    pthread_mutex_unlock(&h->lock);
    if (fd < 0) {
        delete h;
        return INVALID_HANDLE_VALUE;
    }
    if (!h->name.empty()) {
        pthread_mutex_lock(&files_lock);
        h->next = read_files;
        read_files = h;
        pthread_mutex_unlock(&files_lock);
    }
    return h;
}
DWORD GetFileSize(HANDLE file, DWORD* high) {
    FileHandle* h = (FileHandle*)file;
    if (high) *high = 0;
    pthread_mutex_lock(&h->lock);
    const DWORD size = (DWORD)_filelength(descriptor(h));
    pthread_mutex_unlock(&h->lock);
    return size;
}
DWORD SetFilePointer(HANDLE file, LONG distance, LONG*, DWORD from) {
    FileHandle* h = (FileHandle*)file;
    h->at = (from == FILE_BEGIN ? 0 : h->at) + distance;
    return (DWORD)h->at;
}

static bool read_all(int fd, void* out, size_t size) {
    char* p = (char*)out;
    while (size) {
        const ssize_t n = read(fd, p, size);
        if (n <= 0) return false;
        p += n;
        size -= n;
    }
    return true;
}
static bool read_at(FileHandle* h, off_t at, void* out, size_t size) {
    pthread_mutex_lock(&h->lock);
    const int fd = descriptor(h);
    const bool ok = fd >= 0 && lseek(fd, at, SEEK_SET) == at && read_all(fd, out, size);
    const int error = errno;
    pthread_mutex_unlock(&h->lock);
    errno = error;
    return ok;
}
BOOL ReadFile(HANDLE file, void* out, DWORD size, DWORD* done, void*) {
    FileHandle* h = (FileHandle*)file;
    const bool ok = read_at(h, h->at, out, size);
    if (ok) h->at += size;
    if (done) *done = ok ? size : 0;
    return ok;
}

HANDLE CreateFileMapping(HANDLE file, void*, DWORD protect, DWORD, DWORD, const char*) {
    // Writes through a mapping would be lost, so refuse them.
    if (protect != PAGE_READONLY) return INVALID_HANDLE_VALUE;
    FileHandle* h = new FileHandle;
    h->file = (FileHandle*)file;
    return h;
}
void* MapViewOfFile(HANDLE mapping, DWORD, DWORD, DWORD offset, SIZE_T size) {
    FileHandle* h = ((FileHandle*)mapping)->file;
    if (size == 0) size = GetFileSize(h, 0) - offset;
    // The console reads up to three times faster into memory that begins at a multiple of 64 bytes (its cache lines); malloc's is 8 off that
    void* view = memalign(64, size);
    if (!view) view = malloc(size);  // this one also finds room outside the heap (app/spare_memory.cpp)
    if (!view) {
        Msg("! No memory for %u KB of a file", unsigned(size / 1024));
        return 0;
    }
    if (size >= (2u << 20)) Msg("* [file] %u KB of %s at %u KB, whole in memory", unsigned(size / 1024), h->name.c_str(), unsigned(offset / 1024));
    if (read_at(h, offset, view, size)) return view;
    Msg("! Cannot read %u KB of %s at %u: error %d", unsigned(size / 1024), h->name.c_str(), unsigned(offset), errno);
    free(view);
    return 0;
}
BOOL UnmapViewOfFile(const void* view) {
    free((void*)view);
    return TRUE;
}
BOOL CloseHandle(HANDLE handle) {
    FileHandle* h = (FileHandle*)handle;
    pthread_mutex_lock(&files_lock);
    for (FileHandle** f = &read_files; *f; f = &(*f)->next)
        if (*f == h) {
            *f = h->next;
            break;
        }
    pthread_mutex_unlock(&files_lock);
    if (h->fd >= 0) close(h->fd);
    delete h;
    return TRUE;
}
void GetSystemInfo(SYSTEM_INFO* out) {
    out->dwAllocationGranularity = 64 * 1024;
    out->dwPageSize = 4096;
    out->dwNumberOfProcessors = 3;  // the fourth core belongs to the system
}

// Time and threads --------------------------------------------------------------
BOOL QueryPerformanceCounter(LARGE_INTEGER* out) {
#ifdef __vita__
    out->QuadPart = (LONGLONG)sceKernelGetProcessTimeWide();
#else
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    out->QuadPart = t.tv_sec * 1000000LL + t.tv_nsec / 1000;
#endif
    return TRUE;
}
BOOL QueryPerformanceFrequency(LARGE_INTEGER* out) {
    out->QuadPart = 1000000;
    return TRUE;
}
DWORD timeGetTime() {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (DWORD)(t.QuadPart / 1000);
}
void Sleep(DWORD ms) {
#ifdef __vita__
    sceKernelDelayThread(ms ? ms * 1000 : 1);
#else
    usleep(ms * 1000);
#endif
}

void InitializeCriticalSection(CRITICAL_SECTION* cs) {
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&cs->mutex, &attr);
    pthread_mutexattr_destroy(&attr);
}

struct ThreadStart {
    void (*entry)(void*);
    void* arg;
};
static void* thread_main(void* p) {
    const ThreadStart start = *(ThreadStart*)p;
    delete (ThreadStart*)p;
    start.entry(start.arg);
    return 0;
}
uintptr_t _beginthread(void (*entry)(void*), unsigned stack, void* arg) {
    pthread_attr_t attr;
    pthread_attr_init(&attr);
#if defined(__x86_64__)
    // Test build: stacks must be below 4 GB too, see tests/game_pc.cpp
    const size_t bytes = std::max<size_t>(stack, 1 << 20);
    pthread_attr_setstack(&attr, mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0), bytes);
#else
    pthread_attr_setstacksize(&attr, stack ? std::max(stack, 64u << 10) : 1024u * 1024);  // 1 MB unless asked for less: physics takes a lot
#endif
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    ThreadStart* start = new ThreadStart{entry, arg};
    pthread_t thread;
    const int error = pthread_create(&thread, &attr, thread_main, start);
    pthread_attr_destroy(&attr);
    if (!error) return 1;
    delete start;
    return (uintptr_t)-1;
}
DWORD GetCurrentThreadId() {
#ifdef __vita__
    return (DWORD)sceKernelGetThreadId();
#else
    return (DWORD)(uintptr_t)pthread_self();
#endif
}

// Text --------------------------------------------------------------------------
void OutputDebugString(const char* text) {
    fputs(text, stdout);
    fflush(stdout);
}
char* strlwr(char* s) {
    for (char* p = s; *p; ++p)
        if (*p >= 'A' && *p <= 'Z') *p += 32;
    return s;
}
char* strupr(char* s) {
    for (char* p = s; *p; ++p)
        if (*p >= 'a' && *p <= 'z') *p -= 32;
    return s;
}
char* _ui64toa(unsigned long long value, char* out, int base) {
    char temp[65];
    int n = 0;
    do temp[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[value % base];
    while (value /= base);
    for (int i = 0; i < n; ++i) out[i] = temp[n - 1 - i];
    out[n] = 0;
    return out;
}
char* _i64toa(long long value, char* out, int base) {
    if (value < 0 && base == 10) {
        *out = '-';
        _ui64toa(0ULL - (unsigned long long)value, out + 1, base);
        return out;
    }
    return _ui64toa(value, out, base);
}
#ifndef __vita__  // newlib has this one
char* itoa(int value, char* out, int base) {
    return base == 10 ? _i64toa(value, out, base) : _ui64toa((unsigned)value, out, base);
}
#endif
int vsprintf_s(char* out, size_t size, const char* format, va_list args) {
    const int n = vsnprintf(out, size, format, args);
    if (n < 0 || (size_t)n >= size) xr_crt_overflow("vsprintf_s");
    return n;
}
int sprintf_s(char* out, size_t size, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int n = vsprintf_s(out, size, format, args);
    va_end(args);
    return n;
}
void _strdate(char* out) {
    const time_t now = time(0);
    tm t;
    localtime_r(&now, &t);
    strftime(out, 9, "%m/%d/%y", &t);
}
void _strtime(char* out) {
    const time_t now = time(0);
    tm t;
    localtime_r(&now, &t);
    strftime(out, 9, "%H:%M:%S", &t);
}

static void copy_part(char* out, const char* from, const char* to, size_t size) {
    if (!out) return;
    if ((size_t)(to - from) >= size) xr_crt_overflow("_splitpath");
    memcpy(out, from, to - from);
    out[to - from] = 0;
}
void _splitpath(const char* path, char* drive, char* dir, char* name, char* ext) {
    const char* end = path + strlen(path);
    const char* colon = strchr(path, ':');
    const char* after_drive = colon ? colon + 1 : path;
    const char* base = after_drive;
    for (const char* p = after_drive; *p; ++p)
        if (*p == '\\' || *p == '/') base = p + 1;
    const char* dot = strrchr(base, '.');
    if (!dot) dot = end;
    copy_part(drive, path, after_drive, _MAX_DRIVE);
    copy_part(dir, after_drive, base, _MAX_DIR);
    copy_part(name, base, dot, _MAX_FNAME);
    copy_part(ext, dot, end, _MAX_EXT);
}

// --- Messages, the pointer and the clock
static volatile bool quit;
void PostQuitMessage(int) { quit = true; }
BOOL PeekMessage(MSG* out, HWND, UINT, UINT, UINT) {
    out->message = quit ? WM_QUIT : 0;
    return quit;
}
int MessageBox(HWND, const char* text, const char* caption, UINT) {
    fprintf(stderr, "%s: %s\n", caption, text);
    return 1;
}
static POINT cursor = {480, 272};
BOOL GetCursorPos(POINT* out) { *out = cursor; return TRUE; }
BOOL SetCursorPos(int x, int y) { cursor.x = x; cursor.y = y; return TRUE; }
void GetLocalTime(SYSTEMTIME* out) {
    const time_t now = time(0);
    tm t;
    localtime_r(&now, &t);
    const SYSTEMTIME s = {WORD(t.tm_year + 1900), WORD(t.tm_mon + 1), WORD(t.tm_wday), WORD(t.tm_mday), WORD(t.tm_hour), WORD(t.tm_min), WORD(t.tm_sec), 0};
    *out = s;
}
