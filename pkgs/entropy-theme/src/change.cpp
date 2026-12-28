// Author: etonedemid
// In the order the eye sees it: the wallpaper fades with the bar and the panels, the terminals follow, the icons, and Hyprland's
// reload brings the title bars and the borders. Programs that read their colors later come after that, behind the caller's back.
#include "change.hpp"
#include "apps.hpp"
#include "colors.hpp"
#include "follow.hpp"
#include "icons.hpp"
#include "places.hpp"
#include "stage.hpp"
#include "templates.hpp"
#include "wallpaper.hpp"
#include <algorithm>
#include <csignal>
#include <ctime>
#include <entropy/hypr.hpp>
#include <entropy/lock.hpp>
#include <entropy/shell.hpp>
#include <sys/time.h>
#include <thread>

using namespace entropy;
using namespace std::chrono_literals;

namespace theme {
namespace {

std::string line_of(const std::string &file) {
    std::string text = text_of(file, 1U << 16U);
    while (text.ends_with('\n')) text.pop_back();
    return text;
}
void rest(std::chrono::milliseconds time) { std::this_thread::sleep_for(time); }

// At most three seconds, while the shell answers PENDING.
void wait_for_intro(Shell &shell, std::string_view pending, const std::vector<std::string> &question) {
    for (Deadline deadline(3s); !deadline.over(); rest(20ms))
        if (auto said = shell.call(question); !said || *said != pending) return;
}

// The person's wallpaper of each theme, so that coming back brings it back.
std::string remembered_file(const std::string &name) {
    return name.empty() || name.contains('/') || name == "." || name == ".." ? std::string() : in_home(".local/state/entropy/theme-backgrounds/" + name);
}
void remember_wallpaper(const std::string &name) {
    std::string file = remembered_file(name), wallpaper = real_path(current("background"));
    if (file.empty() || !is_link(current("background")) || !is_file(wallpaper) || !make_folders(std::string(folder_of(file)))) return;
    if (auto done = write_if_new(file, wallpaper + "\n"); !done) note(done.error());
}

// The wallpaper of theme NAME, whose files lie in FOLDER. The theme chosen again: the next one.
std::string choose_wallpaper(const std::string &folder, const std::string &name, const std::string &previous) {
    auto all = wallpapers({in_home(".config/entropy/backgrounds/" + name), folder + "/backgrounds"});
    if (all.empty()) return {};
    // What is known by its place in the theme in use is looked for in the one that comes.
    auto moved = [&](std::string file) { return folder_of(file) == current("theme/backgrounds") ? folder + "/backgrounds/" + std::string(base_name(file)) : file; };
    if (previous == name) {
        auto at = std::ranges::find(all, moved(link_text(current("background"))));
        return at == all.end() || ++at == all.end() ? all.front() : *at;
    }
    if (std::string file = remembered_file(name); !file.empty())
        if (std::string last = moved(line_of(file)); is_file(last)) return last;
    return all.front();
}

// The two pictures the shell fades between are kept under names of their own: the files move while it reads them.
std::string snapshot(const std::string &picture, const std::string &name) {
    if (!is_file(picture) || is_video(picture)) return {};
    std::string folder = in_home(".cache/entropy/background-transitions");
    std::string_view file = base_name(picture);
    std::string copy = (folder + "/" + name + "-" + std::to_string(::getpid())).append(file.substr(std::min(file.size(), file.rfind('.'))));
    if (!make_folders(folder)) return {};
    (void)::unlink(copy.c_str());
    if (!::link(picture.c_str(), copy.c_str())) return copy;
    auto from = open_file(picture);
    Fd to(open_raw(AT_FDCWD, copy, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW));
    if (from && to && copy_bytes(*from, to, 4ULL << 30U, picture)) return copy;
    (void)::unlink(copy.c_str());
    return {};
}

std::string identity(const std::string &folder) {
    auto s = status(folder);
    return s ? std::to_string(s->st_dev) + ":" + std::to_string(s->st_ino) : std::string();
}

// Nanoseconds since the computer started. It never goes back, unlike the time of day.
std::int64_t moment() {
    timespec now{};
    ::clock_gettime(CLOCK_BOOTTIME, &now);
    return static_cast<std::int64_t>(now.tv_sec) * 1'000'000'000 + now.tv_nsec;
}

class Change {
    std::int64_t asked = moment();
    bool gives_way = false;
    std::string name, previous, colors64, shell64;
    Wishes wishes;
    Shell shell;
    Palette palette;
    std::string next = current("next-theme"), theme = current("theme"), old_folder = current(".theme.old-" + std::to_string(::getpid()));
    std::string generation;             // this change's name, so that what runs later can tell whether it is still the last one

