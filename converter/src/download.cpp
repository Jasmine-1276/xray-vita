// Fetches the Zone Reclamation Project from its authors' own site. This program holds nothing of it.
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#endif

#include <cstdio>

#include "common.h"

const char* const kZrpPage = "https://www.metacognix.com/files/stlkrsoc/index.html";

#ifdef _WIN32
namespace {

// The one file the rules in zrp.cpp were made for
constexpr wchar_t kHost[] = L"www.metacognix.com", kFile[] = L"/files/stlkrsoc/ZRP_1.09_R4_beta5.7z";
constexpr size_t kSize = 14175235;
constexpr u8 kSha256[32] = {0x81, 0x13, 0x7b, 0x70, 0xbd, 0x19, 0x3c, 0x89, 0xcb, 0xe7, 0x15, 0xc4, 0x60, 0x58, 0x8a, 0x6e,
                            0x2c, 0x3f, 0x27, 0xff, 0xd5, 0xb1, 0x70, 0xeb, 0xc7, 0xdb, 0x2e, 0x1f, 0x48, 0xe0, 0xaa, 0x9b};

struct Handle {
    HINTERNET h;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
    operator HINTERNET() const { return h; }
};

[[noreturn]] void failed(const std::string& why) {
    throw std::runtime_error("ZRP could not be downloaded: " + why + "\n\nYou can get ZRP 1.09 R4 yourself from\n" + kZrpPage +
                             "\nand name the .7z file here, or go on without ZRP.");
}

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
Bytes download_zrp() { throw std::runtime_error(std::string("name ZRP's folder or .7z file with --zrp-from. It is at ") + kZrpPage); }
#endif
