// Unpacks .7z files (ZRP comes as one). Knows files stored as they are, LZMA and LZMA2; the format is described in the LZMA SDK (7zFormat.txt).
#include <algorithm>
#include <array>

#include "common.h"

namespace {

[[noreturn]] void bad(const char* what) { throw std::runtime_error(std::string("the .7z file is damaged: ") + what); }

struct Reader {
    View d;
    size_t at = 0;
    u8 byte() { return at < d.size() ? d[at++] : (bad("it ends early"), u8(0)); }
    u64 number() {
        const u8 first = byte();
        u64 value = 0;
        u8 mask = 0x80;
        for (int i = 0; i < 8; ++i, mask >>= 1) {
            if (!(first & mask)) return value | u64(first & (mask - 1)) << 8 * i;
            value |= u64(byte()) << 8 * i;
        }
        return value;
    }
    size_t count() {  // of things that each take up room in this header or more
        const u64 n = number();
        if (n > 1u << 24) bad("a number is too large");
        return size_t(n);
    }
    View take(u64 n) {
        if (n > d.size() - at) bad("it ends early");
        at += size_t(n);
        return d.subspan(at - size_t(n), size_t(n));
    }
    std::vector<bool> bits(size_t n) {
        std::vector<bool> out(n);
        u8 b = 0;
        for (size_t i = 0; i < n; ++i) {
            if (i % 8 == 0) b = byte();
            out[i] = b >> (7 - i % 8) & 1;
        }
        return out;
    }
    std::vector<bool> bits_or_all(size_t n) { return byte() ? std::vector<bool>(n, true) : bits(n); }
};

// LZMA: a range coder with adaptive bits over literals, matches and repeated distances
class Lzma {
    using Prob = u16;
    int lc = 0, lp = 0, pb = 0;
    std::vector<Prob> literal;
    struct Length {
        Prob choice[2], low[16][8], mid[16][8], high[256];
    };
    struct Model {
        Prob isMatch[12][16], isRep[12], isRep0[12], isRep1[12], isRep2[12], isRep0Long[12][16], slot[4][64], special[128], align[16];
        Length match, rep;
    } m;
    u32 state = 0, reps[4] = {};
    View src;
    size_t at = 0;
    u32 range = 0, code = 0;

