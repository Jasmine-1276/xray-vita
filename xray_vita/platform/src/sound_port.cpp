// The output side of xrSound: a small software mixer in place of OpenAL. Emitters, streaming,
// the cache and what creatures hear are the original code.
#include "../../engine/xrSound/stdafx.h"
#include "../../engine/xrSound/SoundRender_Core.h"
#include "../../engine/xrSound/SoundRender_Emitter.h"
#include "../../engine/xrSound/SoundRender_Source.h"
#include "../../engine/xrSound/SoundRender_Target.h"
#ifdef __vita__
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#endif

xr_vector<u8> g_target_temp_data;
#include "../../engine/xrCore/stream_reader.h"
#include "sound_reader.h"
int xr_sound_beside = 1;  // "snd_beside": 0 reads and decodes within the sound update, as the original does

namespace {
const u32 mix_frames = 512;

struct voice {
    xr_vector<s16> block[sdef_target_count];
    u32 queued, done, first;  // blocks waiting, blocks finished, the one playing
    float at, step, left, right;
    bool playing;
};
xr_vector<voice*> voices;
pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;  // voices: the game thread and the output thread
float master = 1.f;
u32 rate;

// "profile": how long the game thread waits for the mixer to let go of the voices
extern bool xr_profile;
}  // namespace
u64 xr_sound_lock_waits, xr_sound_lock_us, xr_sound_lock_longest;
namespace {
u64 lock_now() {
#ifdef __vita__
    return sceKernelGetProcessTimeWide();
#else
    return 0;
#endif
}
struct guard {
    guard() {
        if (pthread_mutex_trylock(&lock) == 0) return;
        const u64 t = lock_now();
        pthread_mutex_lock(&lock);
        const u64 d = lock_now() - t;
        ++xr_sound_lock_waits; xr_sound_lock_us += d; if (d > xr_sound_lock_longest) xr_sound_lock_longest = d;
    }
    ~guard() { pthread_mutex_unlock(&lock); }
};

void mix(s16* out, u32 frames) {
    static float sum[mix_frames * 2];
    R_ASSERT(frames <= mix_frames);
    memset(sum, 0, frames * 2 * sizeof(float));
    guard g;
    for (voice* v : voices) {
        for (u32 i = 0; v->playing && i < frames;) {
            if (!v->queued) { v->playing = false; break; }  // the game thread fell behind; it starts the voice again
            const xr_vector<s16>& b = v->block[v->first];
            const u32 size = u32(b.size());
            for (; i < frames && u32(v->at) < size; ++i, v->at += v->step) {
                const float s = b[u32(v->at)];
                sum[i * 2] += s * v->left;
                sum[i * 2 + 1] += s * v->right;
            }
            if (u32(v->at) >= size) {
                v->at -= size;
                v->first = (v->first + 1) % sdef_target_count;
                --v->queued;
                ++v->done;
            }
        }
    }
    for (u32 i = 0; i < frames * 2; ++i) {
        float s = sum[i] * master;
        clamp(s, -32768.f, 32767.f);
        out[i] = s16(s);
    }
}

#ifdef __vita__
volatile bool run;
SceUID thread;
int output(SceSize, void*) {
    const int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, mix_frames, int(rate), SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) return port;
    static s16 buffers[2][mix_frames * 2];
    for (int i = 0; run; i ^= 1) {
        mix(buffers[i], mix_frames);
        sceAudioOutOutput(port, buffers[i]);
    }
    sceAudioOutReleasePort(port);
    return 0;
}
void start_output() {
    run = true;
    thread = sceKernelCreateThread("sound", output, 64, 32 << 10, 0, SCE_KERNEL_CPU_MASK_USER_2, 0);
    if (thread < 0) return;
    // The fourth core, if the CapUnlocker plugin (github.com/GrapheneCt/CapUnlocker) opens it.
    const bool fourth = sceKernelChangeThreadCpuAffinityMask(thread, SCE_KERNEL_CPU_MASK_SYSTEM) >= 0;
    Msg("* Sound runs on the %s core", fourth ? "fourth" : "third");
    sceKernelStartThread(thread, 0, 0);
}
void stop_output() {
    run = false;
    if (thread >= 0) { sceKernelWaitThreadEnd(thread, 0, 0); sceKernelDeleteThread(thread); }
}
void pass_time(float) {}
#else  // PC test: sound is mixed at the speed it would play, and can be recorded (XR_WAV=file)
FILE* wav;
u32 wav_bytes;
float owed;
void start_output() {
    if (const char* name = getenv("XR_WAV")) { wav = fopen(name, "wb"); u8 h[44] = {}; if (wav) fwrite(h, 1, 44, wav); }
}
void stop_output() {
    if (!wav) return;
    fseek(wav, 0, SEEK_SET);
    const u32 h[11] = {0x46464952, wav_bytes + 36, 0x45564157, 0x20746d66, 16, 0x00020001, rate, rate * 4, 0x00100004, 0x61746164, wav_bytes};
    fwrite(h, 4, 11, wav);
    fclose(wav);
    wav = 0;
}
void pass_time(float seconds) {
    s16 out[mix_frames * 2];
    for (owed += _min(seconds, 1.f) * rate; owed >= mix_frames; owed -= mix_frames) {
        mix(out, mix_frames);
        if (wav) wav_bytes += u32(fwrite(out, 1, sizeof out, wav));
    }
}
#endif

