#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using Bytes = std::vector<u8>;
using View = std::span<const u8>;
namespace fs = std::filesystem;

inline unsigned g_threads = 1;

// The steps of make_data, in the order they are shown. Several run at the same time
enum class Step { Check, Download, Zrp, Enhanced, Shaders, Textures, Films, Files, Levels, Mods, Finish };

// Runs fn(0..count-1) on all threads. Workers pick the next index as they go, so
// callers must store results by index to keep the output independent of timing.
template <class Fn>
void parallel_for(size_t count, Fn fn, unsigned threads = 0) {
    std::atomic<size_t> next{0};
    std::exception_ptr error;
    std::mutex lock;
    auto work = [&] {
        try {
            for (size_t i; (i = next++) < count;) fn(i);
        } catch (...) {
            std::lock_guard guard(lock);
            if (!error) error = std::current_exception();
            next = count;
        }
    };
    std::vector<std::jthread> pool;
    for (size_t i = 1; i < std::min<size_t>(threads ? threads : g_threads, count); ++i) pool.emplace_back(work);
    work();
    pool.clear();  // joins
    if (error) std::rethrow_exception(error);
}

template <class T>
T get(View data, size_t pos) {
    if (pos + sizeof(T) > data.size()) throw std::runtime_error("file is cut short");
    T value;
    std::memcpy(&value, data.data() + pos, sizeof(T));
    return value;
}

template <class T>
void put(Bytes& out, const T& value) {
    const u8* p = reinterpret_cast<const u8*>(&value);
    out.insert(out.end(), p, p + sizeof(T));
}

inline void put_chunk(Bytes& out, u32 id, View body) {
    put(out, id);
    put(out, u32(body.size()));
    out.insert(out.end(), body.begin(), body.end());
}

struct Chunk {
    u32 id;
    View body;
};

std::vector<Chunk> read_chunks(View data);
View find_chunk(View data, u32 id);  // throws if missing
std::string read_string(View data, size_t& pos);

// A file that stays open, to be read from any thread. Other programs (virus scanners, Steam) may hold a file for a moment: then it waits
class HeldFile {
public:
    explicit HeldFile(const fs::path& path);
    ~HeldFile();
    HeldFile(const HeldFile&) = delete;
    HeldFile& operator=(const HeldFile&) = delete;
    u64 size() const { return length; }
    void read(void* to, size_t size, u64 from) const;

private:
    fs::path path;
    intptr_t handle = -1;
    u64 length = 0;
};

// The game's files: gamedata.db* archives, with loose gamedata files on top.
class GameFiles {
public:
    // loose: with the files of its gamedata folder, where mods lie
    explicit GameFiles(const fs::path& root, bool loose = true);
    bool has(const std::string& name) const { return files.contains(name); }
    u64 size(const std::string& name) const { return files.at(name).real; }
    Bytes read(const std::string& name) const;  // safe to call from any thread
    std::vector<std::string> list(const std::string& prefix) const;
    void put_over(const std::map<std::string, fs::path>& loose);  // these files replace those of the same name

private:
    struct Entry {
        fs::path file;
        std::shared_ptr<const HeldFile> open;  // archives stay open; loose files are opened when read
        u32 offset, real, packed;
    };
    std::map<std::string, Entry> files;  // lower case, with backslashes
};

void write_file(const fs::path& path, View data);
Bytes read_file(const fs::path& path);
u32 crc32(View data);
std::string lower(std::string s);

struct CollisionResult {
    Bytes file;
    size_t clusters, dropped, coarse;
    float maxStep;
};
CollisionResult convert_collision(View cform);
std::string verify_collision(View cform, View ai, View xcol, bool& ok);

struct GeometryResult {
    Bytes geom, level;
    size_t vertices, meshes, coarse;
    float maxStep;
};
GeometryResult convert_geometry(View level, View geom);
std::string verify_geometry(View level, View geom, View newLevel, View newGeom, bool& ok);

struct TextureResult {
    std::string source, output, action;
    u32 width = 0, height = 0, mips = 0;
    size_t bytesIn = 0, bytesOut = 0;
    double psnr = 0;  // only set when the pixels were re-encoded
};
std::vector<TextureResult> convert_textures(const GameFiles& files, const std::string& levelDir,
                                            View level, const fs::path& out, int dropMips,
                                            std::vector<std::string>& missing);

struct ZrpResult {
    Bytes archive, readme;
    size_t files, leftOut, switches, values;  // the last two: set as in the original game
};
// from: ZRP's folder. original: the game's own files. gameplay: with its changes to the game, not only its bug fixes
ZrpResult convert_zrp(const GameFiles& original, const fs::path& from, bool gameplay);
// Whether ZRP 1.09 R4 is in this folder or its gamedata folder
bool has_zrp(const fs::path& from);

