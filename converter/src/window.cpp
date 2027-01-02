// The converter's window: asks for the original game, the Enhanced Edition and what to take of ZRP, and makes the folder for the console.
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>

#include "common.h"

namespace {

enum { GAME = 100, GAME_FIND, GAME_SAYS, HAS_EE, EE, EE_FIND, EE_SAYS, FILMS_OLD, FILMS_EE, HAS_ZRP, GAMEPLAY, ZRP_FROM, ZRP_FIND, OUT_TO, OUT_FIND, OUT_SAYS, START, BAR, SAYS, TITLE,
       FFMPEG, FFMPEG_FIND, FFMPEG_SAYS, MODS, MOD_ADD, MOD_REMOVE, MOD_UP,
       ROWS = 200 };  // from ROWS on: name, bar and percentage of each step
constexpr UINT WM_STEP = WM_APP, WM_END = WM_APP + 1;
constexpr COLORREF kGood = RGB(0, 110, 40), kBad = RGB(180, 40, 0);
struct Told { Step step; double part; std::wstring detail; };
struct End { bool good, stopped; std::wstring text, note; };

HWND window;
HFONT font, bold;
int dpi = 96;
std::vector<HWND> questions, work;  // the controls of the two pages
std::vector<HWND>* page = &questions;
std::vector<Step> steps;
double parts[kSteps];
bool gameGood = false, eeGood = false, ffmpegGood = false, outGood = false;
std::wstring result;  // the finished folder
ULONGLONG began;
double filmsWeight = 1;  // 4K films take several times as long
std::thread worker;
bool running = false;

std::wstring wide(const std::string& s) {
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
HWND item(int id) { return GetDlgItem(window, id); }
std::wstring text_in(int id) {
    std::wstring s(size_t(GetWindowTextLengthW(item(id))) + 1, 0);
    s.resize(size_t(GetWindowTextW(item(id), s.data(), int(s.size()))));
    while (!s.empty() && (s.back() == L' ' || s.back() == L'"')) s.pop_back();
    while (!s.empty() && (s[0] == L' ' || s[0] == L'"')) s.erase(0, 1);
    return s;
}

HWND add(const wchar_t* kind, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h) {
    const HWND made = CreateWindowExW(!wcscmp(kind, L"EDIT") ? WS_EX_CLIENTEDGE : 0, kind, text, WS_CHILD | WS_VISIBLE | style, MulDiv(x, dpi, 96), MulDiv(y, dpi, 96),
                                      MulDiv(w, dpi, 96), MulDiv(h, dpi, 96), window, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(made, WM_SETFONT, WPARAM(font), TRUE);
    if (page) page->push_back(made);
    return made;
}

// Where GOG and Steam say a game is
std::wstring installed(const wchar_t* gog, const wchar_t* steam, const wchar_t* sign) {
    for (const std::wstring key : {std::wstring(L"SOFTWARE\\GOG.com\\Games\\") + gog, std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Steam App ") + steam})
        for (const DWORD view : {RRF_SUBKEY_WOW6432KEY, RRF_SUBKEY_WOW6464KEY})
            for (const wchar_t* value : {L"path", L"InstallLocation"}) {
                wchar_t path[1024];
                DWORD size = sizeof path;
                std::error_code e;
                if (!RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), value, RRF_RT_REG_SZ | view, nullptr, path, &size) && fs::exists(fs::path(path) / sign, e)) return path;
            }
    return {};
}

// Empty if nothing was chosen. from: the folder to start in
std::wstring choose(const std::wstring& from, bool file, const wchar_t* title) {
    std::wstring result_path;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return {};
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | (file ? 0 : FOS_PICKFOLDERS));
    const COMDLG_FILTERSPEC kinds[] = {{L"ZRP 1.09 R4 (*.7z)", L"*.7z"}};
    if (file) dialog->SetFileTypes(1, kinds);
    dialog->SetTitle(title);
    IShellItem* there = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(from.c_str(), nullptr, IID_PPV_ARGS(&there)))) {
        if (!file) dialog->SetFolder(there);
        there->Release();
    }
    IShellItem* chosen = nullptr;
    PWSTR path = nullptr;
    if (SUCCEEDED(dialog->Show(window)) && SUCCEEDED(dialog->GetResult(&chosen)) && SUCCEEDED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        result_path = path;
        CoTaskMemFree(path);
    }
    if (chosen) chosen->Release();
    dialog->Release();
    return result_path;
}

