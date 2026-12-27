// The Zone Reclamation Project 1.09 R4 (bardak, NatVac and many others) as an archive for the console. It loads after
// the game's own archives, so that its files replace theirs. Every rule below has to find its line in ZRP's files.
#include <algorithm>
#include <fstream>
#include <initializer_list>

#include "common.h"

namespace {

using Names = std::initializer_list<const char*>;
const char* const kVersion = "mod_version_str = \"ZRP 1.09 R4\"";  // in _z.script
constexpr bool kAlways = true, kFixes = false;  // for both choices, or only for the bug fixes alone

// Files left out, by how their names start
struct Rule {
    const char* start;
    bool always;
};
constexpr Rule kLeftOut[] = {
    // Tools, notes, shaders of the original renderers and other levels
    {"docs\\", kAlways}, {"modcfg\\", kAlways}, {"optional\\", kAlways}, {"modifier.exe", kAlways},
    {"shaders", kAlways}, {"levels\\", kAlways}, {"config\\mp\\", kAlways}, {"config\\prefetch\\", kAlways},
    {"config\\game_levels.ltx", kAlways}, {"config\\game_maps_single.ltx", kAlways},
    {"sounds\\characters_voice\\scenario\\aes\\", kAlways}, {"sounds\\characters_voice\\scenario\\pri\\", kAlways},
    {"sounds\\characters_voice\\scenario\\yantar\\", kAlways},
    {"meshes\\grenadier\\", kAlways}, {"meshes\\medic\\", kAlways},  // only for its optional parts
    // Graphics settings, no head bobbing, smaller cells in the bags
    {"config\\rspec_", kAlways}, {"config\\misc\\effectors.ltx", kAlways}, {"config\\misc\\postprocess.ltx", kAlways},
    {"config\\misc\\smart_terrain_presets.ltx", kAlways},  // the same without comments
    {"config\\ui\\trade.xml", kAlways}, {"config\\ui\\carbody_new.xml", kAlways},
    // Loot, fire, how strong some mutants are, how long bodies stay
    {"config\\misc\\death_items_count.ltx", kFixes}, {"config\\misc\\death_items_by_levels.ltx", kFixes},
    {"config\\misc\\ph_box_items_", kFixes}, {"config\\models\\objects\\box_", kFixes},
    {"config\\creatures\\immunities.ltx", kFixes}, {"config\\creatures\\monsters.ltx", kFixes},
    {"config\\creatures\\stalkers.ltx", kFixes}, {"config\\creatures\\m_cat.ltx", kFixes},
    {"config\\creatures\\m_chimera.ltx", kFixes}, {"config\\creatures\\m_burer.ltx", kFixes},
    {"config\\creatures\\m_fracture.ltx", kFixes},
};
// The rest of its textures are maps and pictures that the port has no memory for
const Names kTextures = {"act\\act_stalker_no_hood_head1.dds", "ui\\ui_icon_equipment.dds", "ui\\ui_inventory.dds",
                         "ui\\ui_inventory2.dds", "ui\\ui_icons_npc_psz-7.dds", "wpn\\wpn_mp6.dds"};

// ZRP's own switches, set as in the original game
struct Switch {
    const char *script, *name, *value;
    bool always;
};
constexpr Switch kSwitches[] = {
    // These lead to other levels, need a keyboard, or are about saves and menus
    {"ui_main_menu", "quit_without_asking", "false", kAlways}, {"ui_main_menu", "use_quit_hotkey", "true", kAlways},
    {"ui_main_menu", "allow_level_jump", "false", kAlways}, {"ui_main_menu", "allow_TZIO", "false", kAlways},
    {"zlc", "add_extra_level_changers", "false", kAlways}, {"xr_effects", "freeplay_at_end", "false", kAlways},
    {"_custom_ext_zrp_mm", "disable_stranger_spawn", "true", kAlways},
    {"_z", "disable_agroprom_cutscene", "false", kAlways}, {"_z", "disable_rostok_cutscene", "false", kAlways},
    {"_z", "zrp_debug_enabled", "false", kAlways}, {"_z", "use_antirad_hotkey", "false", kAlways},
    {"bind_stalker", "level_autosaves", "false", kAlways}, {"bind_stalker", "rename_autosave", "false", kAlways},
    {"bind_stalker", "keep_first_level_access", "false", kAlways},
    {"bind_stalker", "keep_progress_level_access", "false", kAlways},
    {"death_manager", "use_corpse_eat_crash_workaround", "false", kAlways},  // mended in the engine (Inventory.cpp)
    // Gameplay
    {"task_manager", "quest_time_factor", "1", kFixes}, {"task_manager", "autoquest_time_factor", "1", kFixes},
    {"task_manager", "show_quest_rewards", "false", kFixes}, {"task_manager", "allow_task_rejection", "false", kFixes},
    {"_z", "sanb_enabled", "false", kFixes}, {"_z", "notify_on_stash_empty", "false", kFixes},
    {"news_manager", "vanilla_notifications", "true", kFixes}, {"bind_stalker", "nv_show_time", "false", kFixes},
    {"sr_light", "ai_smart_lights", "false", kFixes},
    // Hours until a camp fills up again: always one in the original
    {"se_respawn", "often_min", "1", kFixes}, {"se_respawn", "often_max", "1", kFixes},
    {"se_respawn", "medium_min", "1", kFixes}, {"se_respawn", "medium_max", "1", kFixes},
    {"se_respawn", "seldom_min", "1", kFixes}, {"se_respawn", "seldom_max", "1", kFixes},
};

// Other changes to scripts, each a piece of text that is there once
struct Edit {
    const char *script, *from, *to;
    bool gameplay;  // for gameplay, or for the fixes alone
};
constexpr Edit kEdits[] = {
    // What fills a camp's box goes through the player's hands, but only the last thing was remembered and moved on. The others stayed: a new game began
    // with food, cartridges and sometimes a pistol. What has not reached the player yet is moved on with a later try. And the knife comes with the pistol, from Wolf or the trader: once, not again by the trader's second line
    {"se_respawn", "respawn_loss_workaround_queue[self.parent] = item_id",
     "local waiting=respawn_loss_workaround_queue[self.parent] or {} waiting[#waiting+1]=obj.id respawn_loss_workaround_queue[self.parent]=waiting", true},
    {"se_respawn", "for k,v in pairs(respawn_loss_workaround_queue) do", "local later,more={},false for k,v in pairs(respawn_loss_workaround_queue) do", true},
    {"se_respawn", "dbglog(\"Camp inventory box item left in player inventory\")", "later[k]=later[k] or {} later[k][#later[k]+1]=vv more=true", true},
    {"se_respawn", "\trespawn_loss_workaround_queue = {}",
     "\tloss_tries=more and (loss_tries or 0)+1 or 0 if loss_tries>20 then later,more={},false end respawn_loss_workaround_queue = later", true},
    {"se_respawn", "\tneed_respawn_workaround = false", "\tneed_respawn_workaround=more if more then bind_stalker.nv_need_update=true end", true},
    {"escape_dialog", "dialogs.relocate_item_section(trader, \"wpn_knife\", \"in\")",
     "if not db.actor:object(\"wpn_knife\") then dialogs.relocate_item_section(trader, \"wpn_knife\", \"in\") end", true},
    {"escape_dialog", "dialogs.relocate_item_section(first_speaker, \"wpn_knife\", \"in\")", "", true},
    {"se_respawn", "respawn_loss_workaround_queue[self.parent] = item_id",
     "local waiting=respawn_loss_workaround_queue[self.parent] or {} waiting[#waiting+1]=obj.id respawn_loss_workaround_queue[self.parent]=waiting", false},
    {"se_respawn", "for k,v in pairs(respawn_loss_workaround_queue) do", "local later,more={},false for k,v in pairs(respawn_loss_workaround_queue) do", false},
    {"se_respawn", "dbglog(\"Camp inventory box item left in player inventory\")", "later[k]=later[k] or {} later[k][#later[k]+1]=vv more=true", false},
    {"se_respawn", "\trespawn_loss_workaround_queue = {}",
     "\tloss_tries=more and (loss_tries or 0)+1 or 0 if loss_tries>20 then later,more={},false end respawn_loss_workaround_queue = later", false},
    {"se_respawn", "\tneed_respawn_workaround = false", "\tneed_respawn_workaround=more if more then bind_stalker.nv_need_update=true end", false},
    {"escape_dialog", "dialogs.relocate_item_section(trader, \"wpn_knife\", \"in\")",
     "if not db.actor:object(\"wpn_knife\") then dialogs.relocate_item_section(trader, \"wpn_knife\", \"in\") end", false},
    {"escape_dialog", "dialogs.relocate_item_section(first_speaker, \"wpn_knife\", \"in\")", "", false},
    // A stash's message does not name its level
    {"news_manager", "game.translate_string(secret_level[", "-- game.translate_string(secret_level[", false},
    // The nearest anomaly, for each person twice a second: half of all the time in scripts. The same with plain numbers
    // for a vector and three calls into the engine for each anomaly on the map, and without roots for those too far away.
    {"anomaly_evader", "for id,o in pairs(anom_list) do",
     "local px,py,pz,dx,dz=posn.x,posn.y,posn.z,dir.x,dir.z for id,o in pairs(anom_list) do", true},
    {"anomaly_evader", "o.pos=obj:position()", "o.pos=obj:position() o.x,o.y,o.z=o.pos.x,o.pos.y,o.pos.z", true},
    {"anomaly_evader", "local anom_dir=vector():set(o.pos):sub(posn)",
     "local ax,ay,az,reach=o.x-px,o.y-py,o.z-pz,mindist+o.radius local far=ax*ax+ay*ay+az*az", true},
    {"anomaly_evader",
     "local scalarmul=(anom_dir.x*dir.x+anom_dir.z*dir.z)/math_sqrt(anom_dir.x*anom_dir.x+anom_dir.z*anom_dir.z)", "", true},
    {"anomaly_evader", "if scalarmul>-0.4 then",
     "if reach>0 and far<reach*reach and (ax*dx+az*dz)/math_sqrt(ax*ax+az*az)>-0.4 then", true},
    {"anomaly_evader", "local dist=posn:distance_to(o.pos)-o.radius", "local dist=math_sqrt(far)-o.radius", true},
};

bool any(const std::string& s, Names names) {
    return std::any_of(names.begin(), names.end(), [&](const char* n) { return s == n; });
}

// Settings that keep the original's value when only the bug fixes are wanted
bool original_value(const std::string& name, const std::string& section, const std::string& key) {
    if (name.starts_with("config\\misc\\trade_")) return true;
    if (name == "config\\misc\\items.ltx")
        return key == "inv_weight" &&
               any(section, {"bread", "bread_a", "kolbasa", "kolbasa_a", "conserva", "conserva_a"});
    if (name == "config\\misc\\death_items_by_communities.ltx")
        return key.starts_with("af_") && any(section, {"military", "zombied", "monolith"});
    if (name == "config\\creatures\\m_stalker.ltx") return section == "stalker" && key == "use_single_item_rule";
    return name == "config\\creatures\\m_pseudodog.ltx" && key == "run_jamp_1";
}

std::string trim(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == s.npos ? "" : s.substr(a, b - a + 1);
}

// Calls fn(section, key, value, where the value starts) for each setting. fn may change the text from there on.
template <class Text, class Fn>
void each_setting(Text& text, Fn fn) {
    std::string section;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        const std::string line = text.substr(at, std::min(text.find(';', at), end) - at);
        const size_t equal = line.find('='), first = line.find_first_not_of(" \t"), close = line.find(']');
        if (first != line.npos && line[first] == '[' && close != line.npos) {
            section = lower(trim(line.substr(first + 1, close - first - 1)));
        } else if (equal != line.npos && !section.empty()) {
            const std::string value = trim(line.substr(equal + 1));
            const size_t start = line.find_first_not_of(" \t", equal + 1);
            fn(section, lower(trim(line.substr(0, equal))), value, at + (start == line.npos ? line.size() : start));
        }
        at = std::min(text.find('\n', at), text.size()) + 1;
    }
}

