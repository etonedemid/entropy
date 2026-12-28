// Author: etonedemid
#include "wallpaper.hpp"
#include "places.hpp"
#include <algorithm>
#include <entropy/hypr.hpp>
#include <entropy/lock.hpp>

using namespace entropy;

namespace theme {
namespace {
constexpr std::array<std::string_view, 6> videos{".mp4", ".m4v", ".mov", ".webm", ".mkv", ".avi"};
constexpr std::array<std::string_view, 6> pictures{".jpg", ".jpeg", ".png", ".gif", ".bmp", ".webp"};
bool ends_in(std::string_view path, const std::array<std::string_view, 6> &ends) {
    std::string name = lower(base_name(path));
    return std::ranges::any_of(ends, [&](std::string_view end) { return name.ends_with(end); });
}
}

bool is_video(std::string_view path) { return ends_in(path, videos); }

std::vector<std::string> wallpapers(const std::vector<std::string> &folders) {
    std::vector<std::string> out;
    for (const auto &folder : folders)
        for (const auto &[name, type] : entries(folder))
            if ((ends_in(name, pictures) || ends_in(name, videos)) && (type == DT_REG || is_file(folder + "/" + name))) out.push_back(folder + "/" + name);
    std::ranges::sort(out, before);
    return out;
}

std::string intro_of(const std::string &wallpaper) {
    std::string file = real_path(wallpaper), name(base_name(file));
    if (!is_file(file) || !ends_in(file, pictures) || lower(file).ends_with(".gif")) return {};
    std::string stem = std::string(folder_of(file)) + "/intros/" + name.substr(0, name.rfind('.'));
    for (std::string_view end : videos)
        if (std::string clip = stem + std::string(end); is_file(clip)) return clip;
    return {};
}
bool intros_on() {
    if (is_file(in_home(".local/state/entropy/toggles/background-intros-off"))) return false;
    return hyprland_ask("j/getoption animations:enabled").value_or("").contains("\"bool\": true");
}

namespace {
// A change of theme moves the wallpaper too, so the two take turns.
Result<Lock> turn() { return Lock::take(runtime("entropy-theme-set.lock"), Deadline(std::chrono::seconds(30))); }

int put_wallpaper(const std::string &path) {
    std::string file = real_path(path);
    if (!is_file(file)) { note("File does not exist: " + (file.empty() ? path : file)); return 1; }
    std::string clip = intro_of(file);
    if (!clip.empty() && !intros_on()) clip.clear();
    // The shell sets the link itself, once nothing on the screen can flash.
    Shell shell;
    if (auto said = shell.call({"shell", "switchBackground", file, clip}); said && *said == "ok") return 0;
    if (auto done = point(current("background"), file); !done) { note(done.error()); return 1; }
    (void)shell.call({"background", "set", file});
    return 0;
}

}

int set_wallpaper(const std::string &path) {
    if (path.empty()) { note("Usage: entropy-theme-bg-set <path-to-media>"); return 1; }
    auto lock = turn();
    if (!lock) { note(lock.error()); return 1; }
    return put_wallpaper(path);
}

int next_wallpaper() {
    // Before it is chosen: a change of theme takes the pictures of the old one away.
    auto lock = turn();
    if (!lock) { note(lock.error()); return 1; }
    std::string name = text_of(current("theme.name"), 4096);
    while (name.ends_with('\n')) name.pop_back();
    auto all = wallpapers({in_home(".config/entropy/backgrounds/" + name), current("theme/backgrounds")});
    if (all.empty()) { no_wallpaper_notice(); return 0; }
    // The shell knows a choice it has not linked yet, so quick presses each go one further.
    Shell shell;
    std::string now = shell.call({"shell", "selectedBackground"}).value_or("");
    if (now.empty()) now = link_text(current("background"));
    auto at = std::ranges::find(all, now);
    return put_wallpaper(at == all.end() || ++at == all.end() ? all.front() : *at);
}

// "2-red-sky.jpg" is Red Sky.
int print_wallpaper() {
    std::string link = current("background"), file = exists(link) ? real_path(link) : link_text(link);
    // One that is gone still has its name, as long as its folder is there.
    if (!is_folder(std::string(folder_of(file)))) file.clear();
    std::string name(base_name(file)), out;
    if (name.empty()) { std::puts("Unknown"); return 0; }
    if (std::size_t dot = name.rfind('.'); dot != std::string::npos && dot + 1 < name.size()) name.resize(dot);
    std::size_t digits = 0;
    while (digits < name.size() && is_digit(name[digits])) ++digits;
    if (digits && digits < name.size() && name[digits] == '-') name.erase(0, digits + 1);
    std::ranges::replace(name, '-', ' ');
    for (std::size_t i = 0; i < name.size(); ++i) out += is_word(name[i]) && (!i || !is_word(name[i - 1])) ? to_upper(name[i]) : name[i];
    std::puts(out.c_str());
    return 0;
}

void no_wallpaper_notice() {
    std::string text = run({.words = {"entropy-i18n", "theme.noBackground"}, .answer = true}).value_or(Answer{}).text;
    while (text.ends_with('\n')) text.pop_back();
    if (!text.empty()) (void)run({.words = {"entropy-notification-send", text, "-t", "2000"}});
}

void warm_thumbnails() {
    std::string name = text_of(current("theme.name"), 4096);
    while (name.ends_with('\n')) name.pop_back();
    std::string theirs = current("theme/backgrounds"), own = in_home(".config/entropy/backgrounds/" + name);
    // entropy-menu-images keeps what it saw last, a line for every file: nothing to do while that is still so.
    std::vector<std::string> now{"v4"};
    for (const auto &folder : {theirs, own}) {
        if (!is_folder(folder)) continue;
        now.push_back(folder);
        for (const auto &[file, type] : entries(folder))
            if (auto s = status(folder + "/" + file); s && S_ISREG(s->st_mode)) {
                std::string part = std::to_string(s->st_mtim.tv_nsec);
                now.push_back(file + ":" + std::to_string(s->st_size) + ":" + std::to_string(s->st_mtim.tv_sec) + "." + std::string(9 - part.size(), '0') + part + "0");
            }
    }
    std::string cache = xdg("XDG_CACHE_HOME", ".cache") + "/entropy/image-selector/" + md5(theirs + "\n" + own), kept = text_of(cache + ".fast-signature");
    std::vector<std::string> had;
    for (std::string_view line : lines(kept))
        if (!line.empty()) had.emplace_back(line);
    std::ranges::sort(had);
    std::ranges::sort(now);
    if (had == now && is_file(cache + ".rows")) return;
    if (auto child = start({.words = {"entropy-theme-bg-cache"}})) child->leave();
}

}