class target : public CSoundRender_Target {
    voice v;
    sound_reader* reader = 0;
    bool starting = false;  // the first block is still being read
    u32 started_at = 0;

    // Puts what the reading thread has finished into the cache
    void collect() {
        if (!reader) return;
        xr_vector<sound_reader::piece> done;
        { sound_reading::hold h; done.swap(reader->done); }
        CSoundRender_Source* s = reader->source;
        for (sound_reader::piece& p : done) {
            if (SoundRender->cache.request(s->CAT, p.line)) CopyMemory(SoundRender->cache.get_dataptr(s->CAT, p.line), p.data, p.bytes);
#ifndef __vita__
            static const bool check = getenv("XR_SOUND_CHECK") != 0;  // test: the same as decoded here
            if (check) {
                static u32 same, other;
                static char here[1 << 16];
                ZeroMemory(here, sizeof here);
                s->decompress_to(here, p.line, get_data());
                ++(memcmp(here, p.data, p.bytes) ? other : same);
                if ((same + other) % 200 == 0) Msg("* sound check beside: %u lines the same, %u not", same, other);
            }
#endif
            xr_free(p.data);
        }
    }
    // Is all of the block that starts at this position in the cache? Asks for what is not
    bool ready(u32 position, bool urgent) {
        CSoundRender_Source* s = pEmitter->source;
        const u32 line = SoundRender->cache.get_linesize(), total = s->dwBytesTotal;
        bool all = true;
        for (u32 left = u32(g_target_temp_data.size()); left && total;) {
            if (position >= total) {
                if (pEmitter->state != CSoundRender_Emitter::stPlayingLooped) break;
                position %= total;
            }
            const u32 n = _min(left, total - position);
            for (u32 l = position / line; l <= (position + n - 1) / line; ++l) {
                if (s->CAT.table[l % s->CAT.size] != CAT_FREE) { SoundRender->cache.request(s->CAT, l); continue; }  // keeps it
                if (!reader) reader = sound_reading::start(s);
                if (!reader) return true;  // no such file: as before
                sound_reading::ask(reader, l, urgent);
                all = false;
            }
            left -= n;
            position += n;
        }
        return all;
    }
    // Fills the empty blocks for which everything is there, in order, and has the rest read
    void refill() {
        collect();
        u32 empty, waiting;
        { guard g; empty = v.done; waiting = v.queued; }
        const u32 size = u32(g_target_temp_data.size());
        bool all = true;
        for (u32 k = 0, ahead = 0; k < empty; ++k) {
            all = ready(pEmitter->position + ahead * size, waiting + ahead == 0) && all;
            if (!all) { ++ahead; continue; }
            u32 index;
            { guard g; index = (v.first + v.queued) % sdef_target_count; }
            fill(index);
            guard g;
            --v.done;
            ++v.queued;
            ++waiting;
        }
        if (!starting || !waiting) return;
        starting = false;
        // It is heard this much later than it was started, so it also ends later
        const u32 late = SoundRender->Timer_Value - started_at;
        if (pEmitter->state == CSoundRender_Emitter::stPlaying) pEmitter->dwTimeStarted += late, pEmitter->dwTimeToStop += late;
    }
    void fill(u32 index) {
        if (!pEmitter) return;
        pEmitter->fill_block(&g_target_temp_data.front(), u32(g_target_temp_data.size()));
        guard g;
        const s16* s = (const s16*)&g_target_temp_data.front();
        v.block[index].assign(s, s + g_target_temp_data.size() / 2);
    }
    void restart() {
        { guard g; v.playing = false; v.queued = v.done = v.first = 0; v.at = 0; }
        if (xr_sound_beside) {
            { guard g; v.done = sdef_target_count; }
            starting = true;
            started_at = SoundRender->Timer_Value;
            refill();
            guard g;
            v.playing = v.queued != 0;
            return;
        }
        for (u32 i = 0; i < sdef_target_count; ++i) fill(i);
        guard g;
        v.queued = sdef_target_count;
        v.playing = true;
    }

public:
    BOOL _initialize() {
        CSoundRender_Target::_initialize();
        v.queued = v.done = v.first = 0;
        v.at = v.left = v.right = 0;
        v.step = 1;
        v.playing = false;
        guard g;
        voices.push_back(&v);
        return TRUE;
    }
    void _destroy() {
        guard g;
        voices.erase(std::find(voices.begin(), voices.end(), &v));
    }
    void start(CSoundRender_Emitter* e) {
        CSoundRender_Target::start(e);
        g_target_temp_data.resize(sdef_target_block * wfx.nAvgBytesPerSec / 1000);
    }
    void render() { restart(); CSoundRender_Target::render(); }
    void rewind() { CSoundRender_Target::rewind(); restart(); }
    void stop() {
        if (rendering) { guard g; v.playing = false; v.queued = v.done = 0; }
        sound_reading::close(reader);
        starting = false;
        CSoundRender_Target::stop();
    }
    void update() {
        CSoundRender_Target::update();
        if (xr_sound_beside) {
            refill();
            guard g;
            v.playing = v.queued != 0;
            return;
        }
        for (;;) {
            u32 index;
            { guard g; if (!v.done) break; index = (v.first + v.queued) % sdef_target_count; }
            fill(index);
            guard g;
            --v.done;
            ++v.queued;
        }
        guard g;
        v.playing = true;
    }
    void fill_parameters();
};