size_t restore_values(const std::string& name, std::string& text, const std::string& original) {
    std::map<std::pair<std::string, std::string>, std::string> old;
    each_setting(original, [&](const std::string& s, const std::string& k, const std::string& v, size_t) { old[{s, k}] = v; });
    size_t count = 0;
    each_setting(text, [&](const std::string& s, const std::string& k, const std::string& v, size_t at) {
        const auto it = old.find({s, k});
        if (it == old.end() || it->second == v || !original_value(name, s, k)) return;
        text.replace(at, v.size(), it->second);
        ++count;
    });
    return count;
}

// Changes "name = value" or "local name = value" at the start of a line
void set_switch(std::string& text, const Switch& s) {
    size_t found = 0;
    for (size_t at = 0; at < text.size(); at = std::min(text.find('\n', at), text.size()) + 1) {
        size_t p = at;
        auto spaces = [&] { while (p < text.size() && (text[p] == ' ' || text[p] == '\t')) ++p; };
        if (!text.compare(p, 5, "local")) p += 5, spaces();
        const std::string name = s.name;
        if (text.compare(p, name.size(), name)) continue;
        p += name.size();
        spaces();
        if (p >= text.size() || text[p] != '=') continue;
        ++p;
        spaces();
        size_t end = p;
        while (end < text.size() && (std::isalnum(u8(text[end])) || text[end] == '_' || text[end] == '.')) ++end;
        if (end == p) continue;
        text.replace(p, end - p, s.value);
        ++found;
    }
    if (found != 1)
        throw std::runtime_error("ZRP: " + std::string(s.script) + ".script has " + s.name + " " + std::to_string(found) + " times");
}