// An archive as in the released game, with the files stored uncompressed
Bytes make_archive(const std::vector<std::pair<std::string, Bytes>>& items);

// enhanced.cpp: the weapon wheel and the button symbols of the Enhanced Edition, as an archive. folder: where that game is
Bytes convert_enhanced(const fs::path& folder);

// textures.cpp: the largest level of a DDS file as RGBA, 4 bytes a pixel
Bytes read_pixels(Bytes dds, u32& width, u32& height);

// tree.cpp: the search tree for a level's collision triangles
Bytes collision_tree(View cform);

// world.cpp: the whole game. check_game throws if it is not the original Shadow of Chernobyl with all its levels
void check_game(const GameFiles& files);
// modded: the same with the mods' files over them, for the textures that the game loads while playing
void convert_world(const GameFiles& files, const GameFiles& modded, const fs::path& out);
// An archive of these files, converted like the game's own
void convert_loose(const GameFiles& files, const std::vector<std::string>& names, const fs::path& to, Step step);

// mods.cpp: the files of mods that come as a gamedata folder, as "config\\system.ltx" and where it is. A later folder replaces the files of an earlier one
struct ModFiles {
    std::map<std::string, fs::path> files;
    size_t leftOut = 0;  // notes, tools, shaders and films
    u64 size = 0;
};
ModFiles find_mods(const std::vector<fs::path>& folders);
// The gamedata folder in the folder that was named, or that folder itself. Throws if it is not one of a mod for this game
fs::path mod_root(const fs::path& named);

// shaders.cpp: the game's shaders in the form the port reads, NAME.shd each
size_t convert_shaders(const GameFiles& files, const fs::path& out);
void check_shader_compiler();  // throws if the system has none

// process.cpp: runs a program with "in" as its input and returns its output. told: gets what there is of that, now and then. limit: ends it after so many seconds
Bytes run_program(const fs::path& program, const std::vector<std::string>& options, const Bytes& in, const std::function<void(const Bytes&)>& told, int limit = 0);

// films.cpp: the films, and their sound, as an archive. ffmpeg is the user's own, never part of the download
// The program in the folder that was named, or in its folder "bin", as FFmpeg comes; also its full path. Empty if it is not there.
// On Linux without a name: the system's own
fs::path find_ffmpeg(const fs::path& named);
// Why this ffmpeg cannot do the work, or empty. Starts it, for a moment
std::string ffmpeg_fault(const fs::path& program);
// enhanced: the folder of the Enhanced Edition, to take the story's films from there, or empty
void convert_films(const GameFiles& files, const fs::path& ffmpeg, const fs::path& enhanced, const fs::path& to);

// sevenzip.cpp: unpacks a .7z file into a folder. Files packed in ways it does not know (programs) are left out
void unpack_7z(View archive, const fs::path& to);

// download.cpp: ZRP 1.09 R4 from its authors' site, and refuses any other file than the one known here
extern const char* const kZrpPage;
Bytes download_zrp();

// data.cpp: everything for the console in one folder, out/xray
struct DataOptions {
    fs::path game, enhanced, out;  // enhanced: empty without the Enhanced Edition
    std::string zrp;               // gameplay, fixes or off
    fs::path ffmpeg;               // the folder with ffmpeg.exe, which there has to be
    fs::path zrpFrom;              // a folder or .7z file with ZRP; empty: download it
    std::vector<fs::path> mods;    // folders, each with a gamedata folder or one itself. Later ones count over earlier ones, and all over ZRP
    bool sharpFilms = false;       // the story's films from the Enhanced Edition, 960x544, instead of the original's, 512x288
};
struct DataResult {
    fs::path folder;
    std::string note;  // what is missing in it, if anything
};
DataResult make_data(const DataOptions& options);

constexpr size_t kSteps = size_t(Step::Finish) + 1;
struct StepInfo {
    const char* name;
    double weight;  // its share of the time, roughly
};
extern const StepInfo kStepInfo[kSteps];
std::vector<Step> planned_steps(const DataOptions& options);

struct Stopped : std::runtime_error {
    Stopped() : std::runtime_error("stopped") {}
};
inline std::atomic<bool> g_stop{false};   // set by the user
inline std::atomic<bool> g_abort{false};  // set when another part of the work has failed
// Told how far a step is, 0 to 1, by one thread at a time
inline std::function<void(Step, double, const std::string&)> g_progress;
// Safe to call from any thread, and often. Throws Stopped once the work is to end
void progress(Step step, double part, const std::string& detail = {});
