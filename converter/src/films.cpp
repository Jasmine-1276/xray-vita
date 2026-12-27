// The films that the game shows: the logos, the intro, the dreams and the endings. ffmpeg.exe, a program of its own that the user names, turns them
// from Theora into H.264, which the console decodes in hardware. It reads and writes through pipes, so there are no files to clear away.
#include "common.h"

#ifndef _WIN32
fs::path find_ffmpeg(const fs::path&) { return {}; }
std::string ffmpeg_fault(const fs::path&) { return "the films can only be converted on Windows"; }
void convert_films(const GameFiles&, const fs::path&, const fs::path&, const fs::path&) { throw std::runtime_error("the films can only be converted on Windows"); }
#else
#include <windows.h>

#include <algorithm>
#include <condition_variable>

#include "../../xray_vita/platform/include/xr_film_file.h"

namespace {

const char* const kFilms[] = {"intro_stalker", "final_peace", "final_apocal", "final_immortal", "final_gold", "dream_rats", "final_to_monolith", "final_blind",
                              "dream_sarcofag", "dream_doctor", "dream_doctor_2", "intro_gsc", "thq_logo_hyuv"};  // the longest first: they take turns
const std::string kSounds = "sounds\\characters_voice\\scenario\\video\\";

struct Closed {
    HANDLE h = nullptr;
    ~Closed() { close(); }
    void close() {
        if (h) CloseHandle(h);
        h = nullptr;
    }
};

// Runs ffmpeg.exe with "in" as its input and returns its output. told: how many frames it has made, now and then. limit: ends it after so many seconds
Bytes run(const fs::path& program, const std::wstring& options, const Bytes& in, const std::function<void(size_t)>& told, int limit = 0) {
    SECURITY_ATTRIBUTES pass = {sizeof pass, nullptr, TRUE};
    Closed theirs[3], ours[3];
    for (int i = 0; i < 3; ++i) {
        if (!CreatePipe(i ? &ours[i].h : &theirs[i].h, i ? &theirs[i].h : &ours[i].h, &pass, 1 << 16)) throw std::runtime_error("no pipe for ffmpeg.exe");
        SetHandleInformation(ours[i].h, HANDLE_FLAG_INHERIT, 0);
    }
    // Only these three: a handle that another ffmpeg.exe got by chance would keep a pipe open
    HANDLE list[3] = {theirs[0].h, theirs[1].h, theirs[2].h};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    Bytes room(size);
    STARTUPINFOEXW start = {};
    start.StartupInfo.cb = sizeof start;
    start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    start.StartupInfo.hStdInput = list[0], start.StartupInfo.hStdOutput = list[1], start.StartupInfo.hStdError = list[2];
    start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    if (!InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &size) ||
        !UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, list, sizeof list, nullptr, nullptr))
        throw std::runtime_error("ffmpeg.exe cannot be started");
    std::wstring line = L"\"" + program.wstring() + L"\" " + options;
    PROCESS_INFORMATION made = {};
    const BOOL began = CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT | BELOW_NORMAL_PRIORITY_CLASS, nullptr,
                                      nullptr, &start.StartupInfo, &made);
    DeleteProcThreadAttributeList(start.lpAttributeList);
    if (!began) throw std::runtime_error("ffmpeg.exe cannot be started (error " + std::to_string(GetLastError()) + ")");
    Closed process{made.hProcess}, thread{made.hThread};
    for (Closed& t : theirs) t.close();

    std::exception_ptr error;
    Bytes out;
    std::string complaint;
    {
        std::jthread watch([&](std::stop_token ended) {
            if (!limit) return;
            std::mutex m;
            std::condition_variable_any wait;
            std::unique_lock guard(m);
            wait.wait_for(guard, ended, std::chrono::seconds(limit), [] { return false; });
            if (!ended.stop_requested()) TerminateProcess(process.h, 1);
        });
        std::jthread feed([&] {
            for (size_t at = 0; at < in.size();) {
                DWORD done = 0;
                if (!WriteFile(ours[0].h, in.data() + at, DWORD(std::min<size_t>(in.size() - at, 1 << 16)), &done, nullptr)) break;  // it has ended: see its exit code
                at += done;
            }
            ours[0].close();
        });
        std::jthread listen([&] {
            char text[512];
            for (DWORD got; ReadFile(ours[2].h, text, sizeof text, &got, nullptr) && got;)
                if (complaint.size() < 2000) complaint.append(text, got);
        });
        Bytes piece(1 << 16);
        size_t seen = 0, frames = 0;
        for (DWORD got; ReadFile(ours[1].h, piece.data(), DWORD(piece.size()), &got, nullptr) && got;) {
            out.insert(out.end(), piece.begin(), piece.begin() + got);
            for (; seen + 3 < out.size(); ++seen) frames += !out[seen] && !out[seen + 1] && out[seen + 2] == 1 && (out[seen + 3] & 31) == 9;
            if (!error) try {
                    told(frames);
                } catch (...) {  // stopped
                    error = std::current_exception();
                    TerminateProcess(process.h, 1);
                }
        }
    }
    WaitForSingleObject(process.h, INFINITE);
    if (error) std::rethrow_exception(error);
    DWORD code = 1;
    GetExitCodeProcess(process.h, &code);
    if (code) throw std::runtime_error("ffmpeg.exe ended with an error: " + complaint);
    return out;
}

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
        if (const u64 n = get<u64>(film, p + 6); get<u32>(film, p + 14) == stream && n != ~0ull) last = std::max(last, (n >> shift) + (n & ((1ull << shift) - 1)));
    if (!last || last > 100000) throw std::runtime_error("its length is not as expected");
    return u32(last + 1);
}

