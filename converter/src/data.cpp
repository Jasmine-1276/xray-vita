// Everything the console needs, in one folder: out/xray, to be copied to ux0:data/
#include <algorithm>
#include <random>

#include "common.h"

const StepInfo kStepInfo[kSteps] = {
    {"Checking your games", 1},     {"Downloading ZRP", 4}, {"Unpacking and adding ZRP", 6},           {"Taking the Enhanced Edition's pictures", 1},
    {"Converting shaders", 1},      {"Converting textures", 25}, {"Converting movies", 25}, {"Adding models, sounds and scripts", 25}, {"Converting the 18 levels", 40}, {"Adding your mods", 8},
    {"Finishing", 1},
};

namespace {

std::mutex telling;
struct { double part; std::string detail; } told[kSteps];

}  // namespace

void progress(Step step, double part, const std::string& detail) {
    if (g_stop || g_abort) throw Stopped();
    if (!g_progress) return;
    std::lock_guard guard(telling);
    auto& last = told[size_t(step)];
    // Threads may come out of order, and there is no use in telling every small bit
    if (part < last.part || (part < 1 && part < last.part + .002 && detail == last.detail) || (part == last.part && detail == last.detail)) return;
    last = {part, detail};
    g_progress(step, part, detail);
}

std::vector<Step> planned_steps(const DataOptions& o) {
    std::vector<Step> steps = {Step::Check};
    const bool zrp = o.zrp == "fixes" || o.zrp == "gameplay";
    if (zrp && o.zrpFrom.empty()) steps.push_back(Step::Download);
    if (zrp) steps.push_back(Step::Zrp);
    if (!o.enhanced.empty()) steps.push_back(Step::Enhanced);
    steps.insert(steps.end(), {Step::Shaders, Step::Textures});
    steps.insert(steps.end(), {Step::Films, Step::Files, Step::Levels});
    if (!o.mods.empty()) steps.push_back(Step::Mods);
    steps.push_back(Step::Finish);
    return steps;
}

namespace {

const char* const kReadMe =
    "Copy this whole folder (xray) to ux0:data/ on the PS Vita, so that ux0:data/xray/gamedata.db0 is there.\r\n\r\n"
    "It was made from your own copy of S.T.A.L.K.E.R.: Shadow of Chernobyl, which is GSC Game World's. It is for you alone:\r\n"
    "please do not pass it on.\r\n";

// ZRP as a folder: what was named, or unpacked into "room"
fs::path zrp_folder(const fs::path& from, const fs::path& room) {
    if (!from.empty() && fs::is_directory(from)) return from;
    const Bytes archive = from.empty() ? download_zrp() : read_file(from);
    progress(Step::Zrp, 0);
    unpack_7z(archive, room);
    // The .7z file has one folder with ZRP's name in it
    if (has_zrp(room)) return room;
    for (const auto& e : fs::directory_iterator(room))
        if (e.is_directory() && has_zrp(e.path())) return e.path();
    throw std::runtime_error("ZRP 1.09 R4 is not in that .7z file");
}

struct Room {  // a folder that goes away again
    fs::path path;
    ~Room() {
        std::error_code e;
        if (!path.empty()) fs::remove_all(path, e);
    }
};

}  // namespace