    u32 next() { return at < src.size() ? src[at++] : (bad("its data ends early"), 0); }
    void normalize() {
        if (range < 1u << 24) range <<= 8, code = code << 8 | next();
    }
    u32 bit(Prob& p) {
        const u32 bound = (range >> 11) * p;
        u32 b;
        if (code < bound) range = bound, p = Prob(p + ((2048 - p) >> 5)), b = 0;
        else range -= bound, code -= bound, p = Prob(p - (p >> 5)), b = 1;
        normalize();
        return b;
    }
    u32 direct(int n) {
        u32 r = 0;
        for (; n; --n) {
            range >>= 1;
            const u32 b = code >= range;
            if (b) code -= range;
            r = r << 1 | b;
            normalize();
        }
        return r;
    }
    u32 tree(Prob* p, int n) {
        u32 i = 1;
        for (int k = 0; k < n; ++k) i = i << 1 | bit(p[i]);
        return i - (1u << n);
    }
    u32 reverse(Prob* p, int n) {
        u32 i = 1, r = 0;
        for (int k = 0; k < n; ++k) {
            const u32 b = bit(p[i]);
            i = i << 1 | b, r |= b << k;
        }
        return r;
    }
    u32 length(Length& l, u32 place) {
        if (!bit(l.choice[0])) return tree(l.low[place], 3);
        if (!bit(l.choice[1])) return 8 + tree(l.mid[place], 3);
        return 16 + tree(l.high, 8);
    }

public:
    void properties(u8 b) {
        if (b >= 9 * 5 * 5) bad("unknown LZMA settings");
        lc = b % 9, lp = b / 9 % 5, pb = b / 45;
    }
    void reset() {
        literal.assign(size_t(0x300) << (lc + lp), 1024);
        static_assert(sizeof(Model) % 2 == 0);
        std::fill_n(reinterpret_cast<Prob*>(&m), sizeof m / sizeof(Prob), Prob(1024));
        state = 0;
        std::fill(std::begin(reps), std::end(reps), 0);
    }
    void start(View data) {
        src = data, at = 0;
        if (next()) bad("its data does not start as LZMA");
        range = ~0u, code = 0;
        for (int i = 0; i < 4; ++i) code = code << 8 | next();
    }
    // Decodes until out has "end" bytes. What is in out from "base" on may be repeated
    void decode(Bytes& out, size_t base, size_t end) {
        for (size_t tell = 0; out.size() < end;) {
            if (out.size() >= tell) progress(Step::Zrp, .8 * double(out.size()) / double(out.capacity())), tell = out.size() + (1 << 18);
            const size_t pos = out.size() - base;
            const u32 place = u32(pos) & ((1u << pb) - 1);
            if (!bit(m.isMatch[state][place])) {
                const u32 before = pos ? out.back() : 0;
                Prob* p = &literal[size_t(0x300) * (((u32(pos) & ((1u << lp) - 1)) << lc) + (before >> (8 - lc)))];
                u32 s = 1;
                if (state >= 7) {
                    if (reps[0] >= pos) bad("a distance is too large");
                    u32 old = out[out.size() - reps[0] - 1];
                    do {
                        const u32 b = old >> 7 & 1;
                        old <<= 1;
                        const u32 got = bit(p[((1 + b) << 8) + s]);
                        s = s << 1 | got;
                        if (got != b) break;
                    } while (s < 0x100);
                }
                while (s < 0x100) s = s << 1 | bit(p[s]);
                out.push_back(u8(s));
                state = state < 4 ? 0 : state < 10 ? state - 3 : state - 6;
                continue;
            }
            u32 len;
            if (bit(m.isRep[state])) {
                if (!pos) bad("it repeats nothing");
                if (!bit(m.isRep0[state])) {
                    if (!bit(m.isRep0Long[state][place])) {
                        state = state < 7 ? 9 : 11;
                        if (reps[0] >= pos) bad("a distance is too large");
                        out.push_back(out[out.size() - reps[0] - 1]);
                        continue;
                    }
                } else {
                    u32 d;
                    if (!bit(m.isRep1[state])) d = reps[1];
                    else {
                        if (!bit(m.isRep2[state])) d = reps[2];
                        else d = reps[3], reps[3] = reps[2];
                        reps[2] = reps[1];
                    }
                    reps[1] = reps[0], reps[0] = d;
                }
                len = length(m.rep, place);
                state = state < 7 ? 8 : 11;
            } else {
                reps[3] = reps[2], reps[2] = reps[1], reps[1] = reps[0];
                len = length(m.match, place);
                state = state < 7 ? 7 : 10;
                const u32 slot = tree(m.slot[std::min(len, 3u)], 6);
                u32 d = slot;
                if (slot >= 4) {
                    const int extra = int(slot >> 1) - 1;
                    d = (2 | (slot & 1)) << extra;
                    if (slot < 14) d += reverse(&m.special[d - slot], extra);
                    else d += direct(extra - 4) << 4, d += reverse(m.align, 4);
                }
                reps[0] = d;
                if (d == ~0u) bad("its data ends early");  // the mark for the end
            }
            len += 2;
            if (reps[0] >= pos) bad("a distance is too large");
            if (len > end - out.size()) bad("a match is too long");
            for (; len; --len) out.push_back(out[out.size() - reps[0] - 1]);
        }
    }
};

Bytes lzma(View props, View data, size_t size) {
    if (props.size() != 5) bad("unknown LZMA settings");
    Lzma l;
    l.properties(props[0]);
    l.reset();
    l.start(data);
    Bytes out;
    out.reserve(size);
    l.decode(out, 0, size);
    return out;
}

Bytes lzma2(View data, size_t size) {
    Lzma l;
    Bytes out;
    out.reserve(size);
    Reader r{data};
    size_t base = 0;
    bool ready = false;
    while (const u8 control = r.byte()) {
        if (control < 0x80) {
            if (control > 2) bad("unknown LZMA2 piece");
            if (control == 1) base = out.size();
            size_t n = size_t(r.byte()) << 8;
            const View raw = r.take(n + r.byte() + 1);
            if (raw.size() > size - out.size()) bad("it is longer than it says");
            out.insert(out.end(), raw.begin(), raw.end());
            continue;
        }
        size_t n = size_t(control & 31) << 16, packed;
        n |= size_t(r.byte()) << 8, n |= r.byte(), ++n;
        packed = size_t(r.byte()) << 8, packed |= r.byte(), ++packed;
        const int fresh = control >> 5 & 3;
        if (fresh == 3) base = out.size();
        if (fresh >= 2) l.properties(r.byte());
        if (fresh >= 1) l.reset(), ready = true;
        if (!ready || n > size - out.size()) bad("an LZMA2 piece does not fit");
        l.start(r.take(packed));
        l.decode(out, base, out.size() + n);
    }
    if (out.size() != size) bad("it is shorter than it says");
    return out;
}

struct Folder {
    u32 method = 0;
    bool simple = false;
    Bytes props;
    size_t packs = 1, outs = 1, last = 0;  // last: the output that is not another coder's input
    std::vector<u64> sizes;
    u64 packAt = 0, packSize = 0;
    size_t files = 1;
    bool hasCrc = false;
    u32 crc = 0;
};
struct Stream {
    size_t folder;
    u64 at, size;
    bool hasCrc;
    u32 crc;
};
struct Streams {
    std::vector<Folder> folders;
    std::vector<Stream> files;
};

std::vector<std::pair<bool, u32>> read_crcs(Reader& r, size_t n) {
    std::vector<std::pair<bool, u32>> out;
    for (const bool there : r.bits_or_all(n)) out.push_back({there, there ? get<u32>(r.take(4), 0) : 0});
    return out;
}

Streams read_streams(Reader& r) {
    Streams s;
    std::vector<u64> packs;
    u64 packAt = 0;
    bool split = false;
    auto by_folder = [&](const std::vector<std::vector<u64>>& sizes, const std::vector<std::pair<bool, u32>>& crcs) {
        size_t c = 0;
        s.files.clear();
        for (size_t f = 0; f < s.folders.size(); ++f) {
            const Folder& o = s.folders[f];
            u64 at = 0;
            for (size_t i = 0; i < o.files; ++i) {
                const u64 size = sizes[f][i];
                Stream one{f, at, size, o.files == 1 && o.hasCrc, o.crc};
                if (!one.hasCrc && c < crcs.size()) one.hasCrc = crcs[c].first, one.crc = crcs[c].second, ++c;
                s.files.push_back(one);
                at += size;
            }
        }
    };
    for (u8 id; (id = r.byte()) != 0;) {
        if (id == 6) {
            packAt = r.number();
            const size_t n = r.count();
            for (u8 p; (p = r.byte()) != 0;) {
                if (p == 9) for (size_t i = 0; i < n; ++i) packs.push_back(r.number());
                else if (p == 10) read_crcs(r, n);
                else bad("unknown part");
            }
        } else if (id == 7) {
            if (r.byte() != 11) bad("unknown part");
            const size_t n = r.count();
            if (r.byte()) bad("parts of it are elsewhere");
            for (size_t i = 0; i < n; ++i) {
                Folder f;
                const size_t coders = r.count();
                size_t ins = 0;
                f.outs = 0;
                if (!coders || coders > 32) bad("unknown packing");
                for (size_t c = 0; c < coders; ++c) {
                    const u8 flags = r.byte();
                    u64 method = 0;
                    for (const u8 b : r.take(flags & 15)) method = method << 8 | b;
                    size_t in = 1, out = 1;
                    if (flags & 0x10) in = r.count(), out = r.count();
                    Bytes props;
                    if (flags & 0x20) {
                        const View p = r.take(r.number());
                        props.assign(p.begin(), p.end());
                    }
                    ins += in, f.outs += out;
                    f.method = u32(method), f.props = props;
                    f.simple = coders == 1 && in == 1 && out == 1 && (method == 0 || method == 0x30101 || method == 0x21);
                }
                if (!f.outs || ins + 1 < f.outs) bad("unknown packing");
                std::vector<bool> used(f.outs);
                for (size_t b = 0; b + 1 < f.outs; ++b) {
                    r.number();
                    const size_t out = r.count();
                    if (out >= used.size()) bad("unknown packing");
                    used[out] = true;
                }
                while (f.last + 1 < f.outs && used[f.last]) ++f.last;
                f.packs = ins - (f.outs - 1);
                if (f.packs > 1) for (size_t p = 0; p < f.packs; ++p) r.number();
                s.folders.push_back(f);
            }
            if (r.byte() != 12) bad("unknown part");
            for (Folder& f : s.folders)
                for (size_t i = 0; i < f.outs; ++i) f.sizes.push_back(r.number());
            for (u8 p; (p = r.byte()) != 0;) {
                if (p != 10) bad("unknown part");
                const auto crcs = read_crcs(r, n);
                for (size_t i = 0; i < n; ++i) s.folders[i].hasCrc = crcs[i].first, s.folders[i].crc = crcs[i].second;
            }
        } else if (id == 8) {
            split = true;
            u8 p = r.byte();
            if (p == 13) {
                for (Folder& f : s.folders) f.files = r.count();
                p = r.byte();
            }
            std::vector<std::vector<u64>> sizes;
            for (const Folder& f : s.folders) {
                std::vector<u64> one;
                u64 rest = f.sizes[f.last];
                for (size_t i = 0; i < f.files; ++i) {
                    const u64 size = i + 1 < f.files ? p == 9 ? r.number() : (bad("sizes are missing"), 0) : rest;
                    if (size > rest) bad("a size is too large");
                    rest -= size;
                    one.push_back(size);
                }
                sizes.push_back(one);
            }
            if (p == 9) p = r.byte();
            std::vector<std::pair<bool, u32>> crcs;
            size_t unknown = 0;
            for (const Folder& f : s.folders)
                if (f.files != 1 || !f.hasCrc) unknown += f.files;
            if (p == 10) crcs = read_crcs(r, unknown), p = r.byte();
            if (p) bad("unknown part");
            by_folder(sizes, crcs);
        } else bad("unknown part");
    }
    if (!split) {
        std::vector<std::vector<u64>> sizes;
        for (const Folder& f : s.folders) sizes.push_back({f.sizes[f.last]});
        by_folder(sizes, {});
    }
    size_t p = 0;
    for (Folder& f : s.folders) {
        if (p + f.packs > packs.size()) bad("sizes are missing");
        f.packAt = 32 + packAt, f.packSize = packs[p];
        for (size_t i = 0; i < f.packs; ++i) packAt += packs[p++];
    }
    return s;
}

Bytes unpack(View archive, const Folder& f) {
    const u64 size = f.sizes[f.last];
    if (size > 1u << 30) throw std::runtime_error("the .7z file is too large");
    if (f.packAt > archive.size() || f.packSize > archive.size() - f.packAt) bad("it ends early");
    const View data = archive.subspan(size_t(f.packAt), size_t(f.packSize));
    Bytes out;
    if (f.method == 0x30101) out = lzma(f.props, data, size_t(size));
    else if (f.method == 0x21) out = lzma2(data, size_t(size));
    else out.assign(data.begin(), data.end());
    if (out.size() != size || (f.hasCrc && crc32(out) != f.crc)) bad("a checksum is wrong");
    return out;
}

// Names come from the file: nothing may be written outside the folder
bool safe(const std::u16string& name) {
    if (name.empty() || name[0] == u'/' || name[0] == u'\\' || name.find(u':') != name.npos) return false;
    for (size_t at = 0; at <= name.size();) {
        const size_t end = std::min(name.find_first_of(u"/\\", at), name.size());
        if (name.substr(at, end - at) == u"..") return false;
        at = end + 1;
    }
    return true;
}

}  // namespace

