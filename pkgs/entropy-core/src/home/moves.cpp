// Author: etonedemid
#include "moves.hpp"
#include "words.hpp"
#include <algorithm>
#include <functional>
#include <set>

namespace home {
using namespace entropy;
namespace {

constexpr std::array<std::string_view, 4> places{".config", ".local/state", ".local/share", ".cache"};
constexpr std::size_t file_limit = 1U << 20U;
constexpr const char *old_name = "/usr/lib/entropy/old-name";

std::string of(std::string_view place, std::string_view name) { return std::string(place) + "/" + std::string(name); }
bool real_folder(const std::string &path) { auto s = status(path, false); return s && S_ISDIR(s->st_mode); }
bool same_text(const std::string &a, const std::string &b) {
    const auto x = status(a, false), y = status(b, false);
    if (!x || !y || (x->st_mode & S_IFMT) != (y->st_mode & S_IFMT) || x->st_size != y->st_size) return false;
    if (S_ISLNK(x->st_mode)) return link_text(a) == link_text(b);
    if (!S_ISREG(x->st_mode)) return false;
    const auto one = read_file(a), other = read_file(b);
    return one && other && *one == *other;
}
// A and B are one, by a link.
bool same_place(const std::string &a, const std::string &b) {
    const auto x = status(a), y = status(b);
    return x && y && x->st_dev == y->st_dev && x->st_ino == y->st_ino;
}
bool names_old(std::string_view text, bool backward) {
    return backward ? text.contains("entropy") || text.contains("Entropy") || text.contains("ENTROPY") : text.contains("omarchy") || text.contains("Omarchy") || text.contains("OMARCHY");
}

std::vector<std::string> only_in(const std::string &folder, const std::string &other) {
    std::vector<std::string> out;
    for (const auto &entry : entries(folder)) if (!status(other + "/" + entry.name, false)) out.push_back(entry.name);
    return out;
}

// -- the folders
class Folders {
    const std::string &home, &root;
    Journal *journal;
    Said &said;
    std::string had{};      // in the new folders before

    void add(Step step) { if (journal) journal->add(std::move(step)); }
    void aside(const std::string &from) {
        if (journal) add({Verb::move, from, journal->path().substr(home.size() + 1) + "/aside/" + from});
    }
    void merge(const std::string &from, const std::string &to, unsigned depth) {
        const std::string a = home + "/" + from, b = home + "/" + to;
        if (!status(b, false)) return add({Verb::move, from, to});
        // The person made a link from one to the other: what it leads to gets the name of today.
        if (is_link(b) && same_place(a, b)) {
            aside(to);
            return add({Verb::move, from, to});
        }
        if (is_link(a) && same_place(a, b)) return aside(from);
        if (depth < 50 && real_folder(a) && real_folder(b)) {
            for (const auto &entry : entries(a)) merge(of(from, entry.name), of(to, entry.name), depth + 1);
            return add({Verb::gone, from});
        }
        if (same_text(a, b)) return aside(from);
        // What the account got with its folder and never touched gives way to what the person had.
        const std::string delivered = root + "/etc/skel/" + to;
        if (status(delivered, false) && same_text(b, delivered)) {
            aside(to);
            return add({Verb::move, from, to});
        }
        aside(from);
        said.aside.push_back(from + ": ~/" + to + " is another one");
    }
public:
    Folders(const std::string &person, const std::string &system, Journal *into, Said &tell) : home(person), root(system), journal(into), said(tell) {}
    void plan() {
        for (std::string_view place : places) {
            const std::string old = of(place, "omarchy"), now = of(place, "entropy"), a = home + "/" + old, b = home + "/" + now;
            const auto what = status(a, false);
            if (!what) {
                // Telegram and the programs of an earlier model engine look for the look and their models there.
                if (place == ".local/state") add({Verb::link, old, "entropy"});
                continue;
            }
            if (S_ISLNK(what->st_mode)) {
                if (real_path(a) == real_path(b) || !is_folder(a)) continue;
                // It leads to a folder the person keeps elsewhere. That one stays, and what is in it is reached from here.
                const std::string there = real_path(a);
                if (!status(b, false)) add({Verb::move, old, now}), add({Verb::link, old, "entropy"});
                else if (const auto missing = only_in(there, b); missing.empty()) continue;
                else for (const auto &name : missing) add({Verb::link, of(now, name), there + "/" + name});
                said.moved.push_back(old + " to ~/" + now + ", still in " + there);
                continue;
            }
            if (!S_ISDIR(what->st_mode)) { said.left.push_back(old + " is no folder"); continue; }
            if (is_link(b) && same_place(a, b)) {
                // The person made the new name a link to the old folder: the two change places.
                add({Verb::turn, old, now}), add({Verb::aim, old, "entropy", link_text(b)});
                if (place == ".local/state" && real_folder(a + "/windows")) add({Verb::move, of(now, "windows"), of(now, "window-sizes")});
                said.moved.push_back(old + " to ~/" + now);
                continue;
            }
            if (!status(b, false)) {
                add({Verb::whole, old, now});
                if (place == ".local/state") add({Verb::move, of(now, "windows"), of(now, "window-sizes")});
            } else {
                for (const auto &entry : entries(b)) had += of(now, entry.name) + "\n";
                for (const auto &entry : entries(a)) merge(of(old, entry.name), of(now, place == ".local/state" && entry.name == "windows" ? "window-sizes" : entry.name), 0);
                add({Verb::gone, old});
                // What nobody may take out of it, a folder of root's for one, must not keep the name from leading to the new folder.
                std::string rest = old + ".before";
                for (unsigned i = 2; status(home + "/" + rest, false); ++i) rest = old + ".before-" + std::to_string(i);
                add({Verb::rest, old, rest});
            }
            add({Verb::link, old, "entropy"});
            said.moved.push_back(old + " to ~/" + now);
        }
        if (journal && !had.empty())
            if (auto done = journal->note("had", had); !done) throw Error(done.error());
    }
};

// Can this file get another text, or another name? Not on a disk that is read-only, in a folder of somebody else's or with chattr +i. It is
// asked before, for what fails is tried again at every sign-in.
bool shut(const std::string &path) {
    if (::access(std::string(folder_of(path)).c_str(), W_OK)) return true;
    return !is_link(path) && ::access(path.c_str(), W_OK) && errno != EACCES;
}

// -- the files
struct Look {
    std::string path;
    Kind kind;
    bool tell = true;       // is a name that stays there worth a word?
};

class Files {
    const std::string &home;
    const World &world;
    Journal *journal;
    Said &said;
    timespec since;                 // going back: only what came or changed after this
    std::set<std::string> seen{};
    std::map<std::string, bool> checkouts{};

