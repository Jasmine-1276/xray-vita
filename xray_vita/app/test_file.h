// ux0:data/xray_game/test.txt: a test that plays by itself, for GameOS, where no computer can reach the console (scripts/gameos.sh).
// The game deletes the file as it reads it, so it is played once. Outside GameOS it is only deleted, unless a line says "anywhere".
//   anywhere
//   start COMMAND LINE      in place of the usual one
//   SECONDS COMMAND         that long after the start; +SECONDS: after the level's first frame. The commands are those of now.txt and "exit"
#pragma once
#include <stdlib.h>
#include <string>
#include <vector>
struct xr_test_line { double at; bool in_level; std::string command; };
struct xr_test_file { bool anywhere = false; std::string start; std::vector<xr_test_line> lines; };
// false: the line means nothing
inline bool xr_test_parse(std::string text, xr_test_file& out) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) text.pop_back();
    if (text.empty() || text[0] == '#') return true;
    if (text == "anywhere") return out.anywhere = true;
    if (!text.compare(0, 6, "start ")) return out.start = text.substr(6), true;
    const bool in_level = text[0] == '+';
    const char* from = text.c_str() + in_level;
    char* end;
    const double at = strtod(from, &end);
    if (end == from || *end != ' ' || !end[1] || !(at >= 0)) return false;
    out.lines.push_back({at, in_level, end + 1});
    return true;
}