// World textures of more than 256 texels lose their largest levels, like the game's own
void shrink(Bytes& dds) {
    if (dds.size() < 128 || get<u32>(dds, 0) != 0x20534444) return;
    u32 head[32];
    std::memcpy(head, dds.data(), 128);
    u32 &h = head[3], &w = head[4], &mips = head[7];
    const u32 block = head[21] == 0x31545844 /* DXT1 */ ? 8 : 16;
    if (!(head[20] & 4) || head[28]) return;  // not compressed, or a cube map
    size_t skip = 0;
    auto size = [&] { return ((w + 3) / 4) * ((h + 3) / 4) * block; };
    while (mips > 1 && std::max(w, h) > 256) {
        skip += size();
        w = std::max(w / 2, 1u), h = std::max(h / 2, 1u), --mips;
    }
    if (128 + skip >= dds.size()) throw std::runtime_error("ZRP: a texture is cut short");
    head[5] = size();
    std::memcpy(dds.data(), head, 128);
    dds.erase(dds.begin() + 128, dds.begin() + 128 + skip);
}

std::string text_of(View b) { return std::string(b.begin(), b.end()); }

}  // namespace

bool has_zrp(const fs::path& from) {
    fs::path root = from;
    if (fs::is_directory(root / "gamedata")) root /= "gamedata";
    const fs::path about = root / "scripts" / "_z.script";
    return fs::exists(about) && text_of(read_file(about)).find(kVersion) != std::string::npos;
}

