// Mods that come as a gamedata folder. Their files go into an archive of their own, gamedata.dbx, which the game reads after all others: they replace the game's
// files, ZRP's and the Enhanced Edition's pictures. Without that archive the game is as it was before (only textures.bin then holds a few larger textures for nothing).
#include <algorithm>

#include "common.h"

namespace {

const char* const kFolders[] = {"ai", "anims", "config", "levels", "meshes", "scripts", "sounds", "spawns", "textures"};

std::string name_of(const fs::path& p) {
    const auto s = p.generic_u8string();
    return lower(std::string(s.begin(), s.end()));
}

// A folder's entry, whatever its letters' case is: that matters on Linux
fs::path inside(const fs::path& folder, const std::string& name) {
    std::error_code e;
    for (const auto& x : fs::directory_iterator(folder, e))
        if (name_of(x.path().filename()) == name) return x.path();
    return {};
}

bool is_gamedata(const fs::path& folder) {
    return std::any_of(std::begin(kFolders), std::end(kFolders), [&](const char* f) {
        const fs::path p = inside(folder, f);
        return !p.empty() && fs::is_directory(p);
    });
}

bool used(const std::string& n) {
    const size_t slash = n.find('\\');
    if (slash == n.npos) return n.ends_with(".xr") || n == "game.graph";
    if (std::none_of(std::begin(kFolders), std::end(kFolders), [&](const char* f) { return n.compare(0, slash, f) == 0; })) return false;
    if (n.find("\\.") != n.npos) return false;  // .svn, .git
    // As with the game's own files (world.cpp): what the other renderers use, and films, which would have to be converted
    for (const char* end : {".ogm", ".avi", ".bak", ".rar", ".zip", ".7z", ".psd", "thumbs.db", "level.geomx", "level.cform_tree"})
        if (n.ends_with(end)) return false;
    if (n.starts_with("textures\\")) return !(n.ends_with(".thm") && !n.starts_with("textures\\ui\\")) && n.find("_bump") == n.npos;
    return true;
}

}  // namespace

fs::path mod_root(const fs::path& named) {
    std::error_code e;
    if (named.empty() || !fs::is_directory(named, e)) throw std::runtime_error("the mod's folder is not there: " + named.string());
    fs::path root = inside(named, "gamedata");
    if (root.empty() || !fs::is_directory(root, e)) root = named;
    if (!inside(root, "configs").empty() && inside(root, "config").empty())
        throw std::runtime_error("this mod is for Clear Sky or Call of Pripyat, not for Shadow of Chernobyl: " + named.string());
    if (!is_gamedata(root)) throw std::runtime_error("there is no mod in " + named.string() + ".\n\nChoose the folder that has \"gamedata\" in it, or the gamedata folder itself.");
    return root;
}

ModFiles find_mods(const std::vector<fs::path>& folders) {
    ModFiles out;
    for (const fs::path& folder : folders) {
        const fs::path root = mod_root(folder);
        for (const auto& e : fs::recursive_directory_iterator(root)) {
            if (!e.is_regular_file()) continue;
            const std::string name = name_of(e.path().lexically_relative(root));
            if (!used(name)) {
                ++out.leftOut;
                continue;
            }
            // The archives count the letters of a name in 16 bits, and the game has room for 260 with its own folder
            if (name.size() > 200) throw std::runtime_error("a mod's file has too long a name: " + name);
            if (e.file_size() > 0x7f000000) throw std::runtime_error("a mod's file is too large: " + name);
            out.files[name] = e.path();
        }
    }
    for (const auto& [name, path] : out.files) out.size += fs::file_size(path);
    return out;
}
