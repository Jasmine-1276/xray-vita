// Makes the console's game archive: what Cordon needs out of the original archives, stored uncompressed, with
// smaller textures.   pack_game GAME_FOLDER OUT.db0 [LEVEL...]      without OUT: sizes by folder
// pack_game GAME_FOLDER OUT --beside ARCHIVE[,ARCHIVE...] LEVEL...   what those archives do not have yet, one archive a level: OUT is "gamedata.db", the common
// files go to OUT3 and the levels to OUT4, OUT5 ... OUTz. The game takes a file from the last archive that has it.
// pack_game GAME_FOLDER textures.bin --textures LEVEL...   the 512 and 256 texel versions of world textures (xr_stream_file.h)
// With ONLY=TEXT in the environment, only files with TEXT in their names.
// GAME_FOLDER holds gamedata.db? and fsgame.ltx. Interface textures and baked shadows stay as they are.
#include <stdio.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#define private public
#include "../engine/xrCore/xrCore.h"
#undef private
#include "../engine/xrCDB/xrCDB.h"
#include "../engine/xrCore/rt_compressor.h"
#include "../platform/include/xr_stream_file.h"

// The archives' tables are scrambled; the game sets this up in x_ray.cpp
typedef void DUMMY_STUFF(const void*, const u32&, void*);
extern DUMMY_STUFF* g_temporary_stuff;
#define TRIVIAL_ENCRYPTOR_DECODER
#include "../engine/xr_3da/trivial_encryptor.h"

static std::vector<std::string> levels;
static bool starts(const std::string& s, const char* with) { return !s.compare(0, strlen(with), with); }
static bool ends(const std::string& s, const char* with) { const size_t n = strlen(with); return s.size() >= n && !s.compare(s.size() - n, n, with); }

static bool wanted(const std::string& n) {
    if (const char* only = getenv("ONLY")) if (n.find(only) == n.npos) return false;
    static const char* const level_names[] = {"aes", "agroprom", "bar", "darkvalley", "deadcity", "factory", "garbage", "military", "pripyat", "prypiat",
        "radar", "rostok", "stancia", "val", "yantar", "x16", "x18", "labx", "sarcofag", "exp-bath", "lost-village", "pryp"};
    const bool world = levels.size() > 1;
    if (starts(n, "levels\\")) {
        for (const std::string& l : levels)
            if (starts(n, ("levels\\" + l + "\\").c_str())) return !ends(n, "level.geomx");  // only the other renderers use it
        return false;
    }
    if (starts(n, "textures\\")) {
        if (ends(n, ".thm") && !starts(n, "textures\\ui\\")) return false;
        if (n.find("_bump") != n.npos) return false;  // for the other renderers
        if (starts(n, "textures\\map\\")) return !starts(n, "textures\\map\\map_mp_");
        if (starts(n, "textures\\terrain\\"))
            for (const char* l : level_names) if ((!world && n.find(std::string("terrain_") + l) != n.npos) || n.find("_mp_") != n.npos) return false;
        return !ends(n, ".ogm") && !ends(n, ".avi");  // films
    }
    if (starts(n, "sounds\\")) {
        if (!world) for (const char* l : level_names) if (starts(n, (std::string("sounds\\characters_voice\\scenario\\") + l + "\\").c_str())) return false;
        return !ends(n, ".rar") && !starts(n, "sounds\\characters_voice\\scenario\\video\\");
    }
    return !starts(n, "shaders\\r2\\");
}

// How many of a texture's largest levels to leave out
static int levels_to_drop(const std::string& n, u32 w, u32 h, int smallest) {
    if (ends(n, "level_lods.dds")) return 1;
    if (ends(n, "level_lods_nm.dds")) return 4;  // loaded, not used
    if (starts(n, "textures\\map\\")) {         // the global map shows all levels; only this one's is seen close
        for (const std::string& l : levels) if (n.find(l.substr(l.find('_') + 1)) != n.npos) return 0;
        return std::min(2, smallest - 1);
    }
    if (starts(n, "levels\\") || starts(n, "textures\\ui\\") || starts(n, "textures\\hud\\") || starts(n, "textures\\sky\\")
        || starts(n, "textures\\wpn\\wpn_crosshair") || starts(n, "textures\\internal\\")) return 0;
    const u32 most = 256;
    int drop = 0;
    while (drop + 1 < smallest && std::max(w, h) >> drop > most) ++drop;
    return drop;
}

