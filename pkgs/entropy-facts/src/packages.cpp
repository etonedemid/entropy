// Author: etonedemid
// What is installed, by pacman's rules: the folders of the local database name the packages, and what one provides counts too.
// The list of both is kept where the menu's Bash keeps it, with the same stamp, so either may make it and both may read it.
#include "facts.hpp"
#include <entropy/text.hpp>
#include <clocale>
#include <set>

using namespace entropy;

namespace facts {
namespace {

// DBPath of pacman.conf. An Include among the options may set it too, and another root moves it: then pacman-conf is asked.
std::string database() {
    if (std::string set = environment("ENTROPY_PACMAN_DB_PATH"); !set.empty()) return set;
    const std::string conf = text_of("/etc/pacman.conf", text_limit);
    std::string path = "/var/lib/pacman/";
    bool options = false;
    for (std::string_view full : lines(conf)) {
        const std::string_view one = trim(full.substr(0, full.find('#')));
        if (one.starts_with('[')) options = one == "[options]";
        if (!options) continue;
        const std::string_view key = trim(one.substr(0, one.find('=')));
        if (key == "Include" || key == "RootDir") return ask({"pacman-conf", "DBPath"}).text;
        if (key == "DBPath" && one.contains('=')) path = trim(one.substr(one.find('=') + 1));
    }
    return path;
}

struct Installed {
    std::string folder;                             // of the local database, "" when it cannot be named
    std::vector<std::pair<std::string, std::string>> packages;  // name, version
    std::optional<std::set<std::string, std::less<>>> provided;  // the names and everything provided, made when first asked
};

Installed &installed() {
    static Installed all = [] {
        Installed out;
        std::string db = database();
        while (db.ends_with('/')) db.pop_back();
        if (db.empty()) return out;
        out.folder = db + "/local";
        for (const auto &[name, type] : entries(out.folder)) {
            const std::size_t release = name.rfind('-');
            const std::size_t version = release == std::string::npos || !release ? std::string::npos : name.rfind('-', release - 1);
            if (version == std::string::npos || (type != DT_DIR && !is_folder(out.folder + "/" + name))) continue;
            out.packages.emplace_back(name.substr(0, version), name.substr(version + 1));
        }
        return out;
    }();
    return all;
}

// What stat(1) puts before a fraction, which is the language's: a comma in most of Europe and South America.
std::string point() {
    // All of it, as stat does: where one of the languages set is not installed, none of them counts.
    const std::string sign = std::setlocale(LC_ALL, "") ? std::localeconv()->decimal_point : ".";
    std::setlocale(LC_ALL, "C");
    return sign.empty() ? "." : sign;
}

// The stamp of Bash's `stat -c "%d:%i:%.9Y:%.9Z"`.
std::string stamp(const std::string &folder) {
    const auto at = status(folder);
    if (!at) return {};
    static const std::string sign = point();
    auto moment = [](const timespec &t) {
        std::string nanos = std::to_string(t.tv_nsec);
        return std::to_string(t.tv_sec) + sign + std::string(9 - std::min<std::size_t>(9, nanos.size()), '0') + nanos;
    };
    return std::to_string(at->st_dev) + ":" + std::to_string(at->st_ino) + ":" + moment(at->st_mtim) + ":" + moment(at->st_ctim);
}

const std::set<std::string, std::less<>> &provided() {
    Installed &all = installed();
    if (all.provided) return *all.provided;
    auto &names = all.provided.emplace();
    const std::string runtime = environment("XDG_RUNTIME_DIR"), cache = runtime.empty() ? "" : runtime + "/entropy-menu-packages";
    const std::string lock = std::string(folder_of(all.folder)) + "/db.lck";
    std::string before = all.folder.empty() ? "" : stamp(all.folder);
    if (!cache.empty() && !before.empty()) {
        const std::string kept = text_of(cache, text_limit);
        if (first_line(kept) == before) {
            for (std::string_view one : lines(kept)) names.emplace(one);
            names.erase(before);
            return names;
        }
    }
    if (there(lock)) before.clear();
    std::string listed;
    std::vector<std::string> more;
    bool whole = !all.packages.empty();
    for (const auto &[name, release] : all.packages) {
        listed += name + "\n";
        names.insert(name);
        auto text = read_file(all.folder + "/" + name + "-" + release + "/desc", text_limit);
        if (!text) { whole = false; continue; }
        bool in = false;
        for (std::string_view one : lines(*text)) {
            if (one.starts_with('%')) in = one == "%PROVIDES%";
            else if (in && !one.empty()) more.emplace_back(one.substr(0, one.find_first_of("<>=")));
        }
    }
    for (const auto &one : more) names.insert(one), listed += one + "\n";
    if (whole && !cache.empty() && !before.empty() && !there(lock) && stamp(all.folder) == before) (void)write_file(cache, before + "\n" + listed);
    return names;
}

// What `command -v` in a script of Bash's finds without looking at a file: its reserved words and its own commands.
constexpr std::string_view bash_words =
    " if then else elif fi case esac for select while until do done in function time { } ! [[ ]] coproc"
    " . : [ alias bg bind break builtin caller cd command compgen complete compopt continue declare dirs disown echo enable eval exec exit export"
    " false fc fg getopts hash help history jobs kill let local logout mapfile popd printf pushd pwd read readarray readonly return set shift shopt"
    " source suspend test times trap true type typeset ulimit umask unalias unset wait ";

}

bool package_present(const std::string &name) {
    // A constraint, and a pacman that somebody else put in front, are pacman's to answer.
    if (name.find_first_of("<>=") != std::string::npos || !systems("pacman")) return !ask({"pacman", "-Q", "--", name}, seconds(30)).code;
    if (std::ranges::any_of(installed().packages, [&](const auto &one) { return one.first == name; })) return true;
    return provided().contains(name);
}

std::optional<std::string> package_version(const std::string &name) {
    if (systems("pacman")) {
        for (const auto &[package, release] : installed().packages)
            if (package == name) return release;
        if (!provided().contains(name)) return std::nullopt;
    }
    const Said said = ask({"pacman", "-Q", name}, seconds(30));
    const auto parts = words(said.text);
    if (said.code || parts.size() < 2) return std::nullopt;
    return std::string(parts.at(1));
}

bool has_command(const std::string &name) {
    if (name.empty()) return false;
    if (name.find_first_of(" \t\n/") == std::string::npos && bash_words.contains(" " + name + " ")) return true;
    if (std::getenv(("BASH_FUNC_" + name + "%%").c_str())) return true;
    return !where(name).empty();
}

}