    // The wallpaper
    std::string chosen;                 // where it will be
    std::string old_picture, new_picture, prepared;
    bool snapshots = true, cover = false, has_owe = false;
    std::string clip, token;            // an intro, and the name of one the shell has taken over
    std::optional<Child> clip_ready;
    Fd preparing, reloading;
    std::chrono::steady_clock::time_point faded = std::chrono::steady_clock::now();
    std::vector<std::string> failures;

    std::string picture_now() {
        // An intro that still plays: the frame it is at, not the still it will end in.
        if (has_owe) {
            std::string file = in_home(".cache/entropy/background-transitions/previous-" + std::to_string(::getpid()) + ".ppm");
            auto made = make_folders(std::string(folder_of(file)));
            auto done = run({.words = {"owe", "render", "{\"cmd\":\"snapshot\",\"path\":\"" + file + "\"}"}, .time = 2s});
            if (made && done && !done->code) return file;
        }
        return snapshot(real_path(current("background")), "previous");
    }

    // The theme in use stays as it is, and nothing of the other one is left.
    int give_up(const Error &why) {
        note(why);
        note("The theme was not changed.");
        if (cover) (void)shell.call({"shell", "finishThemeIntro", identity(next)});
        (void)remove_tree(next);
        for (const std::string &picture : {old_picture, new_picture})
            if (!picture.empty()) (void)::unlink(picture.c_str());
        return 1;
    }

    // While the old theme is still there. The shell gets the new picture now and reads it while the rest is made.
    void prepare_wallpaper() {
        std::string staged = choose_wallpaper(next, name, previous);
        if (staged.empty()) return;
        chosen = folder_of(staged) == next + "/backgrounds" ? theme + "/backgrounds/" + std::string(base_name(staged)) : staged;
        if (previous != name || link_text(current("background")) != chosen) clip = intro_of(staged);
        if (!clip.empty() && !intros_on()) clip.clear();
        has_owe = !program("owe").empty();
        if (has_owe && clip.empty()) {
            std::string said = run({.words = {"owe", "status"}, .time = 1s, .answer = true}).value_or(Answer{}).text;
            std::erase_if(said, is_space);
            cover = said.contains("\"intro\":true");
        } else cover = !clip.empty();
        if (cover) {
            old_picture = picture_now();
            if (!clip.empty())
                if (auto child = start({.words = {"owe", "intro-prepare", clip}})) clip_ready.emplace(std::move(*child));
            (void)shell.call({"shell", "prepareThemeIntro", old_picture, identity(next), "", ""});
        } else if (!is_video(chosen) && !is_video(real_path(current("background")))) {
            old_picture = picture_now();
            new_picture = snapshot(staged, "next");
            prepared = chosen;
            if (!new_picture.empty()) preparing = shell.send({"background", "prepare", new_picture});
        } else snapshots = false;
    }

    void color_shell() { (void)shell.call({"shell", "applyTheme", colors64, shell64}); }

    void show_wallpaper() {
        if (chosen.empty() || !is_file(chosen)) chosen = choose_wallpaper(theme, name, previous);
        if (chosen.empty()) {
            no_wallpaper_notice();
            color_shell();
            return;
        }
        if (cover) {
            bool ready = clip_ready && clip_ready->wait(Deadline(5s)).value_or(1) == 0;
            std::string id = identity(theme);
            // With its cover up the shell does the rest: the still, the intro, the new colors, and Hyprland's reload once no video plays.
            if (shell.call({"shell", "prepareThemeIntro", old_picture, id, colors64, shell64})) {
                (void)point(current("background"), chosen);
                if (clip.starts_with(next + "/")) clip.replace(0, next.size(), theme);
                if (shell.call({"shell", "playThemeIntro", id, chosen, clip, ready ? "true" : "false"})) { token = id; return; }
                (void)shell.call({"shell", "finishThemeIntro", id});
            }
        }
        if (prepared != chosen) {
            if (!new_picture.empty()) (void)::unlink(new_picture.c_str());
            new_picture = snapshots ? snapshot(chosen, "next") : std::string();
        }
        if (!shell.call({"background", "themeTransition", old_picture, new_picture.empty() ? chosen : new_picture, chosen, colors64, shell64})) color_shell();
        faded = std::chrono::steady_clock::now();
        if (auto done = point(current("background"), chosen); !done) note(done.error());
    }