static void shrink(const std::string& n, std::vector<u8>& d) {
    if (d.size() < 128 || memcmp(&d[0], "DDS ", 4)) return;
    u32* head = (u32*)&d[0];
    u32 &h = head[3], &w = head[4], &mips = head[7];
    const u32 flags = head[20], four = head[21], bits = head[22], caps2 = head[28];
    if (caps2 || mips < 2) return;  // cube maps and textures without smaller levels
    const int drop = levels_to_drop(n, w, h, int(mips));
    if (!drop) return;
    size_t skip = 0;
    for (int i = 0; i < drop; ++i) {
        const u32 x = std::max(w >> i, 1u), y = std::max(h >> i, 1u);
        skip += flags & 4 ? ((x + 3) / 4) * ((y + 3) / 4) * (four == 0x31545844u /* DXT1 */ ? 8 : 16) : x * y * bits / 8;
    }
    if (128 + skip >= d.size()) return;
    d.erase(d.begin() + 128, d.begin() + 128 + skip);
    head = (u32*)&d[0];
    head[3] = std::max(head[3] >> drop, 1u);
    head[4] = std::max(head[4] >> drop, 1u);
    head[5] = flags & 4 ? ((head[4] + 3) / 4) * ((head[3] + 3) / 4) * (four == 0x31545844u /* DXT1 */ ? 8 : 16) : head[4] * bits / 8;
    head[7] -= drop;
}

struct item { std::string name; const CLocatorAPI::file* file; std::vector<u8> bytes; };

// Chunk 0: the files. Chunk 1: their table. Files keep clear of 64 KB borders when they fit between two.
static bool write_archive(const std::string& path, const std::vector<const item*>& items, FILE* out) {
    if (!out) { perror(path.c_str()); return false; }
    std::vector<u8> table;
    auto put = [&](const void* p, size_t n) { table.insert(table.end(), (const u8*)p, (const u8*)p + n); };
    u32 head[2] = {0, 0};
    fwrite(head, 4, 2, out);
    u32 at = 8;
    static const u8 zero[16] = {};
    for (const item* one : items) {
        const item& i = *one;
        // The layout of the released game, PROTECTED_BUILD in CLocatorAPI::ProcessArchive
        const u32 size = u32(i.bytes.size()), row[3] = {size, size, crc32(size ? &i.bytes[0] : 0, size)};
        const u16 row_size = u16(i.name.size() + 16);
        put(&row_size, 2);
        put(row, 12);
        put(i.name.c_str(), i.name.size());
        put(&at, 4);
        if (size) fwrite(&i.bytes[0], 1, size, out);
        at += size;
        const u32 pad = (16 - at % 16) % 16;
        fwrite(zero, 1, pad, out);
        at += pad;
    }
    const u32 size0 = at - 8, size1 = u32(table.size()), head1[2] = {1, size1};
    fwrite(head1, 4, 2, out);
    fwrite(&table[0], 1, table.size(), out);
    fseek(out, 4, SEEK_SET);
    fwrite(&size0, 4, 1, out);
    const bool bad = ferror(out);
    if (fclose(out) || bad) { puts("could not write the archive"); return false; }
    printf("%s: %zu files, %.1f MB\n", path.c_str(), items.size(), (at + size1 + 8) / 1048576.);
    return true;
}

// Size and sum of every file in an archive made by this program
static bool read_table(const char* path, std::map<std::string, std::pair<u32, u32>>& rows) {
    FILE* f = fopen(path, "rb");
    u32 head[2] = {0, 0};
    if (!f) { perror(path); return false; }
    while (fread(head, 4, 2, f) == 2 && (head[0] & 0x7fffffff) != 1) fseek(f, long(head[1]), SEEK_CUR);
    std::vector<u8> t(head[1]);
    const bool good = (head[0] & 0x7fffffff) == 1 && fread(&t[0], 1, t.size(), f) == t.size();
    fclose(f);
    for (size_t at = 0; good && at < t.size();) {
        const u16 n = *(u16*)&t[at];
        u32 row[3];
        memcpy(row, &t[at + 2], 12);
        rows[std::string((char*)&t[at + 14], n - 16)] = {row[0], row[2]};
        at += 2 + n;
    }
    return good;
}

