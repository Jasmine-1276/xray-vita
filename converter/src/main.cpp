#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#ifdef _WIN32
#include <io.h>
#define isatty _isatty
#define fileno _fileno
#else
#include <unistd.h>
#endif

#include "common.h"

namespace {

constexpr double MB = 1024 * 1024;
const std::string kLevel = "levels\\l01_escape\\";

const char* kHelp =
    "Converts Shadow of Chernobyl for the PS Vita port.\n\n"
    "  cordon_converter --all <game folder> <output folder> [--ffmpeg DIR] [--enhanced DIR] [--sharp-films] [--zrp WHAT] [--zrp-from X] [--mod DIR]...\n"
    "                  the whole game as <output folder>/xray, to be copied to ux0:data/.\n"
    "                  --ffmpeg: the folder with your FFmpeg, 5.1 or later (ffmpeg.org), for the movies. Needed on\n"
    "                  Windows; on Linux without it the system's is used, and vkd3d is needed for the shaders. ZRP is\n"
    "                  downloaded unless --zrp-from names a folder or .7z file. WHAT: gameplay (default), fixes or off\n"
    "                  --mod: a mod's folder, the one with \"gamedata\" in it or that folder itself. May be given several times:\n"
    "                  each mod's files replace those of the ones before it, and ZRP's\n\n"
    "Only Cordon (l01_escape), for the prototype:\n\n"
    "  cordon_converter <game folder> <new output folder> [options]\n\n"
    "  --drop-mips N   top mips to drop from world textures (default 1)\n"
    "  --threads N     worker threads (default: all)\n"
    "  --zrp WHAT      also make gamedata.db2 from the Zone Reclamation Project 1.09 R4.\n"
    "                  Without this option the converter asks, if ZRP is there:\n"
    "                    fixes     its bug fixes, with the original's balance\n"
    "                    gameplay  its changes to the game too: loot, tasks, respawns...\n"
    "                    off       the original game\n"
    "  --zrp-from DIR  where ZRP is (default: the game folder)\n"
    "  --zrp-only      make nothing but gamedata.db2\n"
    "  --enhanced DIR  only makes gamedata.dbv: the weapon wheel and the button symbols out of the\n"
    "                  Enhanced Edition in that folder. The <game folder> is then left out\n"
    "  --sharp-films   with --all --enhanced: the story's movies out of the Enhanced Edition (960x544)\n"
    "                  instead of the original's (512x288)\n"
    "  --verify        compare the result with the original data\n"
    "  --force         write into a folder that already has files in it\n";

void row(const char* name, double before, double after) {
    std::printf("  %-22s %8.1f MB  -> %7.1f MB\n", name, before / MB, after / MB);
}

const auto began = std::chrono::steady_clock::now();
double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); }

// Which part of ZRP goes in is for the person installing to say
std::string ask_zrp() {
    std::printf("\nThe Zone Reclamation Project 1.09 R4 is in this game folder. What of it do you want?\n\n"
                "  1  gameplay  its bug fixes and its changes to the game: loot, food weight, more time for tasks\n"
                "               and rewards shown, camps that fill up more slowly, people who avoid anomalies\n"
                "  2  fixes     only its bug fixes, with the original's balance\n"
                "  3  off       nothing: the original game\n\n"
                "You can change it later with --zrp WHAT --zrp-only. Saved games made with 1 or 2 are not meant to go\n"
                "back to 3.\n");
    for (std::string line;;) {
        std::printf("\n1, 2 or 3 (Enter for 1): ");
        std::fflush(stdout);
        if (!std::getline(std::cin, line)) throw std::runtime_error("no answer. Name the choice with --zrp.");
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        if (line.empty() || line == "1" || line == "gameplay") return "gameplay";
        if (line == "2" || line == "fixes") return "fixes";
        if (line == "3" || line == "off") return "off";
        std::printf("That is none of them.");
    }
}