DataResult make_data(const DataOptions& o) {
    std::string note;
    for (auto& t : told) t = {-1, {}};
    g_abort = false;
    if (o.game.empty() || !fs::is_directory(o.game)) throw std::runtime_error("the folder of the original game is not there: " + o.game.string());
    if (!fs::exists(o.game / "gamedata.db0")) throw std::runtime_error("there is no gamedata.db0 in " + o.game.string() + ".\n\nChoose the folder where the original Shadow of Chernobyl (2007) is installed.");
    if (!o.enhanced.empty() && !fs::exists(o.enhanced / "resources" / "resources.db0"))
        throw std::runtime_error("the Enhanced Edition is not in " + o.enhanced.string());
    const fs::path ffmpeg = find_ffmpeg(o.ffmpeg);
#ifndef _WIN32
    if (ffmpeg.empty() && o.ffmpeg.empty()) throw std::runtime_error("FFmpeg is missing, which converts the movies. Install your system's package \"ffmpeg\", or name the folder of another one with --ffmpeg.");
#endif
    if (ffmpeg.empty()) throw std::runtime_error("there is no FFmpeg in the folder named for it: " + o.ffmpeg.string() + ".\n\nIt converts the movies. It is free: https://ffmpeg.org/download.html");
    if (const std::string fault = ffmpeg_fault(ffmpeg); !fault.empty()) throw std::runtime_error(ffmpeg.string() + ": " + fault);
    check_shader_compiler();
    const fs::path done = o.out / "xray";
    if (fs::exists(done)) throw std::runtime_error(done.string() + " is there already. Choose another folder, or move it away first.");
    fs::create_directories(o.out);
    progress(Step::Check, 0);
    const ModFiles mods = find_mods(o.mods);
    if (o.zrp != "off" && mods.files.count("config\\misc\\zrp_qo_as_items.ltx") && mods.files.count("config\\defines.ltx") && mods.files.count("scripts\\_g.script"))
        throw std::runtime_error("one of the mods is a whole ZRP itself, and two versions of it do not go together. Turn off the converter's own ZRP, or leave that mod out.");
    if (fs::space(o.out).available < (5ull << 30) + mods.size) throw std::runtime_error("the converted game needs " + std::to_string(5 + (mods.size >> 30)) + " GB of free space in " + o.out.string());

    const GameFiles files(o.game, false);  // without a mod that may be installed there
    check_game(files);
    GameFiles modded = files;
    modded.put_over(mods.files);
    progress(Step::Check, 1);

    // Under another name until it is whole
    const std::string unique = std::to_string(std::random_device()());
    Room work{o.out / ("xray.unfinished-" + unique)};
    fs::create_directory(work.path);
    // ZRP is mostly waiting, for its site and for one long stream to unpack: everything else goes on beside it
    std::exception_ptr error;
    std::mutex lock;
    const auto guarded = [&](const auto& what) {
        try {
            what();
        } catch (...) {
            std::lock_guard guard(lock);
            if (!error) error = std::current_exception();  // the others then end with Stopped
            g_abort = true;
        }
    };
    {
        std::jthread beside([&] {
            guarded([&] {
                if (!o.enhanced.empty()) {
                    progress(Step::Enhanced, 0);
                    write_file(work.path / "gamedata.dbv", convert_enhanced(o.enhanced));
                    progress(Step::Enhanced, 1);
                }
                if (o.zrp != "fixes" && o.zrp != "gameplay") return;
                Room room{o.out / ("zrp.unpacked-" + unique)};
                const fs::path zrp = zrp_folder(o.zrpFrom, room.path);
                const ZrpResult mod = convert_zrp(files, zrp, o.zrp == "gameplay");
                write_file(work.path / "gamedata.db2", mod.archive);
                write_file(work.path / "ZRP_ReadMe.txt", mod.readme);  // names its authors, who ask for that
                progress(Step::Zrp, 1);
            });
        });
        std::jthread films([&] {
            guarded([&] {
                try {
                    convert_films(files, ffmpeg, o.sharpFilms ? o.enhanced : fs::path(), work.path / "gamedata.dbm");
                } catch (const Stopped&) {
                    throw;
                } catch (const std::exception& e) {
                    // The game does without them. Some editions of Windows (N) have no H.264 encoder
                    note = std::string("Without the movies, which could not be converted. On an \"N\" edition of Windows, install the Media Feature Pack first.\n\n") + e.what();
                }
            });
        });
        guarded([&] {
            convert_shaders(files, work.path / "shaders");
            convert_world(files, modded, work.path);
            if (mods.files.empty()) return;
            std::vector<std::string> names;
            for (const auto& [name, path] : mods.files) names.push_back(name);
            convert_loose(modded, names, work.path / "gamedata.dbx", Step::Mods);
        });
    }
    if (error) std::rethrow_exception(error);
    progress(Step::Finish, 0);
    write_file(work.path / "READ ME.txt", View(reinterpret_cast<const u8*>(kReadMe), std::strlen(kReadMe)));
    fs::rename(work.path, done);
    work.path.clear();
    progress(Step::Finish, 1);
    return {done, note};
}