void browse(int into, bool file, const wchar_t* title) {
    if (const std::wstring path = choose(text_in(into), file, title); !path.empty()) SetWindowTextW(item(into), path.c_str());
}

// The list of mods, in the order in which they go in
std::vector<fs::path> mods() {
    std::vector<fs::path> all;
    for (LRESULT i = 0, n = SendMessageW(item(MODS), LB_GETCOUNT, 0, 0); i < n; ++i) {
        std::wstring s(size_t(SendMessageW(item(MODS), LB_GETTEXTLEN, WPARAM(i), 0)) + 1, 0);
        s.resize(size_t(SendMessageW(item(MODS), LB_GETTEXT, WPARAM(i), LPARAM(s.data()))));
        all.push_back(s);
    }
    return all;
}

void set_mods(const std::vector<fs::path>& all, int selected) {
    SendMessageW(item(MODS), LB_RESETCONTENT, 0, 0);
    for (const fs::path& m : all) SendMessageW(item(MODS), LB_ADDSTRING, 0, LPARAM(m.c_str()));
    SendMessageW(item(MODS), LB_SETCURSEL, WPARAM(selected), 0);
    EnableWindow(item(MOD_REMOVE), selected >= 0);
    EnableWindow(item(MOD_UP), selected > 0);
}

void change_mods(int what) {
    std::vector<fs::path> all = mods();
    int at = int(SendMessageW(item(MODS), LB_GETCURSEL, 0, 0));
    if (what == MOD_ADD) {
        const std::wstring path = choose(all.empty() ? L"" : all.back().parent_path().wstring(), false, L"A mod's folder: the one with \"gamedata\" in it");
        if (path.empty()) return;
        try {
            mod_root(path);
        } catch (const std::exception& e) {
            MessageBoxW(window, wide(e.what()).c_str(), L"X-Ray Vita converter", MB_ICONERROR);
            return;
        }
        if (std::find(all.begin(), all.end(), fs::path(path)) == all.end()) all.push_back(path);
        at = int(all.size()) - 1;
    } else if (at < 0) return;
    else if (what == MOD_REMOVE) {
        all.erase(all.begin() + at);
        at = std::min(at, int(all.size()) - 1);
    } else if (what == MOD_UP && at > 0) {
        std::swap(all[size_t(at)], all[size_t(at) - 1]);
        --at;
    }
    set_mods(all, at);
}

void say(int id, const std::wstring& s) {
    if (text_in(id) != s) SetWindowTextW(item(id), s.c_str()), InvalidateRect(item(id), nullptr, TRUE);
}

// Says below each folder whether it is the right one
void check() {
    std::error_code e;
    const fs::path game = text_in(GAME), ee = text_in(EE), out = text_in(OUT_TO);
    gameGood = !game.empty() && fs::exists(game / L"gamedata.db0", e);
    say(GAME_SAYS, gameGood ? L"\x2713 The game is there." : game.empty() ? L"Please choose the folder where the 2007 game is installed."
                 : fs::exists(game / L"resources" / L"resources.db0", e) ? L"\x2717 This looks like the Enhanced Edition. The regular edition of 2007 is needed here." : L"\x2717 The game is not in this folder: there is no gamedata.db0.");
    const bool wanted = IsDlgButtonChecked(window, HAS_EE) == BST_CHECKED;
    eeGood = !wanted || (!ee.empty() && fs::exists(ee / L"resources" / L"resources.db0", e));
    say(EE_SAYS, !wanted ? L"Not used. The game works without it." : eeGood ? L"\x2713 The Enhanced Edition is there."
               : ee.empty() ? L"Please choose its folder, or remove the tick if you do not have it." : L"\x2717 The Enhanced Edition is not in this folder: there is no resources\\resources.db0.");
    const bool films = wanted && eeGood && fs::exists(ee / L"gamedata" / L"textures" / L"intro" / L"intro_stalker.mp4", e);
    EnableWindow(item(FILMS_EE), films);
    if (!films && IsDlgButtonChecked(window, FILMS_EE)) CheckRadioButton(window, FILMS_OLD, FILMS_EE, FILMS_OLD);
    // Started only when another one is named: this runs at every key that is typed
    static fs::path tried;
    static std::string fault;
    const fs::path ffmpeg = find_ffmpeg(text_in(FFMPEG));
    if (ffmpeg != tried) tried = ffmpeg, fault = ffmpeg.empty() ? "" : ffmpeg_fault(ffmpeg);
    ffmpegGood = !ffmpeg.empty() && fault.empty();
    say(FFMPEG_SAYS, ffmpegGood ? L"\x2713 FFmpeg is there." : !ffmpeg.empty() ? L"\x2717 " + wide(fault)
                   : text_in(FFMPEG).empty() ? std::wstring(L"Please choose the folder with ffmpeg.exe.") : std::wstring(L"\x2717 There is no ffmpeg.exe in this folder."));
    fs::path root = out;  // the nearest folder that exists: the rest is made
    while (!root.empty() && !fs::is_directory(root, e) && root != root.parent_path()) root = root.parent_path();
    const auto space = fs::space(root, e);
    outGood = false;
    if (out.empty()) say(OUT_SAYS, L"Please choose a folder.");
    else if (!out.is_absolute() || e || !fs::is_directory(root, e)) say(OUT_SAYS, L"\x2717 This folder cannot be used.");
    else if (fs::exists(out / L"xray", e)) say(OUT_SAYS, L"\x2717 There is a folder \"xray\" here already. Choose another place, or move it away.");
    else {
        wchar_t free[32];
        swprintf(free, 32, L"%.0f GB", double(space.available) / double(1 << 30));
        outGood = space.available >= 5ull << 30;
        say(OUT_SAYS, outGood ? std::wstring(L"\x2713 5 GB of ") + free + L" free. Will be made: " + (out / L"xray").wstring() : std::wstring(L"\x2717 5 GB of free space are needed, there are only ") + free + L".");
    }
}

