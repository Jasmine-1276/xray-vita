// Films. The game's own Theora player is replaced by one that reads .film files (xr_film_file.h) and lets the console's video hardware decode them.
#pragma once
class CStreamReader;
class CTheoraSurface {
    CStreamReader* file;
    u32 *sizes, w, h, as_w, as_h, rate, scale, count, largest;
    u32 next;           // the frame to be decoded next
    u32 start;
    BOOL playing, looped;
    void* decoder;      // while there is one: from the first frame needed on
    bool failed;
    u8* frame;          // a compressed one
    bool open();
    void rewind();
public:
    CTheoraSurface();
    ~CTheoraSurface();
    BOOL Load(const char* name);
    BOOL Update(u32 time);
    const void* picture();  // the last one, RGBA
    void Play(BOOL looped, u32 time);
    void Pause(BOOL) {}
    void Stop() { playing = FALSE; }
    BOOL IsPlaying() { return playing; }
    u32 Width(bool) { return w; }
    u32 Height(bool) { return h; }
    u32 as_width() { return as_w; }    // what the menu files take it for
    u32 as_height() { return as_h; }
};
class CAviPlayerCustom {
public:
    u32 m_dwWidth, m_dwHeight;
    CAviPlayerCustom() : m_dwWidth(16), m_dwHeight(16) {}
    BOOL Load(char*) { return TRUE; }
    BOOL NeedUpdate() { return FALSE; }
    BOOL GetFrame(BYTE**) { return FALSE; }
};

// platform/src/film_decoder.cpp: one film at a time
void* xr_film_open(unsigned w, unsigned h, unsigned largest);           // 0: not possible
bool xr_film_decode(void* d, const void* frame, unsigned size);         // false: no picture came out
const unsigned char* xr_film_picture(void* d);                          // the last picture, w * h * 4 bytes RGBA. Stays as it is until two more were asked for
void xr_film_close(void* d);
bool xr_film_busy();
