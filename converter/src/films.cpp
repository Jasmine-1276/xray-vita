// The films that the game shows: the logos, the intro, the dreams and the endings. ffmpeg, a program of its own that the user names, turns them
// from Theora into H.264, which the console decodes in hardware. It reads and writes through pipes, so there are no files to clear away.
#include "common.h"

#include <algorithm>

#include "../../xray_vita/platform/include/xr_film_file.h"

namespace {

const char* const kFilms[] = {"intro_stalker", "final_peace", "final_apocal", "final_immortal", "final_gold", "dream_rats", "final_to_monolith", "final_blind",
                              "dream_sarcofag", "dream_doctor", "dream_doctor_2", "intro_gsc", "thq_logo_hyuv"};  // the longest first: they take turns
const std::string kSounds = "sounds\\characters_voice\\scenario\\video\\";

u32 big(const Bytes& d, size_t at, int n) {
    u32 v = 0;
    for (int i = 0; i < n; ++i) v = v << 8 | get<u8>(d, at + i);
    return v;
}

// at: where Theora's first header is. The last page of its stream names the last frame, as a key frame's number and the frames since then
u32 count_frames(const Bytes& film, size_t at) {
    const int shift = (get<u8>(film, at + 40) & 3) << 3 | get<u8>(film, at + 41) >> 5;
    static const u8 page[] = {'O', 'g', 'g', 'S'};
    const auto next = [&](size_t from) { return size_t(std::search(film.begin() + from, film.end(), std::begin(page), std::end(page)) - film.begin()); };
    u32 stream = 0;
    for (size_t p = next(0); p < at; p = next(p + 4)) stream = get<u32>(film, p + 14);
    u64 last = 0;
    for (size_t p = next(0); p + 27 < film.size(); p = next(p + 4))
        if (const u64 n = get<u64>(film, p + 6); get<u32>(film, p + 14) == stream && n != ~0ull) last = std::max<u64>(last, (n >> shift) + (n & ((1ull << shift) - 1)));
    if (!last || last > 100000) throw std::runtime_error("its length is not as expected");
    return u32(last + 1);
}

// film: the original. sharp: the same one of the Enhanced Edition in 4K, if that is wanted. large: the decoder is started for the console's whole screen, so nothing need be
// made smaller. told: how far it is, 0 to 1
Bytes convert(const fs::path& ffmpeg, const std::vector<std::string>& encoder, const Bytes& film, const fs::path& sharp, bool large, const std::function<void(double)>& told) {
    // Theora's first header: the size, and the frames a second
    static const u8 mark[] = {0x80, 't', 'h', 'e', 'o', 'r', 'a'};
    const auto found = std::search(film.begin(), film.begin() + std::min<size_t>(film.size(), 8192), std::begin(mark), std::end(mark));
    if (found == film.begin() + std::min<size_t>(film.size(), 8192)) throw std::runtime_error("it is not a Theora film");
    const size_t at = size_t(found - film.begin());
    xr_film_head head = {{'X', 'F', 'M', '1'}, 0, 0, 0, 0, big(film, at + 22, 4), big(film, at + 26, 4), 0, 0};
    const u32 w = big(film, at + 14, 3), h = big(film, at + 17, 3);
    if (!w || !h || w > 960 || h > 720 || !head.rate || !head.scale) throw std::runtime_error("its size is not as expected");
    head.as_w = u16((w + 15) & ~15u), head.as_h = u16((h + 15) & ~15u);
    // The story's films stay as they are; the game enlarges them, smoothly or not, as the player likes. Only the two logos are too large for the decoder
    if (sharp.empty()) head.w = u16(std::min<int>(head.as_w, large ? XR_FILM_LARGE_W : XR_FILM_W)), head.h = u16(std::min<int>(head.as_h, large ? XR_FILM_LARGE_H : XR_FILM_H));
    else head.w = XR_FILM_LARGE_W, head.h = XR_FILM_LARGE_H;
    const u32 frames = count_frames(film, at);
    const auto text = [](auto n) { return std::to_string(n); };
    std::string filters = "pad=" + text(head.as_w) + ":" + text(head.as_h);
    if (w == 800 && h == 360) filters = "crop=800:352:0:0," + filters;  // GSC's logo: the original's last 8 rows are green
    if (head.w != head.as_w || head.h != head.as_h) filters += ",scale=" + text(head.w) + ":" + text(head.h) + ":flags=lanczos";
    std::vector<std::string> options = {"-hide_banner", "-loglevel", "error"}, from = {"-f", "ogg", "-i", "pipe:0"};
    if (!sharp.empty()) {  // some end a little before the original: the last picture stays as long as the sound, which is the original's
        const auto name = sharp.u8string();
        from = {"-hwaccel", "auto", "-i", std::string(name.begin(), name.end())};
        filters = "scale=" + text(head.w) + ":" + text(head.h) + ":flags=bicubic,tpad=stop_mode=clone:stop=60";
    }
    options.insert(options.end(), from.begin(), from.end());
    for (const std::string& o : {std::string("-an"), std::string("-fps_mode"), std::string("passthrough"), std::string("-vf"), filters + ",format=" + encoder[0], std::string("-frames:v"), text(frames)})
        options.push_back(o);
    options.insert(options.end(), encoder.begin() + 1, encoder.end());
    for (const char* o : {"-g", "60", "-bf", "0", "-f", "h264", "pipe:1"}) options.push_back(o);
    size_t seen = 0, made = 0;
    const Bytes h264 = run_program(ffmpeg, options, sharp.empty() ? film : Bytes(), [&](const Bytes& out) {
        for (; seen + 3 < out.size(); ++seen) made += !out[seen] && !out[seen + 1] && out[seen + 2] == 1 && (out[seen + 3] & 31) == 9;
        told(std::min(1., double(made) / frames));
    });
    // Each frame begins with a delimiter, 00 00 01 09, with or without another 00 before it
    std::vector<size_t> starts;
    for (size_t i = 0; i + 3 < h264.size(); ++i)
        if (!h264[i] && !h264[i + 1] && h264[i + 2] == 1 && (h264[i + 3] & 31) == 9) starts.push_back(i && !h264[i - 1] ? i - 1 : i);
    if (starts.size() != frames || starts[0]) throw std::runtime_error("ffmpeg's output is not as expected");
    starts.push_back(h264.size());
    head.count = u32(starts.size() - 1);
    Bytes out, sizes;
    for (size_t i = 0; i < head.count; ++i) {
        const u32 size = u32(starts[i + 1] - starts[i]);
        put(sizes, size);
        head.largest = std::max(head.largest, size);
    }
    put(out, head);
    out.insert(out.end(), sizes.begin(), sizes.end());
    out.insert(out.end(), h264.begin(), h264.end());
    return out;
}

}  // namespace