// film: the original. sharp: the same one of the Enhanced Edition in 4K, if that is wanted. large: the decoder is started for the console's whole screen, so nothing need be
// made smaller. told: how far it is, 0 to 1
Bytes convert(const fs::path& ffmpeg, const Bytes& film, const fs::path& sharp, bool large, const std::function<void(double)>& told) {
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
    std::wstring filters = L"pad=" + std::to_wstring(head.as_w) + L":" + std::to_wstring(head.as_h);
    if (w == 800 && h == 360) filters = L"crop=800:352:0:0," + filters;  // GSC's logo: the original's last 8 rows are green
    if (head.w != head.as_w || head.h != head.as_h) filters += L",scale=" + std::to_wstring(head.w) + L":" + std::to_wstring(head.h) + L":flags=lanczos";
    std::wstring from = L"-f ogg -i pipe:0";
    if (!sharp.empty()) {  // some end a little before the original: the last picture stays as long as the sound, which is the original's
        from = L"-hwaccel auto -i \"" + sharp.wstring() + L"\"";
        filters = L"scale=" + std::to_wstring(head.w) + L":" + std::to_wstring(head.h) + L":flags=bicubic,tpad=stop_mode=clone:stop=60";
    }
    const Bytes h264 = run(ffmpeg, L"-hide_banner -loglevel error " + from + L" -an -fps_mode passthrough -vf " + filters + L",format=nv12 -frames:v " + std::to_wstring(frames) +
                               L" -c:v h264_mf -rate_control quality -quality 70 -g 60 -bf 0 -f h264 pipe:1",
                           sharp.empty() ? film : Bytes(), [&](size_t n) { told(std::min(1., double(n) / frames)); });
    // Each frame begins with a delimiter, 00 00 01 09, with or without another 00 before it
    std::vector<size_t> starts;
    for (size_t i = 0; i + 3 < h264.size(); ++i)
        if (!h264[i] && !h264[i + 1] && h264[i + 2] == 1 && (h264[i + 3] & 31) == 9) starts.push_back(i && !h264[i - 1] ? i - 1 : i);
    if (starts.size() != frames || starts[0]) throw std::runtime_error("ffmpeg.exe's output is not as expected");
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
    if (named.empty()) return {};
    for (const fs::path& p : {named, named / "ffmpeg.exe", named / "bin" / "ffmpeg.exe"})
        if (_wcsicmp(p.filename().c_str(), L"ffmpeg.exe") == 0 && fs::is_regular_file(p, e)) return fs::absolute(p, e);
    return {};
}

std::string ffmpeg_fault(const fs::path& program) {
    try {
        const auto has = [&](const wchar_t* list, std::string_view name) {
            const Bytes said = run(program, std::wstring(L"-hide_banner -fps_mode passthrough ") + list, {}, [](size_t) {}, 10);
            return std::string_view(reinterpret_cast<const char*>(said.data()), said.size()).find(name) != std::string_view::npos;
        };
        if (!has(L"-encoders", " h264_mf ")) return "this FFmpeg lacks Windows' H.264 encoder (h264_mf).";
        if (!has(L"-decoders", " theora ")) return "this FFmpeg cannot read the game's movies (theora).";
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
            data = convert(ffmpeg, files.read(name), sharp, !enhanced.empty(), [&](double part) {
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
#endif
