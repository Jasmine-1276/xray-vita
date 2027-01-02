// Reads Shadow of Chernobyl archives. A port of xray_level_budget.py, which was
// checked against the engine's own encoders.
#include <algorithm>
#include <array>
#include <fstream>
#include <numeric>
#include <optional>

#include "common.h"
#include "../../xray_vita/engine/xrCore/xr_huf.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

constexpr u32 kCompressed = 0x80000000;

struct Random {
    u32 seed;
    u8 next() { return u8((seed = 0x08088405u * seed + 1) >> 24); }
};

struct Key {
    u32 iterations, tableSeed, streamSeed;
};
constexpr Key kWorldwide{1024, 6011979, 24031979}, kRussian{2048, 20091958, 20031955};

Bytes descramble(View data, const Key& key) {
    std::array<u8, 256> table, back;
    std::iota(table.begin(), table.end(), u8(0));
    Random rnd{key.tableSeed};
    for (u32 i = 0; i < key.iterations; ++i) {
        const u8 j = rnd.next();
        u8 k = rnd.next();
        while (j == k) k = rnd.next();
        std::swap(table[j], table[k]);
    }
    for (int i = 0; i < 256; ++i) back[table[i]] = u8(i);
    Bytes out(data.size());
    Random stream{key.streamSeed};
    for (size_t i = 0; i < data.size(); ++i) out[i] = back[data[i] ^ stream.next()];
    return out;
}

// The archive file tables are packed as xr_huf.h says
Bytes huf_decode(View src, size_t limit) {
    if (src.size() < 4) throw std::runtime_error("packed file table is too short");
    // even its longest repeats, 60 bytes, take a few bits each
    const size_t most = std::min<size_t>(src.size() * 8 * xr_huf::LONGEST, limit);
    Bytes out(std::min<size_t>(xr_huf::unpacked_size(src.data(), src.size()), most));
    if (xr_huf::unpack(out.data(), out.size(), src.data(), src.size()) != out.size())
        throw std::runtime_error("packed file table ended early");
    return out;
}

// The files themselves are packed as xray_vita/engine/xrCore/xr_lz.h says (the LZO1X format)
Bytes lzo_decode(View src, size_t size) {
    Bytes out;
    out.reserve(size);
    size_t ip = 0;
    auto byte = [&]() -> u32 {
        if (ip >= src.size()) throw std::runtime_error("LZO data ended early");
        return src[ip++];
    };
    auto literals = [&](size_t n) {
        if (n > src.size() - ip || out.size() + n > size) throw std::runtime_error("bad LZO literals");
        out.insert(out.end(), src.begin() + ip, src.begin() + ip + n);
        ip += n;
    };
    auto extended = [&](u32 base) {
        u32 b, t = base;
        while ((b = byte()) == 0) t += 255;
        return t + b;
    };
    int state = 0;  // literals just copied: 0, 1-3, or 4 for a long run
    if (src.size() && src[0] > 17) {
        const u32 n = byte() - 17;
        literals(n);
        state = n < 4 ? n : 4;
    }
    for (;;) {
        const u32 t = byte();
        size_t dist, length;
        if (t < 16) {
            if (state == 0) {
                literals((t ? t : extended(15)) + 3);
                state = 4;
                continue;
            }
            dist = 1 + (t >> 2) + (byte() << 2);
            length = 2;
            if (state == 4) dist += 0x800, length = 3;
        } else if (t >= 64) {
            dist = 1 + (t >> 2 & 7) + (byte() << 3);
            length = (t >> 5) + 1;
        } else if (t >= 32) {
            length = (t & 31 ? t & 31 : extended(31)) + 2;
            dist = 1 + (byte() >> 2);
            dist += byte() << 6;
        } else {
            length = (t & 7 ? t & 7 : extended(7)) + 2;
            dist = ((t & 8) << 11) + (byte() >> 2);
            dist += byte() << 6;
            if (dist == 0) break;
            dist += 0x4000;
        }
        if (dist > out.size() || out.size() + length > size) throw std::runtime_error("bad LZO match");
        const u32 tail = src[ip - 2] & 3;
        for (; length; --length) out.push_back(out[out.size() - dist]);
        literals(tail);
        state = tail;
    }
    if (out.size() != size) throw std::runtime_error("LZO size mismatch");
    return out;
}

struct TableEntry {
    std::string name;
    u32 offset, real, packed;
};