void allow() {
    const bool ee = IsDlgButtonChecked(window, HAS_EE) == BST_CHECKED, zrp = IsDlgButtonChecked(window, HAS_ZRP) == BST_CHECKED;
    for (const int id : {EE, EE_FIND}) EnableWindow(item(id), ee);
    for (const int id : {GAMEPLAY, ZRP_FROM, ZRP_FIND}) EnableWindow(item(id), zrp);
    check();
    EnableWindow(item(START), running || !result.empty() || (gameGood && eeGood && ffmpegGood && outGood));
    SetWindowTextW(item(START), running ? L"Stop" : result.empty() ? L"Convert" : L"Open folder");
}

// At once: Windows moves a bar slowly when it grows, but not when it shrinks
void bar(int id, double part) {
    const int to = int(part * 1000);
    SendMessageW(item(id), PBM_SETRANGE32, 0, 1001);
    SendMessageW(item(id), PBM_SETPOS, WPARAM(to + 1), 0);
    SendMessageW(item(id), PBM_SETPOS, WPARAM(to), 0);
    SendMessageW(item(id), PBM_SETRANGE32, 0, 1000);
}

void show(bool working) {
    for (const HWND w : questions) ShowWindow(w, working ? SW_HIDE : SW_SHOW);
    for (const HWND w : work) ShowWindow(w, working ? SW_SHOW : SW_HIDE);
}

// A row for each step that this conversion has
void rows() {
    for (int i = 0; i < int(kSteps) * 3; ++i)
        if (const HWND old = item(ROWS + i)) std::erase(work, old), DestroyWindow(old);
    page = &work;
    int y = 56;
    for (const Step s : steps) {
        const int id = ROWS + int(s) * 3;
        add(L"STATIC", wide(kStepInfo[size_t(s)].name).c_str(), SS_NOPREFIX, id, 40, y, 250, 20);
        SendMessageW(add(PROGRESS_CLASSW, L"", 0, id + 1, 294, y + 2, 140, 14), PBM_SETRANGE32, 0, 1000);
        add(L"STATIC", L"waiting", SS_NOPREFIX, id + 2, 444, y, 174, 20);
        parts[size_t(s)] = -1;
        y += 29;
    }
}

