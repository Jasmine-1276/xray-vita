// Fetches the Zone Reclamation Project from its authors' own site. This program holds nothing of it.
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#endif

#include <cmath>
#include <cstdio>

#include "common.h"

const char* const kZrpPage = "https://www.metacognix.com/files/stlkrsoc/index.html";

namespace {

// The one file the rules in zrp.cpp were made for
constexpr size_t kSize = 14175235;
constexpr u8 kSha256[32] = {0x81, 0x13, 0x7b, 0x70, 0xbd, 0x19, 0x3c, 0x89, 0xcb, 0xe7, 0x15, 0xc4, 0x60, 0x58, 0x8a, 0x6e,
                            0x2c, 0x3f, 0x27, 0xff, 0xd5, 0xb1, 0x70, 0xeb, 0xc7, 0xdb, 0x2e, 0x1f, 0x48, 0xe0, 0xaa, 0x9b};

[[noreturn]] void failed(const std::string& why) {
    throw std::runtime_error("ZRP could not be downloaded: " + why + "\n\nYou can get ZRP 1.09 R4 yourself from\n" + kZrpPage +
                             "\nand name the .7z file here, or go on without ZRP.");
}

#ifdef _WIN32
constexpr wchar_t kHost[] = L"www.metacognix.com", kFile[] = L"/files/stlkrsoc/ZRP_1.09_R4_beta5.7z";

struct Handle {
    HINTERNET h;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
    operator HINTERNET() const { return h; }
};

bool known(View data) {
    u8 sum[32];
    return data.size() == kSize && BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<u8*>(data.data()), ULONG(data.size()), sum, 32) == 0 &&
           !std::memcmp(sum, kSha256, 32);
}

}  // namespace

Bytes download_zrp() {
    progress(Step::Download, 0, "connecting");
    const Handle session{WinHttpOpen(L"xray-data-converter", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    const Handle connection{session ? WinHttpConnect(session, kHost, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr};
    const Handle request{connection ? WinHttpOpenRequest(connection, L"GET", kFile, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr};
    if (!request || !WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(request, nullptr))
        failed("the site cannot be reached (error " + std::to_string(GetLastError()) + ")");
    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) failed("the site answered " + std::to_string(status));
    Bytes data(kSize + 1);  // a longer file is another one
    size_t have = 0;
    while (have < data.size()) {
        DWORD got = 0;
        if (!WinHttpReadData(request, data.data() + have, DWORD(std::min<size_t>(data.size() - have, 1 << 16)), &got)) failed("the connection broke off");
        if (!got) break;
        have += got;
        char detail[40];
        std::snprintf(detail, sizeof detail, "%.1f of %.1f MB", have / 1e6, kSize / 1e6);
        progress(Step::Download, double(have) / kSize, detail);
    }
    data.resize(have);
    if (!known(data)) failed("the file there is not the version this program knows (1.09 R4 beta 5)");
    return data;
}
#else
constexpr char kAddress[] = "https://www.metacognix.com/files/stlkrsoc/ZRP_1.09_R4_beta5.7z";

// FIPS 180-4
void sha256(View data, u8 (&sum)[32]) {
    const auto behind = [](long double x) { return u32((x - std::floor(x)) * 4294967296.0L); };  // the first 32 bits behind the point
    u32 h[8], k[64];
    for (int n = 2, have = 0; have < 64; ++n) {
        bool prime = true;
        for (int d = 2; d * d <= n; ++d) prime = prime && n % d;
        if (!prime) continue;
        if (have < 8) h[have] = behind(std::sqrt(static_cast<long double>(n)));
        k[have++] = behind(std::cbrt(static_cast<long double>(n)));
    }
    Bytes all(data.begin(), data.end());
    all.push_back(0x80);
    while (all.size() % 64 != 56) all.push_back(0);
    for (int i = 7; i >= 0; --i) all.push_back(u8(u64(data.size()) * 8 >> (8 * i)));
    const auto turn = [](u32 x, int n) { return x >> n | x << (32 - n); };
    for (size_t at = 0; at < all.size(); at += 64) {
        u32 w[64], v[8];
        for (int i = 0; i < 16; ++i) w[i] = u32(all[at + 4 * i]) << 24 | all[at + 4 * i + 1] << 16 | all[at + 4 * i + 2] << 8 | all[at + 4 * i + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + w[i - 7] + (turn(w[i - 15], 7) ^ turn(w[i - 15], 18) ^ w[i - 15] >> 3) + (turn(w[i - 2], 17) ^ turn(w[i - 2], 19) ^ w[i - 2] >> 10);
        std::memcpy(v, h, sizeof v);
        for (int i = 0; i < 64; ++i) {
            const u32 a = v[7] + (turn(v[4], 6) ^ turn(v[4], 11) ^ turn(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const u32 b = (turn(v[0], 2) ^ turn(v[0], 13) ^ turn(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            for (int j = 7; j > 0; --j) v[j] = v[j - 1];
            v[4] += a, v[0] = a + b;
        }
        for (int i = 0; i < 8; ++i) h[i] += v[i];
    }
    for (int i = 0; i < 32; ++i) sum[i] = u8(h[i / 4] >> (24 - 8 * (i % 4)));
}

bool known(View data) {
    u8 sum[32];
    if (data.size() != kSize) return false;
    sha256(data, sum);
    return !std::memcmp(sum, kSha256, 32);
}

}  // namespace

// With the system's curl. It checks the site's certificate; what came is checked here
Bytes download_zrp() {
    progress(Step::Download, 0, "connecting");
    Bytes data;
    try {
        data = run_program("curl", {"--fail", "--silent", "--show-error", "--proto", "=https", "--max-filesize", std::to_string(kSize), kAddress}, {}, [](const Bytes& have) {
            char detail[40];
            std::snprintf(detail, sizeof detail, "%.1f of %.1f MB", have.size() / 1e6, kSize / 1e6);
            if (!have.empty()) progress(Step::Download, double(have.size()) / kSize, detail);
        });
    } catch (const Stopped&) {
        throw;
    } catch (const std::exception& e) {
        failed(e.what());
    }
    if (!known(data)) failed("the file there is not the version this program knows (1.09 R4 beta 5)");
    return data;
}
#endif
