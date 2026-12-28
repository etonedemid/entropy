// Author: etonedemid
// The pickers of themes and backgrounds, removing a theme, and the clip that a background opens with.
#include "common.hpp"
#include <entropy/json.hpp>
#include <entropy/lock.hpp>
#include <clocale>
#include <cstring>
#include <thread>

namespace settings {
namespace {

std::string current_dir() { return home() + "/.local/state/entropy/current"; }
std::string theme_name() {
    std::string name = text_of(current_dir() + "/theme.name", 4096);
    while (name.ends_with('\n')) name.pop_back();
    return name;
}
// The order of names as the session's language has it, which bash and sort use.
bool before(const std::string &a, const std::string &b) {
    const int order = ::strcoll(a.c_str(), b.c_str());
    return order ? order < 0 : a < b;       // names that the language calls equal have an order too
}
std::vector<std::string> sorted(std::vector<std::string> all) {
    std::ranges::sort(all, before);
    return all;
}
// What a glob finds in PATH: no hidden names.
std::vector<std::string> shown(const std::string &path) {
    std::vector<std::string> out;
    for (const Entry &e : entries(path))
        if (!e.name.starts_with('.')) out.push_back(e.name);
    return sorted(std::move(out));
}
constexpr auto preview_kinds = std::to_array<std::string_view>({"png", "jpg", "jpeg", "webp", "gif", "bmp", "mp4", "m4v", "mov", "webm", "mkv", "avi"});

std::string find_preview(const std::string &theme) {
    const std::vector<std::string> own = shown(theme);
    for (std::string_view kind : preview_kinds)
        for (const std::string &name : own)
            if (lower(name) == "preview." + std::string(kind) && is_file(theme + "/" + name)) return theme + "/" + name;
    std::string best;
    for (const std::string &name : shown(theme + "/backgrounds")) {
        const std::size_t dot = name.rfind('.');
        if (dot == std::string::npos || std::ranges::find(preview_kinds, lower(name.substr(dot + 1))) == preview_kinds.end()) continue;
        const std::string path = theme + "/backgrounds/" + name;
        if (is_file(path) && (best.empty() || before(path, best))) best = path;
    }
    return best;
}
// The folders a change of which changes the previews, and when each was changed.
std::string signature(const std::vector<std::string> &roots) {
    std::string listed;
    for (const std::string &root : roots) {
        if (!is_folder(root)) continue;
        std::vector<std::string> all{root};
        for (const std::string &name : shown(root))
            if (const std::string path = root + "/" + name; is_folder(path) || is_link(path)) all.push_back(path);
        for (const std::string &path : all)
            if (auto s = status(path)) listed += path + ":" + std::to_string(s->st_mtim.tv_sec) + "\n";
    }
    if (listed.ends_with('\n')) listed.pop_back();
    return "v2\n" + (listed.empty() && roots.empty() ? "" : listed + "\n");
}

// Links to the previews of all themes, made anew when a folder of themes changed. Pickers that open at once take turns.
Result<> renew(const std::string &cache, const std::string &user, const std::string &shipped) {
    const std::string previews = cache + "/previews", kept = cache + "/fast-signature";
    if (auto made = make_folders(previews); !made) return made;
    auto lock = Lock::take(cache, Deadline(seconds(30)));
    if (!lock) return std::unexpected(std::move(lock.error()));
    const std::string now = signature({user, shipped});
    if (auto old = read_file(kept, small_file); old && *old == now) return {};
    const Answer names = capture({"entropy-theme-list", "--folders"}, seconds(30));
    const auto incomplete = [] { return fail("the list of themes failed"); };
    if (names.code && names.text.empty()) return incomplete();      // the previews stay
    if (auto gone = remove_tree(previews); !gone) return gone;
    if (auto made = make_folders(previews); !made) return made;
    for (std::string_view line : lines(std::string_view(names.text))) {
        const std::string name(line);
        if (name.empty() || name.starts_with('.') || name.contains('/')) continue;
        // A user's copy of a theme supplies the preview ahead of the built-in one.
        std::string preview = find_preview(user + "/" + name);
        if (preview.empty()) preview = find_preview(shipped + "/" + name);
        if (preview.empty()) continue;
        const std::string link = previews + "/" + name + "." + lower(std::string_view(preview).substr(preview.rfind('.') + 1));
        if (!exists(link) && ::symlink(preview.c_str(), link.c_str())) return failed(errno, "cannot link", link);
    }
    if (names.code) return incomplete();                            // the next picker tries again
    return write_file(kept, now);
}

// The pickers wait for a person.
constexpr auto a_while = std::chrono::hours(24);

}

int theme_switcher(Words words) {
    std::setlocale(LC_COLLATE, "");
    const bool rows = !words.empty() && words[0] == "--print-rows";
    const std::string user = home() + "/.config/entropy/themes", shipped = entropy_path() + "/themes";
    const std::string cache = folder("XDG_CACHE_HOME", "/.cache") + "/entropy/theme-selector", previews = cache + "/previews";
    // A picker of what there is beats none.
    if (auto done = renew(cache, user, shipped); !done) fail_as(done.error().text);
    std::string selected;
    const std::string current = theme_name();
    for (std::string_view kind : preview_kinds)
        if (const std::string path = previews + "/" + current + "." + std::string(kind); exists(path)) { selected = path; break; }
    std::vector<std::string> menu{"entropy-menu-images", "--print-name", "--show-labels", "--filterable", "--lazy-thumbnails", "--selected", selected};
    if (rows) {
        menu.insert(menu.end(), {"--print-rows", previews});
        return become(std::move(menu));
    }
    menu.push_back(previews);
    const Answer chosen = capture(std::move(menu), a_while);
    if (chosen.code) return chosen.code;
    return chosen.text.empty() ? 0 : become({"entropy-theme-set", chosen.text});
}

int background_switcher(Words words) {
    const std::string name = theme_name(), current = real_path(current_dir() + "/background");
    const std::vector<std::string> folders{current_dir() + "/theme/backgrounds", home() + "/.config/entropy/backgrounds/" + name};
    std::vector<std::string> menu{"entropy-menu-images", "--selected", current};
    if (!words.empty() && words[0] == "--print-rows") menu.insert(menu.begin() + 1, {"--lazy-thumbnails", "--print-rows"});
    menu.insert(menu.end(), folders.begin(), folders.end());
    if (!words.empty() && words[0] == "--print-rows") return become(std::move(menu));
    const int code = through(std::move(menu), a_while);
    if (code == 3) notify({translated({"theme.noBackground"}), "-t", "2000"});
    return code;
}

int theme_remove(Words words) {
    std::setlocale(LC_COLLATE, "");
    const std::string themes = home() + "/.config/entropy/themes", shipped = entropy_path() + "/themes";
    std::string name = words.empty() ? std::string() : words[0];
    if (name.empty()) {
        std::vector<std::string> extra;
        for (const Entry &e : entries(themes))
            if (e.type == DT_DIR) extra.push_back(e.name);
        if (extra.empty()) {
            say("No extra themes installed.");
            return 1;
        }
        std::vector<std::string> menu{"entropy-menu-select", translated({"theme.removeExtraTitle"})};
        for (std::string &one : sorted(std::move(extra))) menu.push_back(std::move(one));
        menu.insert(menu.end(), {"--", "--width", "520", "--maxheight", "520"});
        name = capture(std::move(menu), a_while).text;
    }
    // The name the list shows (My Theme) finds its folder (my-theme) when none has that exact name.
    if (!is_folder(themes + "/" + name) && !is_folder(shipped + "/" + name))
        for (char &c : name) c = c == ' ' ? '-' : to_lower(c);
    // The name cannot climb out of the themes on its way into the deleting.
    if (name.empty() || name.starts_with('.') || name.contains('/')) return 1;
    const std::string path = themes + "/" + name;
    if (!is_folder(path)) {
        say(is_folder(shipped + "/" + name) ? "Error: Theme '" + name + "' comes with Entropy and cannot be removed." : "Error: Theme '" + name + "' not found.");
        return 1;
    }
    const std::string current = theme_name();
    // The folder goes before the switch, so that an overlay is not staged over its bundled theme again. A link goes alone.
    if (auto gone = remove_tree(path); !gone) return fail_as(gone.error().text);
    int code = 0;
    if (current == name) code = through({"entropy-theme-set", is_folder(shipped + "/" + name) ? name : "tokyo-night"}, minutes(5));
    if (code) complain("entropy-theme-set failed");
    notify({translated({"theme.removed"}), name});
    return say("Removed " + name);
}

namespace {

constexpr auto video_kinds = std::to_array<std::string_view>({"mp4", "m4v", "mov", "webm", "mkv", "avi"});
bool picture(std::string_view path) {
    const std::string small = lower(path);
    return std::ranges::any_of(std::to_array<std::string_view>({".jpg", ".jpeg", ".png", ".bmp", ".webp"}), [&](std::string_view end) { return small.ends_with(end); });
}
// The clip that stands beside a picture: intros/NAME.mp4.
std::string intro_of(const std::string &given) {
    const std::string background = real_path(given.empty() ? current_dir() + "/background" : given);
    if (background.empty() || !is_file(background) || !picture(background)) return {};
    std::string_view stem = base_name(std::string_view(background));
    stem = stem.substr(0, stem.rfind('.'));
    for (std::string_view kind : video_kinds)
        if (const std::string clip = std::string(folder_of(std::string_view(background))) + "/intros/" + std::string(stem) + "." + std::string(kind); is_file(clip)) return clip;
    return {};
}
bool animations_off() {
    const Answer got = capture({"hyprctl", "-j", "getoption", "animations:enabled"}, seconds(5), false);
    auto read = Json::parse(got.text);
    if (!read) return false;
    const Json &on = (*read)["bool"];
    return on.type == Json::Bool && !on.flag;
}
std::string toggle_file() { return home() + "/.local/state/entropy/toggles/background-intros-off"; }
bool wanted() { return !is_file(toggle_file()) && !animations_off(); }
bool quietly(std::vector<std::string> words, milliseconds time) {
    auto got = ask({.words = std::move(words), .time = time});
    return got && got->code == 0;
}

// The files in PATH, links followed, as `find -L -maxdepth 1 -type f` has them.
std::vector<std::string> files_in(const std::string &path) {
    std::vector<std::string> out;
    for (const Entry &e : entries(path))
        if (is_file(path + "/" + e.name)) out.push_back(e.name);
    return out;
}

// Ahead of a switch: the clip of the background that THEME would come with is made ready.
void prepare(const std::string &theme) {
    std::setlocale(LC_COLLATE, "");
    const std::string set = environment("ENTROPY_PACKAGED_THEMES_PATH");
    const std::string packaged = set.empty() ? "/usr/share/entropy/desktop/themes" : set, own = home() + "/.config/entropy/themes/";
    if (theme.empty() || theme.starts_with('.') || theme.contains('/') || !wanted() || !quietly({"owe", "warm"}, seconds(10)) || theme_name() == theme) return;
    std::string remembered = text_of(home() + "/.local/state/entropy/theme-backgrounds/" + theme, 4096);
    while (remembered.ends_with('\n')) remembered.pop_back();
    std::string background, name;
    if (!remembered.empty() && folder_of(std::string_view(remembered)) == current_dir() + "/theme/backgrounds") name = base_name(std::string_view(remembered));
    else if (is_file(remembered)) background = remembered;
    else {
        const std::string mine = home() + "/.config/entropy/backgrounds/" + theme;
        std::vector<std::string> names;
        for (const std::string &file : files_in(mine)) names.push_back(mine + "/" + file);
        if (!names.empty()) background = sorted(std::move(names)).front();
        else {
            for (const std::string &from : {entropy_path() + "/themes/" + theme, packaged + "/" + theme, own + theme})
                for (const std::string &file : files_in(from + "/backgrounds"))
                    if (picture(file)) names.push_back(file);
            if (names.empty()) return;
            name = sorted(std::move(names)).front();
        }
    }
    if (!name.empty())
        for (const std::string &from : {own + theme, entropy_path() + "/themes/" + theme, packaged + "/" + theme})
            if (const std::string path = from + "/backgrounds/" + name; is_file(path)) { background = path; break; }
    if (background.empty()) return;
    if (const std::string clip = intro_of(background); !clip.empty()) quietly({"owe", "intro-prepare", clip}, seconds(60));
}

}

int boot_intro(Words words) {
    const std::string command = words.empty() ? std::string() : words[0], second = words.size() > 1 ? words[1] : std::string();
    if (command == "--prepare-theme") return prepare(second), 0;
    auto resolve = [](const std::string &background) {
        const std::string clip = intro_of(background);
        return clip.empty() ? 0 : say(clip);
    };
    if (command == "--resolve-only") return resolve(second);
    // The clip that would play now: none while intros or animations are off.
    if (command == "--resolve-startup" || command == "--resolve-enabled") return wanted() ? resolve(second) : 0;
    if (!command.empty()) return complain("Usage: entropy-theme-bg-boot-intro [--resolve-only [background]|--resolve-enabled [background]|--resolve-startup|--prepare-theme theme]");

    const std::string state = home() + "/.local/state/entropy", marker = state + "/background-intro.session-id";
    if (auto made = make_folders(state); !made) return fail_as(made.error().text);
    {
        auto lock = Lock::take(state + "/background-intro.lock", Deadline(minutes(1)));
        if (!lock) return fail_as(lock.error().text);
        std::string session = environment("ENTROPY_SESSION_ID");
        if (session.empty()) session = environment("HYPRLAND_INSTANCE_SIGNATURE");
        if (session.empty()) return 0;
        std::string seen = text_of(marker, 4096);
        while (seen.ends_with('\n')) seen.pop_back();
        if (seen == session) return 0;
        // The shell reads the marker at startup, so it is replaced whole.
        if (auto done = write_file(marker, session + "\n"); !done) return fail_as(done.error().text);
    }
    if (!wanted()) return 0;
    const std::string clip = intro_of("");
    if (clip.empty()) return 0;
    const Deadline deadline(seconds(5));
    while (!quietly({"owe", "status"}, seconds(1))) {
        if (deadline.over()) return 0;
        std::this_thread::sleep_for(milliseconds(200));
    }
    if (deadline.over()) return 0;
    // A choice made while OWE was starting no longer permits this clip.
    if (!is_file(toggle_file()) && clip == intro_of("") && !animations_off()) return through({"owe", "intro", "--start", "first-frame", clip}, minutes(5));
    return 0;
}

}