// Returns false if --verify finds a difference
bool convert_cordon(const GameFiles& files, const fs::path& out, int dropMips, bool verify) {
    const char* names[] = {"level", "level.geom", "level.cform", "level.ai"};
    Bytes inputs[4];
    parallel_for(4, [&](size_t i) { inputs[i] = files.read(kLevel + names[i]); });
    const auto& [level, geom, cform, ai] = inputs;
    const fs::path folder = out / "levels" / "l01_escape";

    const CollisionResult col = convert_collision(cform);
    std::printf("[%5.1f s] collision: %zu clusters (%zu on a coarser grid, up to %.1f mm), %zu slivers dropped\n",
                seconds(), col.clusters, col.coarse, col.maxStep * 1000, col.dropped);
    const GeometryResult geo = convert_geometry(level, geom);
    std::printf("[%5.1f s] geometry: %zu vertices in %zu meshes (%zu on a coarser grid, up to %.1f mm)\n",
                seconds(), geo.vertices, geo.meshes, geo.coarse, geo.maxStep * 1000);
    std::vector<std::string> missing;
    const std::vector<TextureResult> textures = convert_textures(files, kLevel, level, out, dropMips, missing);
    std::printf("[%5.1f s] textures: %zu\n", seconds(), textures.size());

    write_file(folder / "level.xcol", col.file);
    write_file(folder / "level.geom", geo.geom);
    write_file(folder / "level", geo.level);
    // Everything else is copied, except what R1 never loads and what was replaced
    std::vector<std::string> copies;
    for (const std::string& name : files.list(kLevel)) {
        const std::string rest = name.substr(kLevel.size());
        if (rest != "level" && rest != "level.geom" && rest != "level.geomx" && rest != "level.cform" &&
            !rest.ends_with(".dds"))
            copies.push_back(name);
    }
    parallel_for(copies.size(), [&](size_t i) {
        std::string path = copies[i];
        std::replace(path.begin(), path.end(), '\\', '/');
        write_file(out / path, files.read(copies[i]));
    });

    std::ofstream csv(out / "textures.csv");
    csv << "source,output,action,width,height,mips,bytes_in,bytes_out,psnr_db\n";
    struct Sum {
        size_t count = 0;
        double in = 0, out = 0, worst = 1e9;
    };
    std::map<std::string, Sum> sums;
    double texIn = 0, texOut = 0;
    for (const TextureResult& t : textures) {
        csv << t.source << ',' << t.output << ",\"" << t.action << "\"," << t.width << ',' << t.height << ','
            << t.mips << ',' << t.bytesIn << ',' << t.bytesOut << ',';
        if (t.psnr) csv << t.psnr;
        csv << '\n';
        Sum& s = sums[t.action];
        ++s.count;
        s.in += t.bytesIn, s.out += t.bytesOut;
        if (t.psnr) s.worst = std::min(s.worst, t.psnr);
        texIn += t.bytesIn, texOut += t.bytesOut;
    }
    csv.close();
    if (!csv) throw std::runtime_error("cannot write textures.csv");

    const double nt = get<u32>(cform, 8), nv = get<u32>(cform, 4);
    std::printf("\nIn memory:\n");
    row("collision", nv * 12 + nt * 16 + (nt - 1) * 32, double(col.file.size()));
    row("geometry", double(geom.size()), double(geo.geom.size()));
    row("textures", texIn, texOut);
    for (const auto& [action, s] : sums) {
        std::printf("    %-30s %4zu  %6.1f -> %5.1f MB", action.c_str(), s.count, s.in / MB, s.out / MB);
        if (s.worst < 1e9) std::printf("  (worst PSNR %.1f dB)", s.worst);
        std::printf("\n");
    }
    for (const std::string& m : missing) std::printf("WARNING: texture not found: %s\n", m.c_str());

    bool good = true;
    if (verify) {
        // Read back from disk, so that this covers what was really written
        auto load = [&](const char* name) {
            std::ifstream in(folder / name, std::ios::binary);
            return Bytes(std::istreambuf_iterator<char>(in), {});
        };
        bool a, b;
        std::printf("\nVerifying...\n%s\n", verify_collision(cform, ai, load("level.xcol"), a).c_str());
        std::printf("%s\n", verify_geometry(level, geom, load("level"), load("level.geom"), b).c_str());
        good = a && b;
        std::printf("%s\n", good ? "PASSED" : "FAILED");
    }
    return good;
}