void step(const Told& told) {
    const int id = ROWS + int(told.step) * 3;
    if (!item(id)) return;
    double& part = parts[size_t(told.step)];
    if (part < 0) SendMessageW(item(id), WM_SETFONT, WPARAM(bold), TRUE);
    part = told.part;
    bar(id + 1, part);
    if (part >= 1) {
        SendMessageW(item(id), WM_SETFONT, WPARAM(font), TRUE);
        say(id + 2, L"\x2713 done");
    } else say(id + 2, std::to_wstring(int(part * 100)) + L"% done" + (told.detail.empty() ? L"" : L" (" + told.detail + L")"));
    double all = 0, ready = 0;
    const auto weight = [](Step s) { return kStepInfo[size_t(s)].weight * (s == Step::Films ? filmsWeight : 1); };
    size_t finished = 0;
    for (const Step s : steps) all += weight(s), ready += weight(s) * std::max(0., parts[size_t(s)]), finished += parts[size_t(s)] >= 1;
    bar(BAR, ready / all);
    say(SAYS, std::to_wstring(int(ready / all * 100)) + L"% done altogether, " + std::to_wstring(finished) + L" of " + std::to_wstring(steps.size()) + L" steps finished");
}

void start() {
    DataOptions o;
    o.game = text_in(GAME), o.out = text_in(OUT_TO);
    const bool ee = IsDlgButtonChecked(window, HAS_EE) == BST_CHECKED;
    if (ee) o.enhanced = text_in(EE);
    o.sharpFilms = ee && IsDlgButtonChecked(window, FILMS_EE) == BST_CHECKED;
    filmsWeight = o.sharpFilms ? 8 : 1;
    o.ffmpeg = text_in(FFMPEG);
    o.zrp = IsDlgButtonChecked(window, HAS_ZRP) != BST_CHECKED ? "off" : IsDlgButtonChecked(window, GAMEPLAY) == BST_CHECKED ? "gameplay" : "fixes";
    if (o.zrp != "off") o.zrpFrom = text_in(ZRP_FROM);
    o.mods = mods();
    check();
    if (!gameGood || !eeGood || !ffmpegGood || !outGood) return allow();
    steps = planned_steps(o);
    rows();
    SendMessageW(item(BAR), PBM_SETPOS, 0, 0);
    say(SAYS, L"Starting");
    say(TITLE, L"Converting the game with " + std::to_wstring(g_threads) + L" processor threads. Several steps run at the same time.");
    show(true);
    began = GetTickCount64();
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);  // the computer does not go to sleep meanwhile
    running = true;
    g_stop = false;
    allow();
    worker = std::thread([o] {
        auto* end = new End{};
        try {
            const DataResult made = make_data(o);
            end->text = made.folder.wstring(), end->note = wide(made.note);
            end->good = true;
        } catch (const Stopped&) {
            end->stopped = true;
        } catch (const std::exception& e) {
            end->text = wide(e.what());
        }
        PostMessageW(window, WM_END, 0, LPARAM(end));
    });
}

void finished(const End& end) {
    worker.join();
    running = false;
    SetThreadExecutionState(ES_CONTINUOUS);
    if (end.good) {
        result = end.text;
        bar(BAR, 1);
        const auto seconds = (GetTickCount64() - began) / 1000;
        say(TITLE, L"The game is ready, after " + (seconds < 60 ? std::to_wstring(seconds) + L" seconds." : std::to_wstring(seconds / 60) + L" min " + std::to_wstring(seconds % 60) + L" s."));
        say(SAYS, L"Now copy the folder \"xray\" to ux0:data/ on the PS Vita (with VitaShell).");
    } else show(false);
    allow();
    if (!end.note.empty()) MessageBoxW(window, (L"The game is ready, but:\n\n" + end.note).c_str(), L"X-Ray Vita converter", MB_ICONWARNING);
    if (!end.good && !end.stopped) MessageBoxW(window, end.text.c_str(), L"X-Ray Vita converter", MB_ICONERROR);
}

