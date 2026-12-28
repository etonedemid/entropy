// Author: etonedemid
// entropy-menu-file: the files below some folders, newest first, in the text menu.
#include "picks.hpp"
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fnmatch.h>
#include <sys/mman.h>

namespace picks {
namespace {

struct Found {
    std::int64_t seconds, nanoseconds;
    std::string path;
};

// What `read -a` makes of the first line: empty fields go away between blanks, and only the last one between colons.
List fields(std::string_view text, bool colons) {
    text = entropy::first_line(text);
    const std::string_view between = colons ? ":" : " \t";
    List out;
    for (std::size_t from = 0; from < text.size();) {
        const std::size_t to = std::min(text.find_first_of(between, from), text.size());
        if (colons || to > from) out.emplace_back(text.substr(from, to - from));
        from = to + 1;
    }
    return out;
}

// find: hidden folders are not entered and hidden files not listed, links are not followed.
bool walk(const std::string &start, const List &patterns, std::vector<Found> &found) {
    bool whole = true;
    std::vector<std::string> left{start};
    while (!left.empty() && found.size() < 200'000) {
        const std::string path = std::move(left.back());
        left.pop_back();
        std::string_view name = path;
        while (name.size() > 1 && name.ends_with('/')) name.remove_suffix(1);
        name = entropy::base_name(name);
        const bool hidden = name.starts_with('.') && name != ".";
        const auto is = entropy::status(path, false);
        if (!is) { whole = false; continue; }
        if (S_ISDIR(is->st_mode)) {
            if (hidden) continue;
            std::error_code error;
            std::filesystem::directory_iterator at(path, error);
            for (; !error && at != std::filesystem::directory_iterator(); at.increment(error))
                left.push_back(path + (path.ends_with('/') ? "" : "/") + at->path().filename().string());
            if (error) whole = false;
        } else if (S_ISREG(is->st_mode) && !hidden) {
            const std::string file(name);
            if (std::ranges::any_of(patterns, [&](const std::string &p) { return !::fnmatch(p.c_str(), file.c_str(), FNM_CASEFOLD); }))
                found.push_back({is->st_mtim.tv_sec, is->st_mtim.tv_nsec, path});
        }
    }
    return whole;
}

}

int menu_file(Words words) {
    constexpr std::string_view usage = "Usage: entropy-menu-file <label> <paths> <formats> [menu args...]";
    if (words.size() < 3) { note(usage); return 1; }
    const List paths = fields(words[1], true), formats = fields(words[2], false);
    if (paths.empty() || formats.empty()) { note(usage); return 1; }
    for (const auto &path : paths)
        if (!entropy::exists(path)) { note("Path not found: " + path); return 1; }
    List patterns;
    for (const auto &format : formats) patterns.push_back("*." + format.substr(format.starts_with('.')));
    std::vector<Found> found;
    bool whole = true;
    for (const auto &path : paths) whole = walk(path, patterns, found) && whole;
    // sort -rn: the time, and among equals the line backwards in the language's order.
    std::ranges::sort(found, [](const Found &a, const Found &b) {
        if (a.seconds != b.seconds) return a.seconds > b.seconds;
        if (a.nanoseconds != b.nanoseconds) return a.nanoseconds > b.nanoseconds;
        return in_order(b.path, a.path);
    });
    std::string list;
    for (const auto &file : found) (list += file.path) += '\n';
    // The text menu reads its rows from the input.
    const entropy::Fd rows(::memfd_create("files", MFD_CLOEXEC));
    if (!rows || !entropy::write_all(rows, list, "the list") || ::lseek(rows.get(), 0, SEEK_SET) < 0 || ::dup2(rows.get(), 0) < 0) {
        note("entropy-menu-file: cannot keep the list");
        return 1;
    }
    List menu{words[0], "--", "--width", "800", "--maxheight", "500"};
    menu.insert(menu.end(), words.begin() + 3, words.end());
    const int code = menu_select(menu);
    return code ? code : whole ? 0 : 1;      // as pipefail: a folder that cannot be read counts
}

}
