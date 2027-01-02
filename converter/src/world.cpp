// The whole game for the console: all 18 levels, with world textures of 256 texels at most, stored uncompressed.
//   gamedata.db0          everything that is not a level
//   gamedata.db3 to .dbk  one level each (.db2 is ZRP's place and .dbv the Enhanced Edition's: the game takes a file from the last archive that has it)
//   gamedata.dbx          mods, after all others (mods.cpp)
//   textures.bin          the 512 and 256 texel versions of world textures, which the game loads while playing (xr_stream_file.h)
#include <algorithm>
#include <condition_variable>
#include <fstream>
#include <memory>

#include "../../xray_vita/platform/include/xr_stream_file.h"
#include "common.h"

namespace {

const char* const kLevels[] = {"l01_escape", "l02_garbage", "l03_agroprom", "l03u_agr_underground", "l04_darkvalley", "l04u_labx18",
                               "l05_bar", "l06_rostok", "l07_military", "l08_yantar", "l08u_brainlab", "l10_radar",
                               "l10u_bunker", "l11_pripyat", "l12_stancia", "l12_stancia_2", "l12u_control_monolith", "l12u_sarcofag"};
constexpr u32 kDxt1 = 0x31545844;

bool wanted(const std::string& n) {
    if (n.starts_with("levels\\")) return false;  // apart, below
    if (n.starts_with("textures\\")) {
        if (n.ends_with(".thm") && !n.starts_with("textures\\ui\\")) return false;
        if (n.find("_bump") != n.npos) return false;  // for the other renderers
        if (n.starts_with("textures\\map\\")) return !n.starts_with("textures\\map\\map_mp_");
        if (n.starts_with("textures\\terrain\\") && n.find("_mp_") != n.npos) return false;
        return !n.ends_with(".ogm") && !n.ends_with(".avi");  // films
    }
    if (n.starts_with("sounds\\")) return !n.ends_with(".rar") && !n.starts_with("sounds\\characters_voice\\scenario\\video\\");
    return !n.starts_with("shaders\\r2\\");
}

// How many of a texture's largest levels to leave out
u32 levels_to_drop(const std::string& n, u32 w, u32 h, u32 mips) {
    if (n.ends_with("level_lods.dds")) return 1;
    if (n.ends_with("level_lods_nm.dds")) return 4;  // loaded, not used
    if (n.starts_with("textures\\map\\")) {          // a level's own map is seen close, the others only as a whole
        for (const std::string l : kLevels)
            if (n.find(l.substr(l.find('_') + 1)) != n.npos) return 0;
        return std::min(2u, mips - 1);
    }
    for (const char* whole : {"levels\\", "textures\\ui\\", "textures\\hud\\", "textures\\sky\\", "textures\\wpn\\wpn_crosshair", "textures\\internal\\"})
        if (n.starts_with(whole)) return 0;
    u32 drop = 0;
    while (drop + 1 < mips && std::max(w, h) >> drop > 256) ++drop;
    return drop;
}

void shrink(const std::string& n, Bytes& d) {
    if (d.size() < 128 || get<u32>(d, 0) != 0x20534444) return;
    u32 head[32];
    std::memcpy(head, d.data(), 128);
    u32 &h = head[3], &w = head[4], &mips = head[7];
    if (head[28] || mips < 2) return;  // cube maps, and textures without smaller levels
    const u32 drop = levels_to_drop(n, w, h, mips);
    if (!drop) return;
    const bool packed = head[20] & 4;
    const u32 block = head[21] == kDxt1 ? 8 : 16;
    size_t skip = 0;
    for (u32 i = 0; i < drop; ++i) {
        const u32 x = std::max(w >> i, 1u), y = std::max(h >> i, 1u);
        skip += packed ? size_t((x + 3) / 4) * ((y + 3) / 4) * block : size_t(x) * y * head[22] / 8;
    }
    if (128 + skip >= d.size()) return;
    h = std::max(h >> drop, 1u), w = std::max(w >> drop, 1u);
    head[5] = packed ? ((w + 3) / 4) * ((h + 3) / 4) * block : w * head[22] / 8;
    mips -= drop;
    std::memcpy(d.data(), head, 128);
    d.erase(d.begin() + 128, d.begin() + 128 + skip);
}

// An archive as make_archive() makes it, but written file by file: these are too large for the memory
class ArchiveWriter {
    fs::path path;
    std::ofstream out;
    Bytes table;
    u32 at = 8;

public:
    explicit ArchiveWriter(const fs::path& p) : path(p), out(p, std::ios::binary | std::ios::trunc) {
        const u32 head[2] = {};
        out.write(reinterpret_cast<const char*>(head), 8);
    }
    void add(const std::string& name, const Bytes& data, u32 crc) {
        if (u64(at) + data.size() > 0x7fff0000) throw std::runtime_error(path.filename().string() + " would get too large");
        const u32 size = u32(data.size());
        put(table, u16(name.size() + 16));
        put(table, size), put(table, size), put(table, crc);
        table.insert(table.end(), name.begin(), name.end());
        put(table, at);
        out.write(reinterpret_cast<const char*>(data.data()), size);
        const char zero[16] = {};
        const u32 pad = (16 - (at + size) % 16) % 16;
        out.write(zero, pad);
        at += size + pad;
        if (!out) throw std::runtime_error("cannot write " + path.string() + ". Is the disk full?");
    }
    void finish() {
        const u32 head[2] = {1, u32(table.size())}, size = at - 8;
        out.write(reinterpret_cast<const char*>(head), 8);
        out.write(reinterpret_cast<const char*>(table.data()), table.size());
        out.seekp(4);
        out.write(reinterpret_cast<const char*>(&size), 4);
        out.close();
        if (!out) throw std::runtime_error("cannot write " + path.string() + ". Is the disk full?");
    }
};

// How far the three steps are, in bytes of the original game
struct Meter {
    std::map<Step, u64> all;
    std::atomic<u64> ready[kSteps] = {};
    void done(Step step, u64 size) {
        const u64 sum = ready[size_t(step)] += size;
        const u64 whole = all.at(step);
        progress(step, whole ? double(sum) / double(whole) : 1);
    }
};

struct Job {
    size_t archive;
    std::string name;
    u64 size;
    Step step;
};

// Reads and converts the files on all threads, each taking the next one, while this thread writes them in order.
// What is read but not yet written stays below kRoom, except that the file to be written next always gets in.
void pack(const GameFiles& files, const std::vector<Job>& jobs, const std::vector<fs::path>& archives, Meter& meter) {
    constexpr u64 kRoom = 768ull << 20;
    struct Piece {
        Bytes data, tree;
        u32 crc = 0, treeCrc = 0;
        bool ready = false;
    };
    std::vector<Piece> pieces(jobs.size());
    std::mutex lock;
    std::condition_variable forWriter, forRoom;
    size_t next = 0, writing = 0;
    u64 held = 0;
    std::exception_ptr error;
    bool end = false;

    const auto work = [&] {
        for (;;) {
            size_t i;
            {
                std::unique_lock hold(lock);
                if (end || next == jobs.size()) return;
                i = next++;
                forRoom.wait(hold, [&] { return end || i == writing || held + jobs[i].size <= kRoom; });
                if (end) return;
                held += jobs[i].size;
            }
            Piece piece;
            try {
                const std::string& name = jobs[i].name;
                piece.data = files.read(name);
                if (name.ends_with(".dds")) shrink(name, piece.data);
                if (name.ends_with("\\level.cform")) piece.tree = collision_tree(piece.data), piece.treeCrc = crc32(piece.tree);
                piece.crc = crc32(piece.data);
            } catch (...) {
                std::lock_guard hold(lock);
                if (!error) error = std::current_exception();
                end = true;
                forRoom.notify_all(), forWriter.notify_all();
                return;
            }
            std::lock_guard hold(lock);
            pieces[i] = std::move(piece);
            pieces[i].ready = true;
            if (i == writing) forWriter.notify_one();
        }
    };
    std::vector<std::jthread> pool;
    struct Ending {  // also when writing fails: before the threads are waited for
        std::mutex& lock;
        std::condition_variable& room;
        bool& end;
        ~Ending() {
            std::lock_guard hold(lock);
            end = true;
            room.notify_all();
        }
    } ending{lock, forRoom, end};
    for (unsigned t = 0; t < std::max(1u, g_threads); ++t) pool.emplace_back(work);

    std::unique_ptr<ArchiveWriter> archive;
    for (size_t i = 0; i < jobs.size(); ++i) {
        const Job& job = jobs[i];
        Piece piece;
        {
            std::unique_lock hold(lock);
            forWriter.wait(hold, [&] { return end || pieces[i].ready; });
            if (error) std::rethrow_exception(error);
            piece = std::move(pieces[i]);
        }
        if (!archive || job.archive != jobs[i - 1].archive) {
            if (archive) archive->finish();
            archive = std::make_unique<ArchiveWriter>(archives[job.archive]);
        }
        archive->add(job.name, piece.data, piece.crc);
        if (!piece.tree.empty()) archive->add(job.name + "_tree", piece.tree, piece.treeCrc);
        {
            std::lock_guard hold(lock);
            writing = i + 1;
            held -= job.size;
        }
        forRoom.notify_all();
        meter.done(job.step, job.size);
    }
    if (archive) archive->finish();
}

// A texture's levels from 512 texels down in the GPU's order. False: it has no larger version than what is always loaded
bool stream_levels(Bytes& d, xr_stream_row& r) {
    unsigned w, h, mips, block;
    r.check = xr_stream_check(d.data(), d.size(), &w, &h, &mips, &block);
    if (!r.check || std::max(w, h) <= xr_stream_base) return false;
    Bytes out;
    size_t at = 128;
    unsigned x = w, y = h;
    for (unsigned l = 0; l < mips; ++l) {
        x = std::max(w >> l, 1u), y = std::max(h >> l, 1u);
        const unsigned size = xr_stream_level(x, y, block);
        if (at + size > d.size()) return false;
        if (std::max(x, y) <= 512) {
            if (!r.levels++) r.w = u16(x), r.h = u16(y);
            const unsigned bw = (x + 3) / 4, bh = (y + 3) / 4;
            const size_t base = out.size();
            out.resize(base + size);
            for (unsigned j = 0; j < bh; ++j)
                for (unsigned i = 0; i < bw; ++i)
                    std::memcpy(&out[base + size_t(xr_stream_place(i, j, bw, bh)) * block], &d[at + size_t(j * bw + i) * block], block);
        }
        at += size;
        if (std::max(x, y) <= 4) break;
    }
    if (std::max(x, y) > 4) return false;  // its smaller levels are missing
    r.block = u8(block);
    r.size = u32(out.size());
    d.swap(out);
    return true;
}

std::vector<std::string> streamed(const GameFiles& files) {
    std::vector<std::string> names;
    for (const std::string& n : files.list("textures\\"))
        if (wanted(n) && n.ends_with(".dds") && xr_stream_folder(n.c_str() + 9)) names.push_back(n);
    return names;
}

void convert_stream_textures(const GameFiles& files, const std::vector<std::string>& names, const fs::path& to, Meter& meter) {
    std::vector<xr_stream_row> rows(names.size());
    std::vector<Bytes> data(names.size());
    parallel_for(names.size(), [&](size_t i) {
        data[i] = files.read(names[i]);
        rows[i].name = xr_stream_name(names[i].substr(9, names[i].size() - 13).c_str());
        if (!stream_levels(data[i], rows[i])) rows[i].size = 0, Bytes().swap(data[i]);
        meter.done(Step::Textures, files.size(names[i]));
    });
    std::vector<size_t> order;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows[i].size) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return rows[a].name < rows[b].name; });
    const auto next_place = [](u32 a) { return (a + 511) & ~511u; };
    const xr_stream_head head = {{'X', 'T', 'S', '1'}, u32(order.size())};
    u32 at = next_place(u32(sizeof head + order.size() * sizeof(xr_stream_row)));
    for (size_t k = 0; k < order.size(); ++k) {
        xr_stream_row& r = rows[order[k]];
        if (k && r.name == rows[order[k - 1]].name) throw std::runtime_error("two textures of one name: " + names[order[k]]);
        r.at = at;
        at = next_place(at + r.size);
    }
    std::ofstream file(to, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(&head), sizeof head);
    for (const size_t i : order) file.write(reinterpret_cast<const char*>(&rows[i]), sizeof rows[i]);
    for (const size_t i : order) {
        const std::string gap(rows[i].at - size_t(file.tellp()), '\0');
        file.write(gap.data(), gap.size());
        file.write(reinterpret_cast<const char*>(data[i].data()), data[i].size());
    }
    file.close();
    if (!file) throw std::runtime_error("cannot write " + to.string() + ". Is the disk full?");
}

}  // namespace

