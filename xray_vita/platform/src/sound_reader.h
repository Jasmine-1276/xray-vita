#pragma once
// Reads and decodes sound files beside the game, on a thread of its own, one piece ("line" of the sound cache, 50 ms) after another.
// Opening a file, unpacking its header and decoding the first second took 30 to 100 ms on the Vita, and the frame waited for it.
// The game's side (sound_port.cpp) asks for lines ahead and puts the finished ones into the cache. It never waits.
struct sound_reader {
    struct piece { u32 line, bytes; u8* data; };
    CSoundRender_Source* source;
    string_path name;
    CLocatorAPI::file place;
    // only the reading thread
    OggVorbis_File ovf;
    IReader* whole;
    CStreamReader* stream;
    bool opened, good;
    // under the lock
    xr_vector<u32> asked;    // not finished yet
    xr_vector<piece> done;   // to be collected
};

extern int ov_seek_func(void*, s64, int);  // SoundRender_Source_loader.cpp
extern size_t ov_read_func(void*, size_t, size_t, void*);
extern int ov_close_func(void*);
extern long ov_tell_func(void*);

namespace sound_reading {
struct job { sound_reader* reader; u32 line; bool urgent; };
const u32 close_it = u32(-1);
pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t some = PTHREAD_COND_INITIALIZER, ended = PTHREAD_COND_INITIALIZER;
xr_vector<job> jobs;
xr_vector<sound_reader*> readers;
bool runs, stop;
struct hold {
    hold() { pthread_mutex_lock(&lock); }
    ~hold() { pthread_mutex_unlock(&lock); }
};

size_t stream_read(void* to, size_t size, size_t count, void* from) {
    CStreamReader* f = (CStreamReader*)from;
    const size_t n = _min(size_t(f->elapsed()) / size, count);
    if (n) f->r(to, u32(n * size));
    return n;
}
int stream_seek(void* from, s64 offset, int whence) {
    CStreamReader* f = (CStreamReader*)from;
    const s64 to = offset + (whence == SEEK_CUR ? s64(f->tell()) : whence == SEEK_END ? s64(f->length()) : 0);
    if (to < 0 || to > s64(f->length())) return -1;
    f->seek(int(to));
    return 0;
}
int keep_open(void*) { return 0; }
long stream_tell(void* from) { return long(((CStreamReader*)from)->tell()); }

void open(sound_reader& r) {
    r.opened = true;
    r.stream = FS.open_window(r.place, 64 * 1024);
    if (r.stream) {
        ov_callbacks c = {stream_read, stream_seek, keep_open, stream_tell};
        r.good = ov_open_callbacks(r.stream, &r.ovf, NULL, 0, c) == 0;
    } else {
        ov_callbacks c = {ov_read_func, ov_seek_func, ov_close_func, ov_tell_func};
        r.whole = FS.open_found(r.name, r.place);
        r.good = r.whole && ov_open_callbacks(r.whole, &r.ovf, NULL, 0, c) == 0;
    }
    if (!r.good) Msg("! Cannot read the sound %s", r.name);
}
void free_reader(sound_reader* r) {
    if (r->good) ov_clear(&r->ovf);
    if (r->stream) FS.r_close(r->stream);
    if (r->whole) FS.r_close(r->whole);
    for (sound_reader::piece& p : r->done) xr_free(p.data);
    xr_delete(r);
}

// PC with XR_SOUND_CHECK=1: how much stack the reading took (its pages begin as zeros). The Vita has no system memory to spare: with
// a stack of 1 MB vitaGL found none for its render targets and the game crashed at the first picture
void stack_used(const void* top) {
#ifndef __vita__
    if (!getenv("XR_SOUND_CHECK")) return;
    pthread_attr_t a; void* from; size_t bytes;
    pthread_getattr_np(pthread_self(), &a); pthread_attr_getstack(&a, &from, &bytes); pthread_attr_destroy(&a);
    size_t k = 0;
    while (k < bytes && !((const volatile char*)from)[k]) ++k;
    Msg("* [sound] the reading thread used at most %u KB of its stack", u32(((const char*)top - (const char*)from - k) >> 10));
#endif
}

void work(void*) {
    char top;
#ifdef __vita__
    // Below the game's threads and helpers, and not on the core of the main thread
    sceKernelChangeThreadPriority(0, 0x10000100 + 2);
    sceKernelChangeThreadCpuAffinityMask(0, SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2);
#endif
    pthread_mutex_lock(&lock);
    for (;;) {
        while (jobs.empty() && !stop) pthread_cond_wait(&some, &lock);
        if (stop) break;
        u32 k = 0;
        for (u32 i = 0; i < jobs.size(); ++i) if (jobs[i].urgent) { k = i; break; }
        const job j = jobs[k];
        jobs.erase(jobs.begin() + k);
        if (j.line == close_it) {
            readers.erase(std::find(readers.begin(), readers.end(), j.reader));
            pthread_mutex_unlock(&lock);
            free_reader(j.reader);
            pthread_mutex_lock(&lock);
            continue;
        }
        pthread_mutex_unlock(&lock);
        if (!j.reader->opened) open(*j.reader);
        sound_reader::piece p;
        p.line = j.line;
        p.bytes = SoundRender->cache.get_linesize();
        p.data = xr_alloc<u8>(p.bytes);
        ZeroMemory(p.data, p.bytes);
        if (j.reader->good) j.reader->source->decompress_to((char*)p.data, j.line, &j.reader->ovf);
        pthread_mutex_lock(&lock);
        j.reader->done.push_back(p);
        j.reader->asked.erase(std::find(j.reader->asked.begin(), j.reader->asked.end(), j.line));
    }
    stack_used(&top);
    runs = false;
    pthread_cond_broadcast(&ended);
    pthread_mutex_unlock(&lock);
}

// The game's side. The name is looked up here: the list of files is not made for several threads.
sound_reader* start(CSoundRender_Source* source) {
    sound_reader* r = xr_new<sound_reader>();
    r->source = source;
    r->whole = 0; r->stream = 0; r->opened = r->good = false;
    if (!FS.find_file(source->pname.c_str(), r->name, r->place)) { xr_delete(r); return 0; }
    hold h;
    if (!runs) { runs = true; stop = false; _beginthread(work, 128 << 10, 0); }
    readers.push_back(r);
    return r;
}
void ask(sound_reader* r, u32 line, bool urgent) {
    hold h;
    if (std::find(r->asked.begin(), r->asked.end(), line) != r->asked.end()) {
        if (urgent) for (job& j : jobs) if (j.reader == r && j.line == line) j.urgent = true;
        return;
    }
    r->asked.push_back(line);
    const job j = {r, line, urgent};
    jobs.push_back(j);
    pthread_cond_signal(&some);
}
void close(sound_reader*& r) {
    if (!r) return;
    hold h;
    for (u32 i = 0; i < jobs.size();) if (jobs[i].reader == r) jobs.erase(jobs.begin() + i); else ++i;
    const job j = {r, close_it, false};
    jobs.push_back(j);
    pthread_cond_signal(&some);
    r = 0;
}
void end() {  // the end of the game: before the sources and the cache go
    hold h;
    stop = true;
    pthread_cond_signal(&some);
    while (runs) pthread_cond_wait(&ended, &lock);
    jobs.clear();
    for (sound_reader* r : readers) free_reader(r);
    readers.clear();
}
}  // namespace sound_reading