void build() {
    NONCLIENTMETRICSW m = {sizeof m};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, UINT(dpi));
    font = CreateFontIndirectW(&m.lfMessageFont);
    m.lfMessageFont.lfWeight = FW_BOLD;
    bold = CreateFontIndirectW(&m.lfMessageFont);
    const auto title = [](int y, const wchar_t* text) { SendMessageW(add(L"STATIC", text, 0, -1, 16, y, 590, 18), WM_SETFONT, WPARAM(bold), TRUE); };
    const auto row = [](int y, int edit, int find, const std::wstring& value) {
        add(L"EDIT", value.c_str(), WS_TABSTOP | ES_AUTOHSCROLL, edit, 16, y, 490, 24);
        add(L"BUTTON", L"Browse...", WS_TABSTOP, find, 514, y - 1, 92, 26);
    };
    const auto says = [](int y, int id) { add(L"STATIC", L"", SS_ENDELLIPSIS | SS_NOPREFIX, id, 16, y, 590, 18); };

    title(12, L"Directory of regular edition");
    add(L"STATIC", L"S.T.A.L.K.E.R.: Shadow of Chernobyl, the original of 2007", 0, -1, 200, 12, 406, 18);
    row(32, GAME, GAME_FIND, installed(L"1207660573", L"4500", L"gamedata.db0"));
    says(60, GAME_SAYS);

    title(92, L"Directory of Enhanced Edition");
    add(L"BUTTON", L"I have it: use its weapon wheel, button symbols and menu pictures", WS_TABSTOP | BS_AUTOCHECKBOX, HAS_EE, 200, 91, 406, 20);
    const std::wstring ee = installed(L"1542429427", L"2427410", L"resources");
    row(112, EE, EE_FIND, ee);
    CheckDlgButton(window, HAS_EE, BST_CHECKED);
    says(140, EE_SAYS);

    title(172, L"Movies");
    add(L"BUTTON", L"Original (512 x 288)", WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, FILMS_OLD, 200, 171, 150, 20);
    add(L"BUTTON", L"Enhanced Edition (960 x 544, sharper)", BS_AUTORADIOBUTTON, FILMS_EE, 356, 171, 250, 20);
    CheckRadioButton(window, FILMS_OLD, FILMS_EE, FILMS_OLD);

    title(204, L"Directory of FFmpeg");
    add(L"STATIC", L"The folder with ffmpeg.exe, which converts the movies (free, ffmpeg.org)", 0, -1, 200, 204, 406, 18);
    wchar_t known[1024] = {};  // beside this program, or where Windows finds programs
    if (!SearchPathW(nullptr, L"ffmpeg.exe", nullptr, 1024, known, nullptr)) *known = 0;
    row(224, FFMPEG, FFMPEG_FIND, *known ? fs::path(known).parent_path().wstring() : L"");
    says(252, FFMPEG_SAYS);

    title(296, L"Zone Reclamation Project (ZRP)");
    add(L"BUTTON", L"Add its bug fixes (by NatVac, bardak and many others)", WS_TABSTOP | BS_AUTOCHECKBOX, HAS_ZRP, 220, 295, 386, 20);
    add(L"BUTTON", L"Also add its gameplay changes: loot, tasks, camps that fill up more slowly", WS_TABSTOP | BS_AUTOCHECKBOX, GAMEPLAY, 16, 320, 590, 20);
    CheckDlgButton(window, HAS_ZRP, BST_CHECKED);
    CheckDlgButton(window, GAMEPLAY, BST_CHECKED);
    add(L"STATIC", L"Leave this empty to download it (14 MB, from metacognix.com), or choose a .7z file you have:", 0, -1, 16, 346, 590, 18);
    row(366, ZRP_FROM, ZRP_FIND, L"");

    title(406, L"Mods");
    add(L"STATIC", L"Folders with \"gamedata\" in them. A lower one counts over those above it, and over ZRP", SS_NOPREFIX, -1, 76, 406, 530, 18);
    SendMessageW(add(L"LISTBOX", L"", WS_TABSTOP | WS_BORDER | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, MODS, 16, 426, 490, 82), LB_SETHORIZONTALEXTENT, WPARAM(MulDiv(900, dpi, 96)), 0);
    add(L"BUTTON", L"Add...", WS_TABSTOP, MOD_ADD, 514, 425, 92, 26);
    add(L"BUTTON", L"Move up", WS_TABSTOP, MOD_UP, 514, 454, 92, 26);
    add(L"BUTTON", L"Remove", WS_TABSTOP, MOD_REMOVE, 514, 483, 92, 26);
    set_mods({}, -1);

    title(520, L"Where to place the output folder");
    wchar_t here[MAX_PATH];
    GetModuleFileNameW(nullptr, here, MAX_PATH);
    row(540, OUT_TO, OUT_FIND, fs::path(here).parent_path().wstring());
    says(568, OUT_SAYS);

    page = &work;
    add(L"STATIC", L"", SS_NOPREFIX, TITLE, 16, 16, 590, 20);
    SendMessageW(item(TITLE), WM_SETFONT, WPARAM(bold), TRUE);
    add(PROGRESS_CLASSW, L"", 0, BAR, 16, 584, 490, 16);
    SendMessageW(item(BAR), PBM_SETRANGE32, 0, 1000);
    add(L"STATIC", L"", SS_NOPREFIX | SS_ENDELLIPSIS, SAYS, 16, 608, 490, 20);
    page = nullptr;  // on both pages
    add(L"BUTTON", L"Convert", WS_TABSTOP | BS_DEFPUSHBUTTON, START, 514, 602, 92, 28);
    show(false);
    allow();
}