void check_game(const GameFiles& files) {
    for (const std::string level : kLevels)
        if (!files.has("levels\\" + level + "\\level") || !files.has("levels\\" + level + "\\level.cform"))
            throw std::runtime_error("this is not a complete S.T.A.L.K.E.R.: Shadow of Chernobyl (the original of 2007): the level " + level + " is missing");
    for (const char* name : {"config\\system.ltx", "scripts\\_g.script", "shaders\\r1\\lmap.ps"})
        if (!files.has(name)) throw std::runtime_error("this is not a complete S.T.A.L.K.E.R.: Shadow of Chernobyl (the original of 2007): " + std::string(name) + " is missing");
}

void convert_loose(const GameFiles& files, const std::vector<std::string>& names, const fs::path& to, Step step) {
    Meter meter;
    std::vector<Job> jobs;
    meter.all[step] = 0;
    for (const std::string& n : names) {
        jobs.push_back({0, n, files.size(n), step});
        meter.all[step] += jobs.back().size;
    }
    pack(files, jobs, {to}, meter);
}

void convert_world(const GameFiles& files, const GameFiles& modded, const fs::path& out) {
    Meter meter;
    std::vector<Job> jobs;
    std::vector<fs::path> archives = {out / "gamedata.db0"};
    const auto add = [&](const std::string& name, Step step) {
        jobs.push_back({archives.size() - 1, name, files.size(name), step});
        meter.all[step] += jobs.back().size;
    };
    for (const std::string& n : files.list(""))
        if (wanted(n)) add(n, n.starts_with("textures\\") ? Step::Textures : Step::Files);
    for (size_t i = 0; i < std::size(kLevels); ++i) {
        archives.push_back(out / (std::string("gamedata.db") + "3456789abcdefghijk"[i]));
        for (const std::string& n : files.list("levels\\" + std::string(kLevels[i]) + "\\"))
            if (!n.ends_with("level.geomx")) add(n, Step::Levels);  // only the other renderers use it
    }
    const std::vector<std::string> sharp = streamed(modded);
    for (const std::string& n : sharp) meter.all[Step::Textures] += modded.size(n);
    pack(files, jobs, archives, meter);
    convert_stream_textures(modded, sharp, out / "textures.bin", meter);
}
