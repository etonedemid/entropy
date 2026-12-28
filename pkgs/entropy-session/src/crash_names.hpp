// Author: etonedemid
// What to call a program that crashed or was closed for want of memory, and which ones nobody needs to hear of. All of it comes out of the
// journal, where a program may have written what it likes.
#pragma once
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <algorithm>

namespace entropy::session {

// As the scripts got it: a field with bytes nobody can print does not count, and tabs and line ends are left out.
inline std::string clean(std::string_view value) {
    if (!json_read::valid_utf8(value)) return {};
    std::string out;
    for (char c : value) {
        if (c == '\t' || c == '\n') continue;
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) return {};
        out += c;
    }
    return out;
}

// One name, never a path: it becomes the name of a file. "unknown" where there is none.
inline std::string program_name(std::string_view exe, std::string_view comm) {
    std::string_view name = exe.starts_with('/') ? exe : comm;
    name = name.substr(name.rfind('/') + 1);
    return std::string(name.empty() || name == "-" || name == "." || name == ".." ? "unknown" : name);
}

// /x/CMakeFiles/CMakeScratch/TryCompile-ab/cmTC_1a2b3 or /x/CMakeFiles/CMakeTmp/cmTC_1a2b3, with at most one folder before the last name:
// CMake tries things out and goes on when they fail.
inline bool cmake_probe(std::string_view exe) {
    std::size_t last = exe.rfind('/');
    if (last == std::string_view::npos || !exe.starts_with('/')) return false;
    std::string_view name = exe.substr(last + 1), folders = exe.substr(0, last);
    if (!name.starts_with("cmTC_") || name.size() != 10 || !std::ranges::all_of(name.substr(5), [](char c) { return hex_digit(c) >= 0; })) return false;
    auto probes = [](std::string_view at) {
        if (at.ends_with("/CMakeFiles/CMakeTmp")) return true;
        std::size_t slash = at.rfind('/');
        return slash != std::string_view::npos && at.substr(slash + 1).size() > 11 && at.substr(slash + 1).starts_with("TryCompile-") && at.substr(0, slash).ends_with("/CMakeFiles/CMakeScratch");
    };
    return probes(folders) || probes(folders.substr(0, folders.rfind('/')));
}

// Inside a folder that is there for a while only. What an AppImage unpacks itself into is not one: that is a program of the owner's.
inline bool for_a_while(std::string_view path) {
    if (path.starts_with("/tmp/.mount_")) return false;
    if (path == "/tmp" || path.starts_with("/tmp/") || path.starts_with("/var/tmp/")) return true;
    if (path.starts_with("/run/user/")) return path.substr(10).contains('/');
    return path.contains("/build/vm/");
}
// Coding agents mark all they run; their tests crash things on purpose. The owner has nothing to look at there.
inline bool agents_test(std::string_view surroundings, std::string_view exe, std::string_view cwd, std::string_view root) {
    for (std::string_view line : lines(surroundings)) if (line.starts_with("CLAUDECODE=") || line.starts_with("CLAUDE_AGENT_SDK_VERSION=")) return true;
    return for_a_while(exe) || for_a_while(cwd) || for_a_while(root);
}

// app-Hyprland-google\x2dchrome\x2dstable-5ab4d154.scope is google-chrome-stable. "" where it is no program's unit.
inline std::string unit_program(std::string_view unit) {
    if (!unit.starts_with("app-") || !(unit.ends_with(".scope") || unit.ends_with(".service"))) return {};
    unit = unit.substr(0, unit.rfind('.'));
    std::string path;
    for (std::size_t i = 0; i < unit.size(); ++i) {
        if (unit[i] == '-') path += '/';
        else if (unit[i] != '\\') path += unit[i];
        else {
            int high = i + 3 < unit.size() && unit[i + 1] == 'x' ? hex_digit(unit[i + 2]) : -1, low = high >= 0 ? hex_digit(unit[i + 3]) : -1;
            if (low < 0) return {};
            path += static_cast<char>(high * 16 + low);
            i += 3;
        }
    }
    // A number at the end is a process, or uwsm's.
    std::string_view rest = path;
    std::string_view last = rest.substr(rest.rfind('/') + 1);
    bool hex = last.size() == 8 && std::ranges::all_of(last, [](char c) { return hex_digit(c) >= 0; }), plain = !last.empty() && std::ranges::all_of(last, is_digit);
    if (rest.contains('/') && (hex || plain)) rest = rest.substr(0, rest.rfind('/'));
    rest = rest.substr(rest.rfind('/') + 1);
    return std::string(rest.substr(0, rest.find('@')));
}

// Name= of the entry itself, not of one of its actions.
inline std::string desktop_name(std::string_view file) {
    bool inside = false;
    for (std::string_view line : lines(file)) {
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.starts_with('[')) inside = line == "[Desktop Entry]";
        if (inside && line.starts_with("Name=")) return std::string(line.substr(5));
    }
    return {};
}

}