    [[nodiscard]] std::string full(const std::string &path) const { return home + "/" + path; }
    [[nodiscard]] bool newer(const timespec &time) const { return !world.backward() || time.tv_sec > since.tv_sec || (time.tv_sec == since.tv_sec && time.tv_nsec > since.tv_nsec); }
    // The two folders of ours, which a dry run finds under their old names.
    [[nodiscard]] std::vector<std::string> folders(std::string_view place) const {
        std::vector<std::string> out{of(place, "entropy")};
        if (real_folder(full(of(place, "omarchy")))) out.push_back(of(place, "omarchy"));
        return out;
    }
    static Kind kind_of(std::string_view path) {
        const std::string_view name = base_name(path);
        if (name == "manifest.json" || name.ends_with(".manifest.json")) return Kind::plugin;
        if (name.ends_with(".lua")) return Kind::lua;
        if (path.starts_with(".config/helix/") || path.contains("fcitx5/")) return Kind::theme;
        for (std::string_view ending : {".json", ".jsonc", ".qml", ".js", ".css"}) if (name.ends_with(ending)) return Kind::json;
        return Kind::text;
    }

    void text(const Look &look) {
        const std::string path = full(look.path), real = real_path(path);
        const auto what = status(real);
        if (!what || !S_ISREG(what->st_mode) || what->st_size == 0 || static_cast<std::size_t>(what->st_size) > file_limit || !newer(what->st_mtim) || !seen.insert(real).second) return;
        auto had = read_file(real, file_limit);
        if (!had || had->contains('\0') || (look.kind != Kind::menu && !names_old(*had, world.backward()))) return;
        Rewritten now = rewrite(*had, look.kind, world);
        if (now.lines) {
            // A link of the person's may lead anywhere, also to a file of another account.
            if (what->st_uid != ::getuid() || shut(real)) {
                if (!real.starts_with("/usr/")) said.left.push_back(look.path + (real == path ? " cannot be changed" : ": it is " + real + ", which cannot be changed"));
                return;
            }
            if (journal)
                if (auto done = journal->prepare(look.path, now.text); !done) throw_away(done.error());
            said.changed.push_back(look.path + (now.lines == 1 ? " (1 line)" : " (" + std::to_string(now.lines) + " lines)"));
        }
        if (!look.tell) return;
        std::set<std::string> told;
        for (const auto &left : now.left)
            if (told.size() < 20 && told.insert(left.word).second) said.left.push_back(look.path + ", line " + std::to_string(left.line) + ": " + left.word);
    }
    // Every file below FOLDER that TAKE wants, not through links to other folders.
    void below(const std::string &folder, unsigned depth, const std::function<std::optional<Look>(const std::string &)> &take) {
        std::size_t count = 0;
        const std::function<void(const std::string &, unsigned)> walk = [&](const std::string &at, unsigned left) {
            auto list = entries(full(at), 20000);
            std::ranges::sort(list, {}, &Entry::name);
            for (const auto &entry : list) {
                if (++count > 20000) return;
                const std::string path = of(at, entry.name);
                if (entry.type == DT_DIR) {
                    if (left && entry.name != ".git" && !checkout(path)) walk(path, left - 1);
                } else if (entry.type == DT_REG || is_file(full(path)))
                    if (auto look = take(path)) text(*look);
            }
        };
        walk(folder, depth);
    }
    bool checkout(const std::string &path) {
        if (!exists(full(path) + "/.git")) return false;
        if (!checkouts.emplace(path, true).second) return true;
        // Changed files there would stand in the way of its next update.
        said.left.push_back(path + " is a git checkout");
        return true;
    }
    void all(const std::string &folder, unsigned depth) {
        below(folder, depth, [](const std::string &path) { return std::optional(Look{path, kind_of(path)}); });
    }
    void one(const std::string &path, Kind kind, bool tell = true) { text({path, kind, tell}); }

