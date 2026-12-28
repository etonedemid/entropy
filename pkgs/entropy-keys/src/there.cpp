// Author: etonedemid
// Is it installed? entropy-pkg-present, -missing, entropy-cmd-present, -missing.
#include "keys.hpp"
#include "pass.hpp"

using namespace entropy;

namespace keys {
namespace {

using List = std::vector<std::string>;

constexpr std::string_view database = "/var/lib/pacman/local";

// A package that is installed under this very name has a folder NAME-VERSION-RELEASE in pacman's database.
bool plain(std::string_view name) {
    return !name.empty() && name.front() != '-' && name.front() != '.'
        && std::ranges::all_of(name, [](char c) { return is_word(c) || c == '@' || c == '.' || c == '+' || c == '-'; });
}
std::string_view name_of(std::string_view folder) {
    for (int i = 0; i < 2; ++i) {
        std::size_t dash = folder.rfind('-');
        if (dash == std::string_view::npos) return {};
        folder = folder.substr(0, dash);
    }
    return folder;
}

bool packages(Words words) {
    List ask;
    for (const auto &word : words)
        if (std::ranges::find(ask, word) == ask.end()) ask.push_back(word);
    if (ask.empty()) return true;
    if (auto folder = open_folder(std::string(database))) {
        const auto all = entries(*folder).value_or(std::vector<Entry>());
        for (const auto &[name, type] : all) {
            std::string_view package = name_of(name);
            auto at = package.empty() ? ask.end() : std::ranges::find(ask, package);
            if (at != ask.end() && plain(package) && (type == DT_DIR || is_folder(std::string(database) + "/" + name))) ask.erase(at);
            if (ask.empty()) return true;
        }
    }
    // pacman knows what another package provides ("sh") and versions ("bash>=5").
    auto answer = run({.words = with({"pacman", "-Q", "--"}, ask), .time = std::chrono::seconds(30)});
    return answer && !answer->code;
}

// What `command -v` in a script of Bash's finds without looking at a file: its reserved words and its own commands.
constexpr std::string_view bash_words =
    " if then else elif fi case esac for select while until do done in function time { } ! [[ ]] coproc"
    " . : [ alias bg bind break builtin caller cd command compgen complete compopt continue declare dirs disown echo enable eval exec exit export"
    " false fc fg getopts hash help history jobs kill let local logout mapfile popd printf pushd pwd read readarray readonly return set shift shopt"
    " source suspend test times trap true type typeset ulimit umask unalias unset wait ";

}

std::string found(const std::string &name) {
    auto usable = [](const std::string &path) { return is_file(path) && !::access(path.c_str(), X_OK); };
    if (name.empty()) return {};
    if (name.contains('/')) return usable(name) ? name : std::string();
    if (name.find_first_of(" \t\n") == std::string::npos && bash_words.contains(" " + name + " ")) return name;
    if (std::getenv(("BASH_FUNC_" + name + "%%").c_str())) return name;
    // An empty place in PATH is the folder we are in.
    const char *path = std::getenv("PATH");
    std::string_view rest = path ? std::string_view(path) : "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";
    for (bool more = true; more;) {
        std::size_t end = rest.find(':');
        std::string folder(rest.substr(0, end));
        more = end != std::string_view::npos;
        rest.remove_prefix(more ? end + 1 : rest.size());
        if (std::string full = (folder.empty() ? "." : folder) + "/" + name; usable(full)) return full;
    }
    return {};
}

int packages_present(Words words) { return packages(words) ? 0 : 1; }
int packages_missing(Words words) { return packages(words) ? 1 : 0; }
int commands_present(Words words) { return std::ranges::all_of(words, [](const auto &w) { return !found(w).empty(); }) ? 0 : 1; }
int commands_missing(Words words) { return commands_present(words) ? 0 : 1; }

}