    void reload_hyprland() {
        std::string folder = hyprland_folder();
        if (folder.empty()) {
            // From outside the session: hyprctl finds the one that runs, if any.
            if (!entries(runtime("hypr")).empty())
                (void)run({.words = {"entropy-restart-hyprctl"}, .environment = {std::string("ENTROPY_RELOAD_SKIP_REPLACED=") + (wishes.careful_reload ? "1" : "0")}});
            return;
        }
        if (wishes.careful_reload) {
            const std::string lock = text_of(folder + "/hyprland.lock", 4096);
            auto pid = number<int>(first_line(lock));
            if (pid && link_text("/proc/" + std::to_string(*pid) + "/exe").ends_with(" (deleted)")) return;
        }
        if (auto sent = hyprland_send("/reload")) reloading = std::move(*sent);
    }

    [[nodiscard]] bool still_last() const { return generation.empty() || line_of(current("theme.generation")) == generation; }

    // When the last change that is done was asked for. Nowhere without a folder that is gone after a restart.
    static std::string order_file() { return environment("XDG_RUNTIME_DIR").empty() ? std::string() : runtime("entropy-theme-set.asked"); }
    // The kernel gives a free lock to whoever asks at that moment, also when somebody else has waited for it. So a later change can be
    // done before this one, and then this one must not undo it.
    [[nodiscard]] bool overtaken() const {
        const std::string file = order_file();
        auto last = file.empty() ? std::nullopt : number<std::int64_t>(line_of(file));
        return last && *last > asked && *last <= moment();
    }

    void color_programs(const Running &running) {
        // Scripts that have something to do here run side by side, and what is done in this program beside them.
        std::vector<std::pair<std::string, Child>> scripts;
        auto count = [&](const std::string &what, const Result<> &done) {
            if (done) return;
            note(done.error());
            failures.push_back("entropy-theme-set-" + what);
        };
        for (const char *what : {"browser", "splash", "vscode", "obsidian", "keyboard", "hermes", "t3code", "herdr-app"}) {
            if (!has_work(what, palette)) continue;
            auto child = start({.words = {std::string("entropy-theme-set-") + what}, .terminal = wishes.wait, .complain = true});
            if (child) scripts.emplace_back(what, std::move(*child));
            else count(what, std::unexpected(child.error()));
        }
        // A theme without colors has none for them either, and nobody needs to be told at every change.
        if (palette.color("background") && palette.color("foreground")) count("gnome", write_look());
        count("gnome", set_gnome(palette));
        count("qt", set_qt());
        count("pi", set_pi(false));
        count("claude", set_claude(false));
        count("fcitx5", set_fcitx5(false, running));
        if (auto done = write_discord(); !done) note(done.error());
        Deadline deadline(5min);
        for (auto &[what, child] : scripts)
            if (auto code = child.wait(deadline); !code) count(what, fail("entropy-theme-set-" + what + " " + code.error().text));
            else if (*code) failures.push_back("entropy-theme-set-" + what);
    }

    void call_hook() {
        std::string hook = in_home(".config/entropy/hooks/theme-set");
        bool any = is_file(hook) || std::ranges::any_of(entries(hook + ".d"), [&](const Entry &e) { return !e.name.starts_with('.') && !e.name.ends_with(".sample") && is_file(hook + ".d/" + e.name); });
        if (!any) return;
        auto child = start({.words = {"entropy-hook", "theme-set", name}, .terminal = wishes.wait, .complain = true});
        if (!child) { note(child.error()); return; }
        // It is the person's own program: one that takes its time is not stopped.
        if (!child->wait(Deadline(10min))) child->leave();
    }

    void report(const std::string &log) {
        if (failures.empty()) return;
        std::ranges::sort(failures);
        failures.erase(std::ranges::unique(failures).begin(), failures.end());
        std::string names;
        for (const auto &one : failures) names += (names.empty() ? "" : " ") + one;
        note("Theme retint failed: " + names);
        if (wishes.wait) return;
        auto words_of = [](std::vector<std::string> words) {
            words.insert(words.begin(), "entropy-i18n");
            std::string text = run({.words = std::move(words), .answer = true}).value_or(Answer{}).text;
            while (text.ends_with('\n')) text.pop_back();
            return text;
        };
        (void)run({.words = {"entropy-notification-send", "-u", "normal", words_of({"theme.notAppliedEverywhere"}), words_of({"theme.commandsFailed", names, log})}});
    }

public:
    // What is out of use by now, and what changes that were killed have left.
    void sweep() {
        for (const auto &[file, type] : entries(current(""))) {
            std::size_t at = file.rfind(".new-");
            std::string_view pid = at == std::string::npos ? std::string_view() : std::string_view(file).substr(at + 5);
            bool dead = !pid.empty() && !exists("/proc/" + std::string(pid.substr(0, pid.find('-'))));
            if (dead || file.starts_with(".theme.old-")) (void)remove_tree(current(file));
        }
        sweep_icons();
        if (old_picture.empty() && new_picture.empty()) return;
        std::this_thread::sleep_until(faded + 3s);      // the shell may still be reading them
        for (const std::string &picture : {old_picture, new_picture})
            if (!picture.empty()) (void)::unlink(picture.c_str());
    }
    Change(std::string folder, const Wishes &w) : name(std::move(folder)), wishes(w) {}