    // A name of a file, a folder or a link.
    void rename(const std::string &from, const std::string &to) {
        if (shut(full(from))) return said.left.push_back(from + " cannot be renamed");
        said.renamed.push_back(from + " to " + std::string(base_name(to)));
        if (!journal) return;
        if (status(full(to), false)) {
            journal->add({Verb::move, from, journal->path().substr(home.size() + 1) + "/aside/" + from});
            said.aside.push_back(from + ": ~/" + to + " is there already");
        } else journal->add({Verb::move, from, to});
    }
    void link(const std::string &path, const std::string &name) {
        const std::string to = link_text(full(path)), folder(folder_of(path));
        if (to == old_name) return;     // ours, for a command that a script calls by its name of before
        std::string next = new_path(to, world), called = new_name(name, world);
        const std::string_view old = world.backward() ? "entropy" : "omarchy", ours = world.backward() ? "omarchy" : "entropy";
        // What is named like the desktop itself: a skill, a theme.
        if (called.empty() && !next.empty() && (name == old || (name.starts_with(old) && name[old.size()] == '.'))) called = std::string(ours) + name.substr(old.size());
        if (called.empty() && to == "/dev/null") return;
        if (next.empty() && called.empty()) {
            if (!names_old(to, world.backward()) || world.backward()) return;
            // A skill that is not there any more, and the like: it leads nowhere.
            if (to.starts_with("/usr/share/omarchy/") && !world.has(to)) {
                said.dropped.push_back(path);
                if (journal) journal->add({Verb::drop, path, to});
            } else if (!exists(full(path))) said.left.push_back(path + " leads to " + to);
            return;
        }
        if (next.empty()) next = to;
        if (shut(full(path))) return said.left.push_back(path + " cannot be changed");
        if (called.empty()) {
            said.changed.push_back(path + " (link)");
            if (journal) journal->add({Verb::aim, path, next, to});
            return;
        }
        said.renamed.push_back(path + " to " + called);
        if (!journal) return;
        if (!status(full(of(folder, called)), false)) journal->add({Verb::link, of(folder, called), next});
        journal->add({Verb::drop, path, to});
    }
    // Names and links in FOLDER; what lies deeper too, DEPTH levels.
    void names(const std::string &folder, unsigned depth, bool files = true) {
        for (const auto &entry : entries(full(folder), 20000)) {
            const std::string path = of(folder, entry.name);
            const auto what = status(full(path), false);
            if (!what) continue;
            if (entry.type == DT_LNK) {
                if (newer(what->st_ctim)) link(path, entry.name);
                continue;
            }
            if (entry.type == DT_DIR && depth && entry.name != ".git" && !exists(full(path) + "/.git")) names(path, depth - 1, files);
            if (!files || !newer(what->st_ctim)) continue;
            std::string_view name = entry.name, tail;
            if (entry.type == DT_DIR)
                if (const std::size_t dot = name.rfind(".d"); dot != std::string_view::npos && dot + 2 == name.size()) tail = name.substr(dot), name = name.substr(0, dot);
            if (std::string now = new_name(name, world); !now.empty()) rename(path, of(folder, now + std::string(tail)));
        }
    }
    void named(const std::string &folder, std::string_view old, std::string_view now) {
        if (world.backward()) std::swap(old, now);
        const std::string from = of(folder, old);
        if (status(full(from), false) && !is_link(full(from))) rename(from, of(folder, now));
    }
    [[noreturn]] static void throw_away(const Error &error) { throw error; }

public:
    Files(const std::string &person, const World &system, Journal *into, Said &tell, timespec from = {}) : home(person), world(system), journal(into), said(tell), since(from) {}