std::optional<std::vector<TableEntry>> parse_table(View data, u64 archiveSize, bool partial) {
    std::vector<TableEntry> entries;
    for (size_t pos = 0; pos < data.size();) {
        if (pos + 2 > data.size() || pos + 2 + get<u16>(data, pos) > data.size()) {
            if (partial && !entries.empty()) break;
            return {};
        }
        const u32 n = get<u16>(data, pos);
        if (n <= 16 || n >= 600) return {};
        TableEntry e;
        e.real = get<u32>(data, pos + 2);
        e.packed = get<u32>(data, pos + 6);
        e.name.assign(reinterpret_cast<const char*>(&data[pos + 14]), n - 16);
        e.offset = get<u32>(data, pos + n - 2);
        if (u64(e.offset) + e.packed > archiveSize) return {};
        for (char c : e.name)
            if (u8(c) < 32) return {};
        entries.push_back(std::move(e));
        pos += n + 2;
    }
    return entries;
}

std::vector<TableEntry> read_table(const HeldFile& in, const fs::path& path) {
    const u64 total = in.size();
    u32 head[2];
    for (u64 at = 0; at + 8 <= total; at += 8 + u64(head[1])) {
        in.read(head, 8, at);
        if ((head[0] & ~kCompressed) != 1) continue;
        if (head[1] > total - at - 8) break;
        Bytes raw(head[1]);
        in.read(raw.data(), raw.size(), at + 8);
        if (!(head[0] & kCompressed)) {
            if (auto t = parse_table(raw, total, false)) return *t;
            break;
        }
        for (int attempt = 0; attempt < 3; ++attempt) try {
                const Bytes data = attempt == 2 ? raw : descramble(raw, attempt ? kRussian : kWorldwide);
                // Try a little first, so that a wrong key fails quickly
                if (get<u32>(data, 0) > 64u << 20 ||
                    !parse_table(huf_decode(data, 4096), total, true))
                    continue;
                if (auto t = parse_table(huf_decode(data, SIZE_MAX), total, false)) return *t;
            } catch (const std::runtime_error&) {
            }
        break;
    }
    throw std::runtime_error("cannot read the file table of " + path.string());
}

}  // namespace

#ifdef _WIN32
namespace {

std::string reason(DWORD error) {
    const char* const said = error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION
                                 ? "another program is using it. Close Steam and the game, and wait until a virus scan is over"
                             : error == ERROR_ACCESS_DENIED ? "Windows does not allow it. A virus scanner may be blocking the converter"
                             : error == ERROR_CRC || error == ERROR_IO_DEVICE || error == ERROR_SECTOR_NOT_FOUND ? "the disk could not read it. Check the disk, and the game's files in Steam or GOG"
                             : error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? "it is not there any more"
                                                                                               : "Windows could not read it";
    return std::string(said) + " (Windows error " + std::to_string(error) + ")";
}

// Tries again for ten seconds
template <class Fn>
void patiently(const fs::path& path, const Fn& works) {
    for (int attempt = 0;; ++attempt) {
        if (works()) return;
        const DWORD error = GetLastError();
        if (attempt == 100 || error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
            throw std::runtime_error("cannot read " + path.string() + ":\n" + reason(error));
        if (g_stop || g_abort) throw Stopped();
        Sleep(100);
    }
}

}  // namespace

HeldFile::HeldFile(const fs::path& p) : path(p) {
    HANDLE h = INVALID_HANDLE_VALUE;
    patiently(path, [&] {
        h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        return h != INVALID_HANDLE_VALUE;
    });
    handle = intptr_t(h);
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size)) {
        const DWORD error = GetLastError();
        CloseHandle(h);
        throw std::runtime_error("cannot read " + path.string() + ":\n" + reason(error));
    }
    length = u64(size.QuadPart);
}

HeldFile::~HeldFile() { CloseHandle(HANDLE(handle)); }

void HeldFile::read(void* to, size_t size, u64 from) const {
    if (from > length || size > length - from) throw std::runtime_error(path.string() + " is cut short");
    for (size_t done = 0; done < size;) {
        DWORD got = 0;
        patiently(path, [&] {
            OVERLAPPED place{};
            place.Offset = DWORD(from + done), place.OffsetHigh = DWORD((from + done) >> 32);
            return ReadFile(HANDLE(handle), static_cast<u8*>(to) + done, DWORD(std::min<size_t>(size - done, 64u << 20)), &got, &place) != 0;
        });
        if (!got) throw std::runtime_error(path.string() + " is cut short");
        done += got;
    }
}
#else
HeldFile::HeldFile(const fs::path& p) : path(p), handle(::open(p.c_str(), O_RDONLY)) {
    struct stat s;
    if (handle < 0 || fstat(int(handle), &s)) {
        if (handle >= 0) ::close(int(handle));
        throw std::runtime_error("cannot read " + path.string());
    }
    length = u64(s.st_size);
}

HeldFile::~HeldFile() { ::close(int(handle)); }