    // A later change is done already: there is nothing left to do for this one.
    [[nodiscard]] bool gave_way() const { return gives_way; }

    // Everything somebody looks at. 0, or the exit code of a change that did not happen.
    int see() {
        auto lock = Lock::take(runtime("entropy-theme-set.lock"), Deadline(30s));
        if (!lock) { note(lock.error()); return 1; }
        if (wishes.same) {
            if (std::string now = line_of(current("theme.name")); !now.empty()) name = now;     // it may be another one since we asked
        } else if (overtaken()) {
            gives_way = true;
            return 0;
        }
        bool pictures = !wishes.headless && !wishes.keep_wallpaper;
        // A video's frame stands for the screen only after its fade.
        if (pictures) wait_for_intro(shell, "pending", {"shell", "themeIntroBusy"});
        previous = line_of(current("theme.name"));
        remember_wallpaper(previous);

        if (auto gone = remove_tree(next); !gone) { note(gone.error()); return 1; }
        auto staged = stage(name, next);
        if (!staged) return give_up(staged.error());
        if (!staged->ignored.empty()) {
            std::string files;
            for (const auto &file : staged->ignored) files += " " + file;
            note("Ignored in " + user_theme(name) + ":" + files);
            note("A theme installed from a git repo cannot supply Lua, a terminal config, or vscode.json.");
        }
        palette = read_palette(next + "/colors.toml");
        // The icons take as long as everything else together, so they are drawn beside it.
        std::optional<Result<IconSet>> icons;
        std::jthread drawing([&] {
            try { icons.emplace(IconSet::draw(&palette)); } catch (const std::exception &e) { icons.emplace(fail(e.what())); }
        });
        if (pictures) prepare_wallpaper();
        if (auto done = render_theme(next, palette); !done) return give_up(done.error());
        if (cover) wait_for_intro(shell, "loading", {"shell", "themeIntroCoverStatus", identity(next)});
        // Written now, while a full disk can still end this.
        auto named = Beside::of(current("theme.name"));
        if (!named) return give_up(named.error());
        if (auto done = write_all(named->file(), name + "\n", current("theme.name")); !done) return give_up(done.error());

        // The two folders change places. Killed before, the old theme is there, killed after, the new one, and both are whole.
        if (auto done = swap_names(next, theme); !done) return give_up(done.error());
        if (auto done = named->keep(); !done) note(done.error());
        if (std::string file = order_file(); !wishes.same && !file.empty()) (void)write_file(file, std::to_string(asked) + "\n");
        if (is_folder(next)) (void)::rename(next.c_str(), old_folder.c_str());
        timeval now{};
        ::gettimeofday(&now, nullptr);
        std::string part = std::to_string(now.tv_usec);
        generation = std::to_string(::getpid()) + "-" + std::to_string(now.tv_sec) + std::string(6 - std::min<std::size_t>(part.size(), 6), '0') + part;
        if (!write_file(current("theme.generation"), generation + "\n")) generation.clear();
        colors64 = base64(text_of(theme + "/colors.toml", text_limit));
        shell64 = base64(text_of(theme + "/shell.toml", text_limit));

        if (wishes.headless) {
            // Nobody listens yet, but the first login finds a wallpaper and the icons.
            if (!wishes.keep_wallpaper)
                if (std::string first = choose_wallpaper(theme, name, previous); !first.empty()) (void)point(current("background"), first);
        } else if (wishes.keep_wallpaper) color_shell();
        else show_wallpaper();
        drawing.join();
        lock->release();

        // The icons' lock was taken inside the other one, so a later change does all of this after us, never before.
        Terminals terminals;
        if (!wishes.headless) {
            Running running;
            color_foot(running, palette, terminals);
            reload_terminals(running);
            running.signal("btop", SIGUSR2);
            running.signal("opencode", SIGUSR2);
            running.signal("helix", SIGUSR1);
            running.signal("hunk", SIGWINCH);
            color_tmux(running, palette, terminals);
        }
        // Programs that watch a file of the theme, as Qt's do, hear of the change when the old one goes.
        (void)remove_tree(old_folder);
        Result<> put = *icons ? (*icons)->put() : Result<>(std::unexpected((*icons).error()));
        if (!put) {
            note(put.error());
            failures.emplace_back("entropy-theme-set-icons");
        }
        if (!wishes.headless && token.empty()) reload_hyprland();
        return 0;
    }