void unpack_7z(View archive, const fs::path& to) {
    static const u8 mark[6] = {'7', 'z', 0xbc, 0xaf, 0x27, 0x1c};
    if (archive.size() < 32 || std::memcmp(archive.data(), mark, 6)) throw std::runtime_error("this is not a .7z file");
    const u64 at = get<u64>(archive, 12), size = get<u64>(archive, 20);
    if (at > archive.size() - 32 || size > archive.size() - 32 - at) bad("it ends early");
    const View head = archive.subspan(size_t(32 + at), size_t(size));
    if (crc32(head) != get<u32>(archive, 28)) bad("a checksum is wrong");
    Bytes text(head.begin(), head.end());
    while (!text.empty() && text[0] == 0x17) {
        Reader r{text, 1};
        const Streams s = read_streams(r);
        if (s.folders.size() != 1 || !s.folders[0].simple) bad("unknown packing");
        text = unpack(archive, s.folders[0]);
    }
    Reader r{text};
    if (r.byte() != 1) bad("it has no table");
    Streams s;
    for (u8 id; (id = r.byte()) != 0;) {
        if (id == 4) s = read_streams(r);
        else if (id == 5) {
            const size_t n = r.count();
            std::vector<bool> empty(n);
            std::vector<std::u16string> names;
            for (u8 type; (type = r.byte()) != 0;) {
                Reader part{r.take(r.number())};
                if (type == 14) empty = part.bits(n);
                else if (type == 17) {
                    if (part.byte()) bad("parts of it are elsewhere");
                    for (size_t i = 0; i < n; ++i) {
                        std::u16string name;
                        while (const u16 c = get<u16>(part.take(2), 0)) name += char16_t(c);
                        names.push_back(name);
                    }
                }
            }
            if (names.size() != n) bad("names are missing");
            size_t next = 0, open = SIZE_MAX;
            Bytes data;
            std::vector<std::pair<size_t, View>> ready;
            std::atomic<size_t> written{0};
            const auto write = [&] {
                parallel_for(ready.size(), [&](size_t i) {
                    write_file(to / fs::path(names[ready[i].first]), ready[i].second);
                    progress(Step::Zrp, .8 + .15 * double(++written) / double(n));
                });
                ready.clear();
            };
            for (size_t i = 0; i < n; ++i) {
                if (empty[i]) continue;  // folders, and files without content
                if (next >= s.files.size()) bad("files are missing");
                const Stream& f = s.files[next++];
                if (!s.folders[f.folder].simple) continue;
                if (!safe(names[i])) bad("a name leads out of the folder");
                if (open != f.folder) write(), data = unpack(archive, s.folders[f.folder]), open = f.folder;
                const View one = View(data).subspan(size_t(f.at), size_t(f.size));
                if (f.hasCrc && crc32(one) != f.crc) bad("a checksum is wrong");
                ready.push_back({i, one});
            }
            write();
        } else bad("unknown part");
    }
}