    // The few that a desktop needs to start with.
    void first() {
        below(".config/hypr", 3, [](const std::string &path) {
            const bool mine = path.ends_with(".lua") || path.ends_with(".conf");
            return mine ? std::optional(Look{path, kind_of(path)}) : std::nullopt;
        });
        for (const std::string &folder : folders(".config")) {
            one(folder + "/shell.json", Kind::json);
            one(folder + "/extensions/entropy-menu.jsonc", Kind::json);
            one(folder + "/extensions/omarchy-menu.jsonc", world.backward() ? Kind::json : Kind::menu);
        }
        one(".config/foot/foot.ini", Kind::text);
        one(".bashrc", Kind::text);
    }
    void rest() {
        for (const std::string &folder : folders(".config")) all(folder, 6);
        for (const std::string &folder : folders(".local/state")) {
            for (const char *part : {"/toggles", "/theme-backgrounds", "/monitors", "/settings", "/agent-accounts/bin"}) all(folder + part, 2);
            for (const char *file : {"/desktop.json", "/parked.json", "/open-after-sleep"}) one(folder + file, Kind::json, false);
            one(folder + "/windows", Kind::text, false);         // the last places of windows, by the program's name
        }
        for (const char *folder : {"alacritty", "autostart", "btop", "environment.d", "fcitx5", "fish", "fontconfig", "foot", "ghostty", "git", "helix", "hyprland-preview-share-picker",
                                   "kitty", "lazygit", "mako", "nvim", "pipewire", "qtengine", "swayosd", "systemd", "tmux", "uwsm", "walker", "waybar", "wezterm", "wireplumber",
                                   "xdg-desktop-portal", "zellij"})
            all(of(".config", folder), 5);
        for (const auto &entry : entries(full(".config")))
            if (entry.type != DT_DIR && (entry.name.ends_with("-flags.conf") || entry.name.ends_with(".list") || entry.name == "starship.toml" || entry.name == "kdeglobals"))
                one(of(".config", entry.name), Kind::text);
        for (const char *file : {".bash_profile", ".bash_login", ".bash_aliases", ".profile", ".xprofile", ".zshrc", ".zshenv", ".zprofile", ".zlogin", ".inputrc", ".XCompose", ".tmux.conf",
                                 ".local/share/applications/mimeapps.list"})
            one(file, Kind::text);
        one(".local/share/applications/mimeinfo.cache", Kind::text, false);
        below(".local/share/applications", 1, [](const std::string &path) { return path.ends_with(".desktop") ? std::optional(Look{path, Kind::text}) : std::nullopt; });
        all(".local/share/nautilus-python/extensions", 1);
        for (const char *folder : {"omarchy", "entropy"}) one(std::string(".local/share/fcitx5/themes/") + folder + "/theme.conf", Kind::theme, false);
        editors();
        agents();
        browsers();

        // After the texts, which go by the names of before.
        for (const char *folder : {".local/share/applications", ".config/autostart", ".config/uwsm/env.d", ".config/environment.d", ".config/btop", ".config/pipewire", ".config/wireplumber",
                                   ".config/fontconfig", ".config/systemd/user", ".config/helix"})
            names(folder, 2);
        for (const char *folder : {".local/bin", ".local/share/icons/hicolor/scalable/apps", ".local/share/fonts", ".config", ".local/share/fcitx5/themes"}) names(folder, 0, false);
        for (const std::string &folder : folders(".config")) names(folder, 3);
        for (const std::string &folder : folders(".local/state")) {
            names(folder + "/current", 0);
            names(folder + "/current/icons", 0);
            names(folder + "/toggles", 2);
        }
        named(".local/share/fcitx5/themes", "omarchy", "entropy");
        named(".claude/themes", "omarchy.json", "entropy.json");
        named(".pi/agent/themes", "omarchy-system.json", "entropy-system.json");
    }
private:
    void editors() {
        for (const char *name : {"Code", "Code - Insiders", "VSCodium", "Cursor"}) one(of(".config", name) + "/User/settings.json", Kind::editor);
        for (const char *name : {".vscode", ".vscode-insiders", ".vscode-oss", ".cursor"}) {
            const std::string folder = std::string(name) + "/extensions", old = world.backward() ? "entropy" : "omarchy", now = world.backward() ? "omarchy" : "entropy";
            const std::string from = folder + "/" + old + "-theme";
            if (!real_folder(full(from))) continue;
            one(folder + "/extensions.json", Kind::extension, false);
            one(folder + "/.obsolete", Kind::extension, false);
            one(from + "/package.json", Kind::extension, false);
            if (is_file(full(from + "/themes/" + old + "-color-theme.json"))) rename(from + "/themes/" + old + "-color-theme.json", from + "/themes/" + now + "-color-theme.json");
            rename(from, folder + "/" + now + "-theme");
        }
    }
    void agents() {
        // Of these only the name of the theme and our own commands; nothing else in them is looked at or told.
        one(".claude/settings.json", Kind::json, false);
        one(".pi/agent/settings.json", Kind::json, false);
        for (const char *folder : {".agents", ".claude", ".codex", ".pi/agent", ".gemini/config", ".hermes"}) names(std::string(folder) + "/skills", 0, false);
        for (const auto &entry : entries(full(".hermes/profiles"))) if (entry.type == DT_DIR) names(".hermes/profiles/" + entry.name + "/skills", 0, false);
    }
    void browsers() {
        const auto hosts = [&](const std::string &profile) {
            for (const auto &entry : entries(full(profile + "/NativeMessagingHosts"))) if (entry.name.starts_with("com.omarchy.")) one(profile + "/NativeMessagingHosts/" + entry.name, Kind::json);
        };
        for (const char *name : {"chromium", "google-chrome", "google-chrome-beta", "google-chrome-unstable", "microsoft-edge", "microsoft-edge-dev", "vivaldi"}) hosts(of(".config", name));
        for (const auto &entry : entries(full(".config/BraveSoftware"))) if (entry.type == DT_DIR) hosts(".config/BraveSoftware/" + entry.name);
    }
};

// Plans with PLAN, writes the plan down and does it. An error means that nothing was changed.
template <class Plan> Result<> do_it(const std::string &home, std::string_view what, bool dry, Said &said, const Plan &plan) {
    try {
        if (dry) { plan(nullptr); return {}; }
        auto journal = Journal::begin(home, what);
        if (!journal) return std::unexpected(std::move(journal.error()));
        try { plan(&*journal); }
        catch (const Error &) { journal->forget(); throw; }
        const std::string note = said.note();
        // An empty plan is worth keeping only for the files: it says that they were looked at.
        if (journal->steps().empty() && what != "files") { journal->forget(); return {}; }
        if (auto done = note.empty() ? Result<>() : journal->note("said", note); !done) { journal->forget(); return done; }
        if (auto done = journal->write(); !done) { journal->forget(); return done; }
        for (auto &bad : journal->carry_out()) said.bad.push_back(std::move(bad));
        return {};
    } catch (const Error &error) { return std::unexpected(error); }
}

// What a run before this one was cut off in, or what did not work then.
void finish(const std::string &home, bool back, Said &said) {
    for (const Journal &one : Journal::all(home)) {
        if (one.done() || one.undone() || one.back() != back) continue;
        // One that failed for good is not tried for ever: what is left of it is planned anew.
        for (auto &bad : one.carry_out()) said.bad.push_back(std::move(bad));
        (void)one.mark("done");
    }
    // And what no report has yet.
    for (const Journal &one : Journal::all(home)) if (one.back() == back && !one.undone()) said.take(one.noted("said"));
}
}

void told(const std::string &home) {
    for (const Journal &one : Journal::all(home)) ::unlink((one.path() + "/said").c_str());
}

std::string Said::note() const {
    std::string out = point.empty() ? "" : "p" + point + "\n";
    for (const auto &[letter, list] : {std::pair('m', &moved), {'c', &changed}, {'r', &renamed}, {'d', &dropped}, {'a', &aside}, {'l', &left}})
        for (std::string one : *list) { std::ranges::replace(one, '\n', '?'); out += letter + one + "\n"; }
    return out;
}
void Said::take(std::string_view note) {
    for (std::string_view line : lines(note)) {
        if (line.empty()) continue;
        const std::string text(line.substr(1));
        if (line.front() == 'p') { point = text; continue; }
        for (const auto &[letter, list] : {std::pair('m', &moved), {'c', &changed}, {'r', &renamed}, {'d', &dropped}, {'a', &aside}, {'l', &left}})
            if (letter == line.front() && std::ranges::find(*list, text) == list->end()) list->push_back(text);
    }
}
std::string Said::text(bool dry) const {
    std::string out;
    const auto part = [&](std::string_view title, const std::vector<std::string> &list, std::string_view before = "~/") {
        if (list.empty()) return;
        (out += out.empty() ? "" : "\n") += title;
        out += '\n';
        for (const auto &one : list) ((out += "  ") += one.starts_with('/') ? std::string_view() : before) += one + "\n";
    };
    if (!point.empty()) out += "Checkpoint before the move: " + point + "\n";
    part(dry ? "Would move:" : "Moved:", moved);
    part(dry ? "Would change:" : "Changed:", changed);
    part(dry ? "Would rename:" : "Renamed:", renamed);
    part(dry ? "Would remove, for what they lead to is gone:" : "Removed, for what they led to is gone:", dropped);
    part("Put aside, for there were two:", aside);
    part("Left as they are:", left);
    part("Failed:", bad, "");
    return out;
}

bool wanted(const std::string &home, const std::string &root) {
    for (std::string_view place : places) {
        const std::string old = home + "/" + of(place, "omarchy");
        const auto what = status(old, false);
        if (what ? S_ISDIR(what->st_mode) : place == ".local/state") return true;
        const std::string now = home + "/" + of(place, "entropy");
        if (what && S_ISLNK(what->st_mode) && link_text(old) != "entropy" && is_folder(old) && real_path(old) != real_path(now) && (!status(now, false) || !only_in(old, now).empty())) return true;
    }
    bool open = false;
    for (const Journal &one : Journal::all(home)) {
        if (one.undone()) continue;
        if (!one.done() || (!one.back() && exists(one.path() + "/said"))) return true;
        if (!one.back()) open = one.name().ends_with("-folders") || (open && !one.name().ends_with("-files"));
    }
    if (open) return true;
    // A file of before that came back, from a checkpoint or from another computer.
    Said said;
    const World world(root, home, false);
    try { Files(home, world, nullptr, said).first(); } catch (const Error &) { return true; }
    return !said.changed.empty();
}

Result<Said> forward(const std::string &home, const std::string &root, bool dry, std::string point) {
    Said back, said{.point = std::move(point)};
    if (!dry) {
        finish(home, true, back);
        said.bad = std::move(back.bad);
        finish(home, false, said);
    }
    if (auto done = do_it(home, "folders", dry, said, [&](Journal *journal) { Folders(home, root, journal, said).plan(); }); !done) return std::unexpected(std::move(done.error()));
    const World world(root, home, false);
    if (auto done = do_it(home, "files", dry, said, [&](Journal *journal) {
            Files files(home, world, journal, said);
            files.first();
            files.rest();
        }); !done) return std::unexpected(std::move(done.error()));
    return said;
}

namespace {
// The way back of one journal, planned from what is there now.
class Undo {
    const std::string &home;
    const World &world;
    const Journal &of_then;
    Journal &journal;
    Said &said;