void HeldFile::read(void* to, size_t size, u64 from) const {
    for (size_t done = 0; done < size;) {
        const ssize_t got = pread(int(handle), static_cast<u8*>(to) + done, size - done, off_t(from + done));
        if (got <= 0) throw std::runtime_error("cannot read " + path.string());
        done += size_t(got);
    }
}
#endif

std::string lower(std::string s) {
    for (char& c : s) c = c == '/' ? '\\' : c >= 'A' && c <= 'Z' ? char(c + 32) : c;
    return s;
}

std::vector<Chunk> read_chunks(View data) {
    std::vector<Chunk> out;
    for (size_t pos = 0; pos + 8 <= data.size();) {
        const u32 id = get<u32>(data, pos), size = get<u32>(data, pos + 4);
        if (id & kCompressed) throw std::runtime_error("compressed chunk is not supported");
        if (size > data.size() - pos - 8) throw std::runtime_error("chunk is cut short");
        out.push_back({id, data.subspan(pos + 8, size)});
        pos += 8 + size;
    }
    return out;
}

View find_chunk(View data, u32 id) {
    for (const Chunk& c : read_chunks(data))
        if (c.id == id) return c.body;
    throw std::runtime_error("chunk " + std::to_string(id) + " is missing");
}

std::string read_string(View data, size_t& pos) {
    std::string s;
    while (const char c = get<char>(data, pos++)) s += c;
    return s;
}

GameFiles::GameFiles(const fs::path& root, bool withLoose) {
    std::vector<fs::path> archives;
    for (const auto& e : fs::directory_iterator(root)) {
        const std::string kind = lower(e.path().extension().string());
        if (e.is_regular_file() && kind.size() > 3 && kind.starts_with(".db")) archives.push_back(e.path());  // not Windows' Thumbs.db
    }
    // Later archives replace files from earlier ones, as in the engine
    std::sort(archives.begin(), archives.end(), [](const fs::path& a, const fs::path& b) {
        return lower(a.filename().string()) < lower(b.filename().string());
    });
    std::vector<std::vector<TableEntry>> tables(archives.size());
    std::vector<std::shared_ptr<const HeldFile>> open(archives.size());
    parallel_for(archives.size(), [&](size_t i) {
        open[i] = std::make_shared<const HeldFile>(archives[i]);
        tables[i] = read_table(*open[i], archives[i]);
    });
    for (size_t i = 0; i < tables.size(); ++i)
        for (TableEntry& e : tables[i])
            files[lower(e.name)] = {archives[i], open[i], e.offset, e.real, e.packed};

    if (!withLoose) return;
    const fs::path loose = fs::is_directory(root / "gamedata") ? root / "gamedata" : root;
    for (const char* sub : {"levels", "textures"})
        if (fs::is_directory(loose / sub))
            for (const auto& e : fs::recursive_directory_iterator(loose / sub))
                if (e.is_regular_file()) {
                    const u32 size = u32(e.file_size());
                    files[lower(fs::relative(e.path(), loose).string())] = {e.path(), nullptr, 0, size, size};
                }
}

void GameFiles::put_over(const std::map<std::string, fs::path>& loose) {
    for (const auto& [name, path] : loose) {
        const u32 size = u32(fs::file_size(path));
        files[name] = {path, nullptr, 0, size, size};
    }
}

Bytes GameFiles::read(const std::string& name) const {
    const auto it = files.find(name);
    if (it == files.end()) throw std::runtime_error("missing game file: " + name);
    const Entry& e = it->second;
    Bytes raw(e.packed);
    try {
        if (e.open) e.open->read(raw.data(), raw.size(), e.offset);
        else HeldFile(e.file).read(raw.data(), raw.size(), e.offset);
        return e.packed == e.real ? raw : lzo_decode(raw, e.real);
    } catch (const std::runtime_error& err) {
        throw std::runtime_error(name + ": " + err.what());
    }
}

std::vector<std::string> GameFiles::list(const std::string& prefix) const {
    std::vector<std::string> out;
    for (auto it = files.lower_bound(prefix); it != files.end() && it->first.starts_with(prefix); ++it)
        if (it->first.back() != '\\') out.push_back(it->first);
    return out;
}

void write_file(const fs::path& path, View data) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), data.size());
    out.close();
    if (!out) throw std::runtime_error("cannot write " + path.string());
}

Bytes read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    return Bytes(std::istreambuf_iterator<char>(in), {});
}

u32 crc32(View data) {
    static const auto table = [] {
        std::array<u32, 256> t;
        for (u32 n = 0; n < 256; ++n) {
            u32 c = n;
            for (int i = 0; i < 8; ++i) c = c >> 1 ^ (c & 1 ? 0xEDB88320 : 0);
            t[n] = c;
        }
        return t;
    }();
    u32 crc = ~0u;
    for (const u8 b : data) crc = crc >> 8 ^ table[u8(crc) ^ b];
    return ~crc;
}