LRESULT CALLBACK handle(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_CREATE:
            window = w;
            build();
            return 0;
        case WM_COMMAND:
            switch (LOWORD(a)) {
                case GAME_FIND: browse(GAME, false, L"Directory of regular edition (2007)"); break;
                case EE_FIND: browse(EE, false, L"Directory of Enhanced Edition"); break;
                case FFMPEG_FIND: browse(FFMPEG, false, L"Directory of FFmpeg (the folder with ffmpeg.exe)"); break;
                case ZRP_FIND: browse(ZRP_FROM, true, L"ZRP 1.09 R4, a .7z file"); break;
                case OUT_FIND: browse(OUT_TO, false, L"Where to place the output folder"); break;
                case GAME: case EE: case FFMPEG: case OUT_TO:
                    if (HIWORD(a) == EN_CHANGE && item(START)) allow();
                    break;
                case MOD_ADD: case MOD_REMOVE: case MOD_UP: change_mods(LOWORD(a)); break;
                case MODS:
                    if (HIWORD(a) == LBN_SELCHANGE) set_mods(mods(), int(SendMessageW(item(MODS), LB_GETCURSEL, 0, 0)));
                    break;
                case HAS_EE: case HAS_ZRP: allow(); break;
                case START:
                    if (running) g_stop = true, say(SAYS, L"Stopping...");
                    else if (!result.empty()) ShellExecuteW(window, L"open", fs::path(result).parent_path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    else start();
            }
            return 0;
        case WM_STEP: {
            const std::unique_ptr<Told> told(reinterpret_cast<Told*>(b));
            if (running && !g_stop) step(*told);
            return 0;
        }
        case WM_END: {
            const std::unique_ptr<End> e(reinterpret_cast<End*>(b));
            finished(*e);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
            SetBkMode(HDC(a), TRANSPARENT);
            if (const int id = GetDlgCtrlID(HWND(b)); id == GAME_SAYS || id == EE_SAYS || id == FFMPEG_SAYS || id == OUT_SAYS || id >= ROWS) {
                wchar_t first[2] = {};
                GetWindowTextW(HWND(b), first, 2);
                if (*first == L'\x2713') SetTextColor(HDC(a), kGood);
                if (*first == L'\x2717') SetTextColor(HDC(a), kBad);
            }
            return LRESULT(GetSysColorBrush(COLOR_BTNFACE));
        case WM_CLOSE:
            if (running) {
                g_stop = true;
                say(SAYS, L"Stopping... Close the window again after that.");
                return 0;
            }
            break;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(w, message, a, b);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE self, HINSTANCE, PWSTR, int show) {
    (void)CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const INITCOMMONCONTROLSEX controls = {sizeof controls, ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    g_threads = std::max(1u, unsigned(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)));
    dpi = int(GetDpiForSystem());
    g_progress = [](Step step, double part, const std::string& detail) { PostMessageW(window, WM_STEP, 0, LPARAM(new Told{step, part, wide(detail)})); };
    WNDCLASSW kind = {};
    kind.lpfnWndProc = handle, kind.hInstance = self, kind.lpszClassName = L"xray_converter";
    kind.hCursor = LoadCursorW(nullptr, IDC_ARROW), kind.hbrBackground = GetSysColorBrush(COLOR_BTNFACE), kind.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    RegisterClassW(&kind);
    RECT size = {0, 0, MulDiv(622, dpi, 96), MulDiv(644, dpi, 96)};
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRectExForDpi(&size, style, FALSE, 0, UINT(dpi));
    const HWND w = CreateWindowExW(0, kind.lpszClassName, L"X-Ray Vita converter", style, CW_USEDEFAULT, CW_USEDEFAULT, size.right - size.left, size.bottom - size.top, nullptr, nullptr, self, nullptr);
    if (!w) return 1;
    ShowWindow(w, show);
    for (MSG m; GetMessageW(&m, nullptr, 0, 0) > 0;)
        if (!IsDialogMessageW(w, &m)) TranslateMessage(&m), DispatchMessageW(&m);
    CoUninitialize();
    return 0;
}