    // Where a file of the plan is by now, after the later steps of the same plan.
    [[nodiscard]] std::string now_at(std::string path, std::size_t after) const {
        for (std::size_t i = after + 1; i < of_then.steps().size(); ++i) {
            const Step &step = of_then.steps()[i];
            if ((step.verb != Verb::move && step.verb != Verb::whole) || !status(home + "/" + step.b, false)) continue;
            if (path == step.a) path = step.b;
            else if (path.starts_with(step.a + "/")) path = step.b + path.substr(step.a.size());
        }
        return path;
    }
    void text(const Step &step, std::size_t number) {
        const std::string at = now_at(step.a, number), file = home + "/" + at, was = of_then.was(step.a);
        if (!is_file(file) || !is_file(was)) return;
        const std::string now = text_of(file), then = text_of(of_then.now(step.a)), before = text_of(was);
        if (now == before) return;
        Result<> done;
        if (now == then) done = journal.prepare_from(step.a, was, at);
        else {
            // The person changed it since. Lines that are ours still go back to what they were, others by the rules.
            const Pairs known = pairs(before, then);
            const Rewritten whole = rewrite(now, step.a.ends_with(".lua") ? Kind::lua : Kind::json, world);
            const auto lines_now = lines(now), lines_ruled = lines(whole.text);
            std::string out;
            for (std::size_t i = 0; i < lines_now.size(); ++i) {
                const auto it = known.find(lines_now[i]);
                out += it != known.end() ? std::string_view(it->second) : i < lines_ruled.size() ? lines_ruled[i] : lines_now[i];
                if (i + 1 < lines_now.size() || now.ends_with('\n')) out += '\n';
            }
            if (out == now) return;
            done = journal.prepare(step.a, out, at);
        }
        if (!done) throw Error(done.error());
        said.changed.push_back(step.a);
    }
    void whole(const Step &step) {
        journal.add({Verb::folder, step.a});
        const std::string_view place = folder_of(step.a);
        bool all = true;
        for (const auto &entry : entries(home + "/" + step.b)) {
            // Of the state's folder "window-sizes" went first, by a step of its own.
            if (ours(place, entry.name) || entry.name == "moved") { all = false; continue; }
            if (entry.name == "window-sizes" && place == ".local/state") continue;
            journal.add({Verb::move, step.b + "/" + entry.name, step.a + "/" + entry.name});
        }
        if (all) journal.add({Verb::gone, step.b});
    }
    // What came into the folder since, and would be looked for under the old name.
    void later(const std::string &old, const std::string &now) {
        const std::string_view place = folder_of(old);
        const std::string had = "\n" + of_then.noted("had");
        for (const auto &entry : entries(home + "/" + now)) {
            const std::string from = now + "/" + entry.name;
            if (had.contains("\n" + from + "\n")) continue;
            const bool planned = std::ranges::any_of(of_then.steps(), [&](const Step &s) { return (s.verb == Verb::move && s.b == from) || (s.verb == Verb::gone && s.a == old + "/" + entry.name); });
            if (!planned && theirs(place, entry.name) && !ours(place, entry.name)) journal.add({Verb::move, from, old + "/" + (entry.name == "window-sizes" ? "windows" : entry.name)});
        }
    }
public:
    Undo(const std::string &person, const World &system, const Journal &then, Journal &into, Said &tell) : home(person), world(system), of_then(then), journal(into), said(tell) {}
    void plan() {
        for (std::size_t i = of_then.steps().size(); i--;) {
            const Step &step = of_then.steps()[i];
            switch (step.verb) {
            case Verb::whole: whole(step); said.moved.push_back(step.b + " to ~/" + step.a); break;
            case Verb::move: journal.add({Verb::move, step.b, step.a}); break;
            case Verb::text: text(step, i); break;
            case Verb::link: journal.add({Verb::drop, step.a, step.b}); break;
            case Verb::aim: journal.add({Verb::aim, step.a, step.c, step.b}); break;
            case Verb::drop: journal.add({Verb::link, step.a, step.b}); break;
            case Verb::gone:
                journal.add({Verb::folder, step.a});
                if (std::ranges::any_of(places, [&](std::string_view place) { return step.a == of(place, "omarchy"); })) {
                    const std::string now = of(folder_of(step.a), "entropy");
                    later(step.a, now);
                    said.moved.push_back(now + " to ~/" + step.a);
                }
                break;
            case Verb::folder: journal.add({Verb::gone, step.a}); break;
            case Verb::turn: journal.add({Verb::turn, step.b, step.a}); break;
            case Verb::rest: journal.add({Verb::move, step.b, step.a}); break;
            }
        }
    }
};
}

Result<Said> backward(const std::string &home, const std::string &root, bool dry) {
    Said said;
    if (!dry) finish(home, true, said);
    const World world(root, home, true);
    auto all = Journal::all(home);
    // The way back may have been cut off after its last journal, and before the look at the end.
    std::optional<struct stat> began;
    if (!said.nothing()) for (const Journal &one : all) if (one.name().ends_with("-folders")) began = status(one.path() + "/plan");
    std::erase_if(all, [](const Journal &one) { return one.back() || one.undone(); });
    if (all.empty() && !began) return said;
    if (!dry) for (const Journal &one : all) if (!one.done()) one.sweep();
    if (!all.empty()) began = status(all.front().path() + "/plan");
    if (dry) {
        for (const Journal &one : all)
            for (const Step &step : one.steps()) {
                if (step.verb == Verb::whole || (step.verb == Verb::link && step.b == "entropy")) said.moved.push_back(of(folder_of(step.a), "entropy") + " to ~/" + step.a);
                if (step.verb == Verb::text) said.changed.push_back(step.a);
            }
        return said;
    }
    for (std::size_t i = all.size(); i--;) {
        const Journal &one = all[i];
        if (auto done = do_it(home, "back", false, said, [&](Journal *journal) { Undo(home, world, one, *journal, said).plan(); }); !done) return std::unexpected(std::move(done.error()));
        if (auto done = one.mark("undone"); !done) return std::unexpected(std::move(done.error()));
    }
    // Files that came since, and lines nobody wrote down.
    if (auto done = do_it(home, "back", false, said, [&](Journal *journal) {
            Files files(home, world, journal, said, began ? began->st_mtim : timespec{});
            files.first();
            files.rest();
        }); !done) return std::unexpected(std::move(done.error()));
    return said;
}

Result<> keep_commands(const std::string &home, const std::vector<Caller> &list) {
    Said said;
    std::set<std::string> done;
    auto kept = do_it(home, "commands", false, said, [&](Journal *journal) {
        for (const Caller &one : list)
            if (!one.by_path && done.insert(one.command).second && !status(home + "/.local/bin/" + one.command, false)) journal->add({Verb::link, ".local/bin/" + one.command, old_name});
    });
    if (kept && !said.bad.empty()) return fail(said.bad.front());
    return kept;
}

std::vector<Caller> callers(const std::string &home, const std::string &root, const Deadline &deadline) {
    const World world(root, home, false);
    std::vector<Caller> out;
    std::set<std::string> told;
    std::size_t count = 0;
    const auto look = [&](const std::string &path) {
        const auto text = read_file(home + "/" + path, 256U << 10U);
        if (!text || text->contains('\0') || !text->contains("omarchy-")) return;
        const std::string_view all = *text;
        for (std::size_t at = 0; (at = all.find("omarchy-", at)) != std::string_view::npos; at += 8) {
            if (at && (is_word(all[at - 1]) || std::string_view("-.@$").contains(all[at - 1]))) continue;
            // /usr/bin/omarchy-menu: a link in ~/.local/bin is no help there.
            const std::string_view before = all.substr(0, at);
            const bool by_path = before.ends_with("/usr/bin/") || before.ends_with("omarchy/bin/") || before.ends_with("OMARCHY_PATH/bin/") || before.ends_with("OMARCHY_PATH}/bin/");
            std::size_t end = at;
            while (end < all.size() && (is_word(all[end]) || all[end] == '-')) ++end;
            std::string name(all.substr(at, end - at));
            const std::string now = new_name(name, world);
            if (!now.empty() && world.command(now) && told.insert(path + "\n" + name + (by_path ? "/" : "")).second) out.push_back({path, std::move(name), by_path});
        }
    };
    // Settings of big programs are not the person's own words, and those with logins in them are nobody's business.
    constexpr std::string_view skipped = R"(BraveSoftware chromium google-chrome google-chrome-beta google-chrome-unstable microsoft-edge vivaldi Code Cursor VSCodium discord
Slack Signal libreoffice GIMP obs-studio blender Unity unity3d entropy omarchy gh rclone opencode mozilla spotify Bitwarden 1Password)";
    const std::function<void(const std::string &, unsigned, bool)> walk = [&](const std::string &folder, unsigned left, bool any) {
        for (const auto &entry : entries(home + "/" + folder, 5000)) {
            if (deadline.over() || ++count > 20000) return;
            const std::string path = of(folder, entry.name);
            if (entry.type == DT_DIR) {
                if (left && !entry.name.starts_with(".git") && !words::in(skipped, entry.name)) walk(path, left - 1, any);
                continue;
            }
            if (entry.type != DT_REG) continue;
            const std::string low = lower(entry.name);
            if (low.contains("key") || low.contains("token") || low.contains("secret") || low.contains("credential") || low.contains(".env")) continue;
            const auto what = status(home + "/" + path);
            const bool script = what && (what->st_mode & 0100U);
            constexpr std::string_view texts = "sh bash zsh fish lua py conf ini toml yaml yml kdl desktop service jsonc txt";
            if (any || script || words::in(texts, low.substr(low.rfind('.') + 1))) look(path);
        }
    };
    for (const char *folder : {".local/bin", "bin", ".bin", "scripts", ".scripts", "Scripts"}) walk(folder, 2, true);
    walk(".config", 3, false);
    return out;
}

}