fs::path find_ffmpeg(const fs::path& named) {
    std::error_code e;
#ifdef _WIN32
    if (named.empty()) return {};
    const char* const names[] = {"ffmpeg.exe"};
#else
    const char* const names[] = {"ffmpeg"};
    if (named.empty()) {  // the one that the system has
        const char* path = std::getenv("PATH");
        std::string all = path ? path : "";
        for (size_t at = 0; at < all.size();) {
            const size_t end = std::min(all.find(':', at), all.size());
            const fs::path p = fs::path(all.substr(at, end - at)) / names[0];
            if (end > at && fs::is_regular_file(p, e)) return p;
            at = end + 1;
        }
        return {};
    }
#endif
    for (const char* n : names)
        for (const fs::path& p : {named, named / n, named / "bin" / n})
            if (lower(p.filename().string()) == n && fs::is_regular_file(p, e)) return fs::absolute(p, e);
    return {};
}

namespace {

// How to make H.264 with this ffmpeg, the first that it can: the pixel format, then the options. Each frame needs a delimiter, and none may be shown in another order
const std::vector<std::vector<std::string>> kEncoders = {
#ifdef _WIN32
    {"nv12", "-c:v", "h264_mf", "-rate_control", "quality", "-quality", "70"},
#else
    // Baseline as Windows' encoder makes it: the only kind that has run on the Vita's decoder
    {"yuv420p", "-c:v", "libx264", "-preset", "medium", "-crf", "20", "-profile:v", "baseline", "-refs", "1", "-x264-params", "aud=1"},
    {"yuv420p", "-c:v", "libopenh264", "-b:v", "3M", "-bsf:v", "h264_metadata=aud=insert"},
#endif
};

bool knows(const fs::path& program, const char* list, const std::string& name) {
    const Bytes said = run_program(program, {"-hide_banner", "-fps_mode", "passthrough", list}, {}, [](const Bytes&) {}, 10);
    return std::string_view(reinterpret_cast<const char*>(said.data()), said.size()).find(" " + name + " ") != std::string_view::npos;
}

// Empty if there is none
std::vector<std::string> encoder_of(const fs::path& program) {
    for (const auto& e : kEncoders)
        if (knows(program, "-encoders", e[2])) return e;
    return {};
}

}  // namespace