// A .dds file -> its levels from 512 texels down in the GPU's order
static bool stream_levels(std::vector<u8>& d, xr_stream_row& r) {
    unsigned w, h, mips, block;
    r.check = xr_stream_check(d.data(), d.size(), &w, &h, &mips, &block);
    if (!r.check || std::max(w, h) <= xr_stream_base) return false;
    std::vector<u8> out;
    size_t at = 128;
    r.levels = 0;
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
            for (unsigned j = 0; j < bh; ++j) for (unsigned i = 0; i < bw; ++i)
                memcpy(&out[base + xr_stream_place(i, j, bw, bh) * block], &d[at + (j * bw + i) * block], block);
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

int main(int argc, char** argv) {
    if (argc < 2) { puts("pack_game GAME_FOLDER [OUT.db0 [LEVEL...]]"); return 2; }
    std::map<std::string, std::pair<u32, u32>> beside;
    int first = 3;
    if (argc > 4 && !strcmp(argv[3], "--beside")) {
        for (char* a = strtok(argv[4], ","); a; a = strtok(0, ",")) if (!read_table(a, beside)) return 1;
        first = 5;
    }
    const bool textures = argc > 4 && !strcmp(argv[3], "--textures");
    if (textures) first = 4;
    string_path target = "";
    if (argc > 2 && !realpath(argv[2], target) && !target[0]) { perror(argv[2]); return 1; }  // before the folder changes
    FILE* out = argc > 2 && beside.empty() ? fopen(argv[2], "wb") : 0;
    if (argc > 2 && beside.empty() && !out) { perror(argv[2]); return 1; }
    if (chdir(argv[1])) { perror(argv[1]); return 2; }
    Debug._initialize(false);
    g_temporary_stuff = &trivial_encryptor::decode;
    Core._initialize("pack_game", 0, TRUE, "fsgame.ltx");
    for (int i = first; i < argc; ++i) levels.push_back(argv[i]);
    if (levels.empty()) levels.push_back("l01_escape");

    string_path data;
    FS.update_path(data, "$game_data$", "");
    const size_t cut = strlen(data);
    std::vector<item> items;
    for (const CLocatorAPI::file& f : FS.files) {
        if (strncmp(f.name, data, cut) || f.name[strlen(f.name) - 1] == '\\' || f.vfs == 0xffffffff) continue;
        const item i = {f.name + cut, &f, {}};
        if (textures && (!starts(i.name, "textures\\") || !ends(i.name, ".dds") || !xr_stream_folder(i.name.c_str() + 9))) continue;
        if (wanted(i.name)) items.push_back(i);
    }
    std::vector<xr_stream_row> rows(textures ? items.size() : 0);
    // One thread a core; the archives are read under one lock, as the game does
    std::atomic<size_t> next(0);
    auto work = [&] {
        for (size_t i; (i = next++) < items.size();) {
            CLocatorAPI::archive& a = FS.archives[items[i].file->vfs];
            const CLocatorAPI::file& f = *items[i].file;
            std::vector<u8> packed(f.size_compressed), &out = items[i].bytes;
            {
                static std::mutex one;
                std::lock_guard<std::mutex> g(one);
                DWORD got;
                SetFilePointer(a.hSrcFile, f.ptr, 0, FILE_BEGIN);
                if (f.size_compressed) ReadFile(a.hSrcFile, &packed[0], f.size_compressed, &got, 0);
            }
            if (f.size_real == f.size_compressed) out.swap(packed);
            else {
                out.resize(f.size_real);
                rtc_decompress(&out[0], f.size_real, &packed[0], f.size_compressed);
            }
            if (textures) {
                memset(&rows[i], 0, sizeof rows[i]);
                rows[i].name = xr_stream_name(items[i].name.substr(9, items[i].name.size() - 13).c_str());
                if (!stream_levels(out, rows[i])) rows[i].size = 0;
            } else if (ends(items[i].name, ".dds")) shrink(items[i].name, out);
        }
    };
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < std::max(1u, std::min(8u, std::thread::hardware_concurrency())); ++i) threads.emplace_back(work);
    for (std::thread& t : threads) t.join();

    if (textures) {
        std::vector<size_t> order;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].size) order.push_back(i);
            else if (getenv("LIST")) printf("left out: %s\n", items[i].name.c_str());
        }
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return rows[a].name < rows[b].name; });
        const xr_stream_head head = {{'X', 'T', 'S', '1'}, u32(order.size())};
        const auto next_place = [](u32 a) { return (a + 511) & ~511u; };
        u32 at = next_place(u32(sizeof head + order.size() * sizeof(xr_stream_row)));
        for (size_t k = 0; k < order.size(); ++k) {
            if (k && rows[order[k]].name == rows[order[k - 1]].name) { printf("two of one name: %s\n", items[order[k]].name.c_str()); return 1; }
            rows[order[k]].at = at;
            at = next_place(at + rows[order[k]].size);
        }
        fwrite(&head, sizeof head, 1, out);
        for (size_t i : order) fwrite(&rows[i], sizeof rows[i], 1, out);
        for (size_t i : order) { fseek(out, long(rows[i].at), SEEK_SET); fwrite(&items[i].bytes[0], 1, rows[i].size, out); }
        const bool good = !ferror(out) && !fclose(out);
        printf("%zu of %zu textures, %.1f MB\n", order.size(), items.size(), at / 1048576.);
        return good ? 0 : 1;
    }

    // The tree that collision queries walk; see CDB::MODEL::load
    for (size_t i = 0; i < items.size(); ++i) {
        if (!ends(items[i].name, "\\level.cform")) continue;
        u32* head = (u32*)&items[i].bytes[0];  // hdrCFORM: version, vertices, triangles, box
        Fvector* vertices = (Fvector*)(head + 9);
        CDB::MODEL model;
        model.keep_tree = true;
        model.build(vertices, head[1], (CDB::TRI*)(vertices + head[1]), head[2]);
        xr_vector<u32> nodes;
        model.save_tree(nodes);
        item tree = {items[i].name + "_tree", 0, {}};
        tree.bytes.assign((u8*)&nodes[0], (u8*)(&nodes[0] + nodes.size()));
        if (getenv("ONLY")) items[i] = tree; else items.push_back(tree);
    }

    std::map<std::string, std::pair<u32, double>> sums;
    double total = 0;
    for (const item& i : items) {
        std::string dir = i.name.substr(0, i.name.find('\\'));
        if (dir == "textures" || dir == "sounds" || dir == "meshes") { const size_t at = i.name.find('\\', dir.size() + 1); if (at != i.name.npos) dir = i.name.substr(0, at); }
        sums[dir].first++;
        sums[dir].second += i.bytes.size();
        total += i.bytes.size();
    }
    for (const auto& s : sums) printf("%-28s %6u files %9.2f MB\n", s.first.c_str(), s.second.first, s.second.second / 1048576);
    printf("%-28s %6zu files %9.2f MB\n", "all", items.size(), total / 1048576);
    if (argc < 3) {
        if (getenv("LIST")) for (const item& i : items) printf("= %s %zu\n", i.name.c_str(), i.bytes.size());
        return 0;
    }

    std::vector<const item*> all;
    if (beside.empty()) {
        for (const item& i : items) all.push_back(&i);
        return write_archive(argv[2], all, out) ? 0 : 1;
    }
    std::map<std::string, std::vector<const item*>> parts;
    for (const item& i : items) {
        const auto has = beside.find(i.name);
        const u32 size = u32(i.bytes.size());
        if (has != beside.end() && has->second.first == size && has->second.second == crc32(size ? &i.bytes[0] : 0, size)) continue;
        const bool level = starts(i.name, "levels\\");
        parts[level ? i.name.substr(7, i.name.find('\\', 7) - 7) : ""].push_back(&i);
    }
    char letter = '3';
    for (const auto& p : parts) {
        const std::string path = std::string(target) + letter;
        printf("%s ", p.first.empty() ? "(common)" : p.first.c_str());
        if (!write_archive(path, p.second, fopen(path.c_str(), "wb"))) return 1;
        letter = letter == '9' ? 'a' : char(letter + 1);
    }
    return 0;
}