class core : public CSoundRender_Core {
public:
    Fvector position, right;

protected:
    void i_eax_set(const GUID*, u32, void*, u32) {}
    void i_eax_get(const GUID*, u32, void*, u32) {}
    void update_listener(const Fvector& P, const Fvector& D, const Fvector& N, float dt) {
        CSoundRender_Core::update_listener(P, D, N, dt);
        if (!position.similar(P)) { position.set(P); bListenerMoved = TRUE; }
        right.crossproduct(N, D).normalize_safe();
        pass_time(dt);
    }

public:
    core() { position.set(0, 0, 0); right.set(1, 0, 0); }
    void _initialize(u64 window) {
        ZeroMemory(&wfm, sizeof wfm);
        psSoundFreq = sf_22K;  // half rate: a quarter of the decoding work, and the speakers are small
        wfm.nSamplesPerSec = rate = 22050;
        wfm.wFormatTag = WAVE_FORMAT_PCM;
        wfm.nChannels = 2;
        wfm.wBitsPerSample = 16;
        wfm.nBlockAlign = 4;
        wfm.nAvgBytesPerSec = rate * 4;
        CSoundRender_Core::_initialize(window);
        for (int i = 0; i < psSoundTargets; ++i) {
            CSoundRender_Target* t = xr_new<target>();
            t->_initialize();
            s_targets.push_back(t);
        }
        start_output();
    }
    void _clear() {
        if (bPresent) stop_output();
        sound_reading::end();
        CSoundRender_Core::_clear();
        for (CSoundRender_Target*& t : s_targets) { t->_destroy(); xr_delete(t); }
        s_targets.clear();
    }
    void set_master_volume(float f) { master = f; }
    const Fvector& listener_position() { return position; }
};
core* the_core;

// The distance model is OpenAL's default, "inverse distance clamped"
void target::fill_parameters() {
    CSoundRender_Target::fill_parameters();
    const CSound_params& p = pEmitter->p_source;
    Fvector to = p.position;
    float pan = 0, distance;
    if (pEmitter->b2D) distance = to.magnitude();
    else {
        to.sub(the_core->position);
        distance = to.magnitude();
        if (distance > EPS_L) pan = to.dotproduct(the_core->right) / distance;
    }
    const float near_by = _max(p.min_distance, EPS_L);
    clamp(distance, near_by, _max(p.max_distance, near_by));
    float gain = pEmitter->smooth_volume, pitch = p.freq;
    clamp(gain, EPS_S, 1.f);
    clamp(pitch, EPS_L, 2.f);
    gain *= near_by / (near_by + psSoundRolloff * (distance - near_by));
    guard g;
    v.step = pitch;
    v.left = gain * _sqrt(0.5f * (1 - pan));
    v.right = gain * _sqrt(0.5f * (1 + pan));
}
}  // namespace

void CSound_manager_interface::_create(u64 window) {
    the_core = xr_new<core>();
    SoundRender = the_core;
    Sound = the_core;
    if (strstr(Core.Params, "-nosound")) { SoundRender->bPresent = FALSE; return; }
    Sound->_initialize(window);
}

void CSound_manager_interface::_destroy() {
    Sound->_clear();
    xr_delete(the_core);
    SoundRender = 0;
    Sound = 0;
}