Bytes make_archive(const std::vector<std::pair<std::string, Bytes>>& items) {
    // Chunk 0: the files, uncompressed. Chunk 1: their table, as in the released game (CLocatorAPI::ProcessArchive)
    Bytes table;
    Bytes out;
    put(out, u32(0));
    put(out, u32(0));
    for (const auto& [name, data] : items) {
        put(table, u16(name.size() + 16));
        put(table, u32(data.size()));
        put(table, u32(data.size()));
        put(table, crc32(data));
        table.insert(table.end(), name.begin(), name.end());
        put(table, u32(out.size()));
        out.insert(out.end(), data.begin(), data.end());
        out.resize((out.size() + 15) / 16 * 16);
    }
    const u32 size = u32(out.size() - 8);
    std::memcpy(&out[4], &size, 4);
    put_chunk(out, 1, table);
    return out;
}

ZrpResult convert_zrp(const GameFiles& original, const fs::path& from, bool gameplay) {
    fs::path root = from;
    if (fs::is_directory(root / "gamedata")) root /= "gamedata";
    const fs::path about = root / "scripts" / "_z.script";
    if (!fs::exists(about))
        throw std::runtime_error("ZRP is not in " + from.string() + ". Name its folder with --zrp-from.");
    if (text_of(read_file(about)).find(kVersion) == std::string::npos)
        throw std::runtime_error("the ZRP in " + root.string() + " is not 1.09 R4, which the rules here were made for");

    ZrpResult result{};
    std::map<std::string, fs::path> files;
    for (const auto& e : fs::recursive_directory_iterator(root)) {
        if (!e.is_regular_file()) continue;
        const std::string name = lower(fs::relative(e.path(), root).string());
        const bool out = name.find("\\optional\\") != name.npos ||
                         std::any_of(std::begin(kLeftOut), std::end(kLeftOut), [&](const Rule& r) {
                             return (r.always || !gameplay) && name.starts_with(r.start);
                         }) ||
                         (name.starts_with("textures\\") && !any(name.substr(9), kTextures) &&
                          !(name.starts_with("textures\\wpn\\wpn_crosshair") && name.ends_with(".dds")));
        if (out) ++result.leftOut;
        else files[name] = e.path();
    }
    // The original's tasks and rewards, mended
    if (!gameplay) files["config\\misc\\task_manager.ltx"] = root / "config" / "misc" / "optional" / "task_manager.ltx.vanilla";

    std::vector<std::pair<std::string, Bytes>> items;
    for (const auto& [name, path] : files) items.push_back({name, {}});
    std::atomic<size_t> values{0}, switches{0};
    for (const Switch& s : kSwitches)
        if (!files.contains("scripts\\" + lower(s.script) + ".script"))
            throw std::runtime_error("ZRP: " + std::string(s.script) + ".script is missing");
    parallel_for(items.size(), [&](size_t i) {
        auto& [name, data] = items[i];
        data = read_file(files.at(name));
        if (name.starts_with("scripts\\")) {
            std::string text = text_of(data);
            for (const Switch& s : kSwitches)
                if ((s.always || !gameplay) && name == "scripts\\" + lower(s.script) + ".script") set_switch(text, s), ++switches;
            for (const Edit& e : kEdits) {
                if (e.gameplay != gameplay || name != "scripts\\" + std::string(e.script) + ".script") continue;
                const size_t at = text.find(e.from);
                if (at == text.npos || text.find(e.from, at + 1) != text.npos)
                    throw std::runtime_error("ZRP: " + name + " is not as expected: " + e.from);
                text.replace(at, std::strlen(e.from), e.to);
            }
            data.assign(text.begin(), text.end());
        } else if (!gameplay && name.ends_with(".ltx") && original.has(name)) {
            std::string text = text_of(data);
            values += restore_values(name, text, text_of(original.read(name)));
            data.assign(text.begin(), text.end());
        } else if (name.starts_with("textures\\act\\") || name == "textures\\wpn\\wpn_mp6.dds") shrink(data);
    });
    result.files = items.size(), result.values = values, result.switches = switches;

    result.archive = make_archive(items);
    result.readme = read_file(root / "docs" / "ReadMe.txt");
    return result;
}