    // Everything else. DETACHED: nobody watches, so what goes wrong is written down and told.
    void follow(bool detached) {
        std::string log = in_home(".local/state/entropy/theme-set.log");
        if (is_file(in_home(".local/state/entropy/toggles/herdr-theme-sync")))
            if (auto child = start({.words = {"entropy-theme-set-herdr-machines"}, .log = in_home(".local/state/entropy/theme-set-herdr-machines.log")})) child->leave();
        if (!token.empty()) wait_for_intro(shell, "pending", {"shell", "themeIntroStatus", token});
        warm_thumbnails();
        Running running;
        {
            // One change at a time, and none that is no longer the last: an older theme never lands after a newer one.
            auto lock = Lock::take(runtime("entropy-theme-set-retint.lock"), Deadline(6min));
            bool last = lock && still_last();
            if (detached) {
                (void)make_folders(std::string(folder_of(log)));
                Fd to(open_raw(AT_FDCWD, log, O_WRONLY | O_CREAT | O_APPEND | (last ? O_TRUNC : 0)));
                if (to) (void)::dup2(to.get(), 2);
            }
            if (!lock) note(lock.error());
            if (last) color_programs(running);
        }
        call_hook();
        if (still_last()) report(log);
        if (reloading) (void)listen_to(reloading, Deadline(5s));
        running.signal("hunk", SIGWINCH);       // once more, now that its terminal has the new colors
    }
};

// "Tokyo Night" is the folder tokyo-night, unless there is one of exactly that name.
std::string folder_name(std::string_view asked) {
    std::string name;
    while (!asked.empty()) {
        std::size_t end = asked.front() == '<' ? asked.find('>') : std::string_view::npos;
        if (end != std::string_view::npos && end > 1) { asked.remove_prefix(end + 1); continue; }
        name += asked.front();
        asked.remove_prefix(1);
    }
    while (name.ends_with('\n')) name.pop_back();
    if (is_folder(desktop_folder() + "/themes/" + name) || is_folder(user_theme(name))) return name;
    name = lower(name);
    std::ranges::replace(name, ' ', '-');
    return name;
}

}

Wishes wishes_around() {
    auto on = [](const char *variable) { return environment(variable) == "1"; };
    return {.headless = on("ENTROPY_THEME_HEADLESS") || on("ENTROPY_THEME_OFFLINE"), .keep_wallpaper = on("ENTROPY_THEME_SKIP_BACKGROUND"),
        .wait = on("ENTROPY_THEME_WAIT") || ::isatty(0), .careful_reload = on("ENTROPY_RELOAD_SKIP_REPLACED")};
}

int set_theme(const std::string &asked, const Wishes &wishes) {
    if (asked.empty()) { std::puts("Usage: entropy-theme-set <theme-name>"); return 1; }
    std::string name = folder_name(asked);
    if (name.empty() || name.starts_with('.') || name.contains('/')) { std::puts(("Invalid theme name: " + asked).c_str()); return 1; }
    if (!is_folder(desktop_folder() + "/themes/" + name) && !is_folder(user_theme(name))) { std::puts(("Theme '" + name + "' does not exist").c_str()); return 1; }
    if (auto made = make_folders(current("")); !made) { note(made.error()); return 1; }

    Change change(name, wishes);
    if (int code = change.see(); code || change.gave_way()) return code;
    if (wishes.headless) { change.sweep(); return 0; }
    if (wishes.wait) change.follow(false);
    // The rest goes on behind the caller's back.
    std::fflush(nullptr);
    pid_t behind = ::fork();
    if (behind > 0) return 0;
    if (!behind) {
        (void)::setsid();
        Fd nothing(open_raw(AT_FDCWD, "/dev/null", O_RDWR));
        for (int fd : {0, 1, 2}) (void)::dup2(nothing.get(), fd);
    }
    if (!wishes.wait) change.follow(behind == 0);
    change.sweep();
    return 0;
}

int refresh_theme() {
    if (!is_file(current("theme.name"))) return 0;
    Wishes wishes = wishes_around();
    wishes.wait = wishes.keep_wallpaper = wishes.careful_reload = wishes.same = true;
    return set_theme(line_of(current("theme.name")), wishes);
}

}