int run(int argc, char** argv) {
    std::vector<std::string> paths;
    int dropMips = 1;
    bool verify = false, force = false, zrpOnly = false, all = false;
    std::string zrp, zrpFrom, enhanced, ffmpeg;
    bool sharpFilms = false;
    std::vector<fs::path> mods;
    g_threads = std::max(1u, std::thread::hardware_concurrency());
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--verify") verify = true;
        else if (a == "--force") force = true;
        else if (a == "--all") all = true;
        else if (a == "--zrp-only") zrpOnly = true;
        else if (a == "--zrp-from" && i + 1 < argc) zrpFrom = argv[++i];
        else if (a == "--sharp-films") sharpFilms = true;
        else if (a == "--mod" && i + 1 < argc) mods.push_back(argv[++i]);
        else if (a == "--ffmpeg" && i + 1 < argc) ffmpeg = argv[++i];
        else if (a == "--enhanced" && i + 1 < argc) enhanced = argv[++i];
        else if (a == "--zrp" && i + 1 < argc) zrp = argv[++i];
        else if ((a == "--drop-mips" || a == "--threads") && i + 1 < argc) {
            const int n = std::stoi(argv[++i]);
            if (a == "--threads") g_threads = unsigned(std::clamp(n, 1, 256));
            else dropMips = std::clamp(n, 0, 12);
        } else if (a.starts_with("-")) {
            std::fputs(kHelp, stderr);
            return 2;
        } else paths.push_back(a);
    }
    if (all && paths.size() == 2 && (zrp.empty() || zrp == "fixes" || zrp == "gameplay" || zrp == "off")) {
        const DataOptions options{paths[0], enhanced, paths[1], zrp.empty() ? "gameplay" : zrp, ffmpeg, zrpFrom, mods, sharpFilms};
        // A line for each tenth of a step
        g_progress = [steps = planned_steps(options), last = std::vector<int>(kSteps, -1)](Step step, double part, const std::string&) mutable {
            const int tenth = int(part * 10);
            if (tenth == last[size_t(step)]) return;
            last[size_t(step)] = tenth;
            const auto number = std::find(steps.begin(), steps.end(), step) - steps.begin() + 1;
            std::printf("[%5.1f s] %d/%d %s: %d %%\n", seconds(), int(number), int(steps.size()), kStepInfo[size_t(step)].name, int(part * 100));
            std::fflush(stdout);
        };
        const auto [made, note] = make_data(options);
        if (!note.empty()) std::printf("\n%s\n", note.c_str());
        std::printf("\nDone in %.1f s: %s\nCopy this folder to ux0:data/ on the PS Vita.\n", seconds(), fs::absolute(made).string().c_str());
        return 0;
    }
    if (!enhanced.empty() && paths.size() == 1) {
        const fs::path to = fs::path(paths[0]) / "gamedata.dbv";
        if (fs::exists(to) && !force) throw std::runtime_error(to.string() + " is there already. Use a new folder, or --force.");
        const Bytes archive = convert_enhanced(enhanced);
        write_file(to, archive);
        std::printf("%s: %.0f KB\n", fs::absolute(to).string().c_str(), archive.size() / 1024.);
        return 0;
    }
    if (paths.size() != 2 || (!zrp.empty() && zrp != "fixes" && zrp != "gameplay" && zrp != "off") ||
        (zrpOnly && zrp == "off")) {
        std::fputs(kHelp, stderr);
        return 2;
    }
    const fs::path game = paths[0], out = paths[1];
    const fs::path archive = out / "gamedata.db2";
    if (fs::exists(out) && fs::equivalent(out, game))
        throw std::runtime_error("the output folder is the game itself, whose files would be lost");
    if (zrpOnly && fs::exists(archive) && !force)
        throw std::runtime_error(archive.string() + " is there already. Use a new folder, or --force.");
    if (!zrpOnly && fs::exists(out) && !fs::is_empty(out) && !force)
        throw std::runtime_error(out.string() + " already has files in it. Use a new folder, or --force.");

    if (zrp.empty()) {
        const fs::path from = zrpFrom.empty() ? game : fs::path(zrpFrom);
        const bool there = has_zrp(from), person = isatty(fileno(stdin)) && isatty(fileno(stdout));
        if (there && person) zrp = ask_zrp();
        else if (!zrpFrom.empty() || zrpOnly)
            throw std::runtime_error(there ? "name what you want of ZRP: --zrp fixes or --zrp gameplay"
                                           : "ZRP 1.09 R4 is not in " + from.string());
        else {
            zrp = "off";
            std::printf(there ? "ZRP is there but not used: nobody to ask. --zrp fixes or --zrp gameplay adds it.\n"
                              : "Without ZRP 1.09 R4, which is not in the game folder (see --zrp).\n");
        }
        if (zrpOnly && zrp == "off") {
            std::printf("Nothing to make. To go back to the original, delete gamedata.db2 on the console.\n");
            return 0;
        }
    }
    const bool fixes = zrp == "fixes", gameplay = zrp == "gameplay";

    std::printf("Reading the game files with %u threads...\n", g_threads);
    const GameFiles files(game);

    // Before the long part, so that a wrong folder shows at once
    ZrpResult mod;
    if (fixes || gameplay) {
        mod = convert_zrp(files, zrpFrom.empty() ? game : fs::path(zrpFrom), gameplay);
        std::printf("[%5.1f s] ZRP, %s: %zu files, %.1f MB (%zu left out; %zu switches and %zu values as in the original)\n",
                    seconds(), zrp.c_str(), mod.files, mod.archive.size() / MB, mod.leftOut, mod.switches, mod.values);
    }
    const bool good = zrpOnly || convert_cordon(files, out, dropMips, verify);
    if (fixes || gameplay) {
        write_file(archive, mod.archive);
        write_file(out / "ZRP_ReadMe.txt", mod.readme);  // names its authors, who ask for that
    }
    std::printf("\nDone in %.1f s: %s\n", seconds(), fs::absolute(out).string().c_str());
    return good ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "ERROR: %s\n", e.what());
        return 1;
    }
}