std::string ffmpeg_fault(const fs::path& program) {
    try {
#ifdef _WIN32
        if (encoder_of(program).empty()) return "this FFmpeg lacks Windows' H.264 encoder (h264_mf).";
#else
        if (encoder_of(program).empty()) return "this FFmpeg lacks an H.264 encoder (libx264 or libopenh264).";
#endif
        if (!knows(program, "-decoders", "theora")) return "this FFmpeg cannot read the game's movies (theora).";
    } catch (const std::exception&) {
        return "this FFmpeg does not start or is too old. Version 5.1 or later is needed.";
    }
    return {};
}

void convert_films(const GameFiles& files, const fs::path& ffmpeg, const fs::path& enhanced, const fs::path& to) {
    std::vector<std::pair<std::string, Bytes>> items;
    u64 all = 0;
    for (const char* name : kFilms) {
        const std::string film = std::string("textures\\intro\\") + name + ".ogm";
        if (!files.has(film)) continue;
        items.push_back({film, {}});
        all += files.size(film);
    }
    std::atomic<u64> ready{0};
    const std::vector<std::string> encoder = encoder_of(ffmpeg);
    if (encoder.empty()) throw std::runtime_error("this FFmpeg has no H.264 encoder");
    // ffmpeg uses several threads itself
    parallel_for(items.size(), [&](size_t i) {
        auto& [name, data] = items[i];
        u64 before = 0;
        try {
            // The same pictures at the same time. Not the logos: its GSC logo is another one, with another length
            fs::path sharp;
            if (std::error_code e; !enhanced.empty() && !name.starts_with("textures\\intro\\intro_gsc")) {
                sharp = enhanced / "gamedata" / "textures" / "intro" / fs::path(name.substr(name.rfind('\\') + 1)).replace_extension(".mp4");
                if (!fs::exists(sharp, e)) sharp.clear();
            }
            data = convert(ffmpeg, encoder, files.read(name), sharp, !enhanced.empty(), [&](double part) {
                const u64 now = u64(part * double(files.size(items[i].first)));
                const u64 sum = ready += now - before;
                before = now;
                progress(Step::Films, .99 * double(sum) / double(all));
            });
        } catch (const Stopped&) {
            throw;
        } catch (const std::exception& e) {
            throw std::runtime_error(name + ": " + e.what());
        }
        name.replace(name.size() - 3, 3, "film");
    }, enhanced.empty() ? std::max(2u, g_threads / 2) : std::clamp(g_threads / 3, 2u, 6u));  // 4K films take much memory
    for (const std::string& n : files.list(kSounds))
        if (n.ends_with(".ogg")) items.push_back({n, files.read(n)});
    write_file(to, make_archive(items));
    progress(Step::Films, 1);
}
