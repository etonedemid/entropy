// Author: etonedemid
// Screens: what the panel shows, and the changes to scale, mode, turn and place. Every change goes the scripts' way: only what the
// screen offers, only a connector's plain name into Lua, the settings file written whole, and never the last lit screen put out.
#include "panels.hpp"
#include "screens_read.hpp"
#include <algorithm>
#include <entropy/lock.hpp>
#include <entropy/socket.hpp>
#include <format>

using namespace entropy;

namespace panels {
namespace {

std::string monitors_text(bool all) { return hyprland_ask(all ? "j/monitors all" : "j/monitors", std::chrono::seconds(10)).value_or(std::string()); }
std::vector<Screen> enabled_screens() { return screens_in(monitors_text(false)).value_or(std::vector<Screen>()); }
std::optional<std::vector<Screen>> every_screen() { return screens_in(monitors_text(true)); }

std::optional<Screen> target(const std::vector<Screen> &screens, const std::string &name) {
    for (const Screen &s : screens)
        if (name.empty() ? s.focused : s.name == name) return s;
    return std::nullopt;
}
bool evaluate(const std::string &lua) {
    auto said = hyprland_ask("/eval " + lua, std::chrono::seconds(10));
    if (!said) note(said.error().text);
    return said.has_value();
}
std::string with_monitor(Words &words, bool &bad) {
    bad = false;
    if (words.empty() || words.front() != "--monitor") return {};
    if (words.size() < 2 || words[1].empty()) { bad = true; return {}; }
    std::string name = words[1];
    words = words.subspan(2);
    return name;
}
int refuse_name() {
    note("Refusing unsafe monitor name");
    return 1;
}

// -- the saved settings

std::string identity_of(const std::string &output) {
    std::string identity;
    const std::string file = text_of(state_home() + "/entropy/monitors/workspaces", text_limit);
    for (std::string_view line : lines(file)) {
        const std::size_t one = line.find('\t'), two = one == line.npos ? one : line.find('\t', one + 1);
        const std::string_view connector = one == line.npos ? std::string_view() : line.substr(one + 1, two == line.npos ? line.npos : two - one - 1);
        if (connector != output) continue;
        if (two != line.npos) identity = line.substr(two + 1, line.find('\t', two + 1) - two - 1);
        break;
    }
    if (identity.empty())
        for (const Screen &s : every_screen().value_or(std::vector<Screen>()))
            if (s.name == output) identity = s.description;
    if (identity.empty()) identity = output;
    std::ranges::replace(identity, '\t', ' ');
    std::ranges::replace(identity, '\n', ' ');
    return identity;
}

bool save(const std::string &output, const std::string &scale, const std::string &mode, const std::string &place, const std::string &turn) {
    const bool safe = plain_name(output) && is_amount(scale) && (mode.empty() || is_mode(mode)) && (place.empty() || is_place(place))
        && (turn.empty() || (turn.size() == 1 && turn[0] >= '0' && turn[0] <= '7'));
    if (!safe) {
        note("Refusing to save an unsafe monitor setting: " + output + " " + scale + " " + mode + " " + place + " " + turn);
        return false;
    }
    const std::string file = state_home() + "/entropy/monitors/settings", identity = identity_of(output);
    if (auto made = make_folders(std::string(folder_of(file))); !made) { note(made.error().text); return false; }
    // The script had no lock: of two changes at once one was lost.
    auto lock = Lock::take(runtime_folder() + "/entropy-monitor-settings.lock", Deadline(std::chrono::seconds(5)));
    if (lock) {
        // What a save that was killed left there. Ours is alone here while we have the lock.
        const std::string folder(folder_of(file));
        for (const auto &entry : entries(folder))
            if (entry.name.starts_with(".settings.new-")) ::unlink((folder + "/" + entry.name).c_str());
    }
    auto old = read_file(file, text_limit);
    if (!old && old.error().code != ENOENT) { note(old.error().text); return false; }     // better no change than all of them gone
    if (auto done = write_file(file, saved_with(old.value_or(std::string()), identity, mode, place, scale, turn)); !done) { note(done.error().text); return false; }
    // Saving never moves a screen. This only brings GDK_SCALE up to date for programs started from here on.
    (void)hyprland_ask("/eval if o.monitor_settings and o.monitor_settings.update_gdk_scale then o.monitor_settings.update_gdk_scale() end");
    return true;
}

// -- places

constexpr std::string_view layout_usage =
    "Usage: entropy-hyprland-monitor-layout NAME=XxY [NAME=XxY...]\n       entropy-hyprland-monitor-layout --resized NAME OLD_SIZE OLD_SCALE NEW_SIZE NEW_SCALE [MODE [TRANSFORM]]";

struct Resized {
    std::string name{}, scale{}, mode{}, turn{};
};
int place(const std::vector<Screen> &screens, Words wishes, const Resized &resized) {
    if (wishes.empty()) { note(layout_usage); return 1; }
    std::vector<std::pair<std::string, std::string>> places;
    std::string lua;
    for (const std::string &wish : wishes) {
        const std::size_t sign = wish.find('=');
        const std::string name = wish.substr(0, sign), position = sign == std::string::npos ? std::string() : wish.substr(sign + 1);
        if (!plain_name(name) || !is_place(position)) { note(layout_usage); return 1; }
        if (std::ranges::find(screens, name, &Screen::name) == screens.end()) { note("No such monitor: " + name); return 1; }
        places.emplace_back(name, position);
        if (name == resized.name && !resized.mode.empty())
            lua += std::format("hl.monitor({{ output = \"{}\", mode = \"{}\", position = \"{}\", scale = {}{} }}) ", name, resized.mode, position, resized.scale,
                               resized.turn.empty() ? std::string() : ", transform = " + resized.turn);
        else lua += std::format("hl.monitor({{ output = \"{}\", position = \"{}\" }}) ", name, position);
    }
    (void)evaluate(lua);
    bool good = true;
    for (const auto &[name, position] : places) {
        const std::string scale = name == resized.name ? resized.scale : std::ranges::find(screens, name, &Screen::name)->scale_text;
        good = save(name, scale, "", position, "");       // the last one says how it went, as in the script
    }
    return good ? 0 : 1;
}

int resize(const std::string &name, const std::string &old_size, const std::string &old_scale, const std::string &new_size, const std::string &new_scale,
           const std::string &mode, const std::string &turn) {
    const bool good = is_size(old_size) && is_size(new_size) && is_amount(old_scale) && is_amount(new_scale) && (mode.empty() || is_mode(mode))
        && (turn.empty() || (turn.size() == 1 && turn[0] >= '0' && turn[0] <= '7'));
    if (!good) { note(layout_usage); return 1; }
    const auto screens = enabled_screens();
    auto side = [](std::string_view size, bool second) { return number<double>(second ? size.substr(size.find('x') + 1) : size.substr(0, size.find('x'))).value_or(0); };
    const Resize change{name, side(old_size, false), side(old_size, true), number<double>(old_scale).value_or(0), side(new_size, false), side(new_size, true),
                        number<double>(new_scale).value_or(0)};
    const auto wishes = arrangement(screens, change);
    return place(screens, wishes, {name, new_scale, mode, turn});
}

// One screen alone is placed by Hyprland; beside others it keeps its place and they close up around its new size.
// The exit code of it.
int apply(const std::string &name, const std::string &old_size, const std::string &old_scale, const std::string &new_size, const std::string &new_scale,
          const std::string &mode, const std::string &turn) {
    const auto screens = enabled_screens();
    if (std::ranges::any_of(screens, [&](const Screen &s) { return s.name != name; })) return resize(name, old_size, old_scale, new_size, new_scale, mode, turn);
    return evaluate(std::format("hl.monitor({{ output = \"{}\", mode = \"{}\", position = \"auto\", scale = {}{} }})", name, mode, new_scale,
                                turn.empty() ? std::string() : ", transform = " + turn)) ? 0 : 1;
}

// -- scale

// What a change is written down with. The script wrote the whole command lines of the two programs above it into this file, which
// can carry passwords and tokens: only their names are kept now, and the file starts over when it has grown large.
void audit(const std::string &requested, const std::string &monitor, const std::string &current, const std::string &next) {
    const std::string file = state_home() + "/entropy/monitors/scaling";
    if (!make_folders(std::string(folder_of(file)))) return;
    auto name = [](long pid) {
        std::string text = text_of("/proc/" + std::to_string(pid) + "/comm", 256);
        while (text.ends_with('\n')) text.pop_back();
        return text;
    };
    auto parent = [](long pid) {
        const std::string text = text_of("/proc/" + std::to_string(pid) + "/status", 1U << 16U);
        for (std::string_view line : lines(text))
            if (line.starts_with("PPid:")) return number<long>(trim(line.substr(5))).value_or(0);
        return 0L;
    };
    const long up = ::getppid(), top = parent(up);
    std::array<char, 40> when{};
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    ::localtime_r(&now, &local);
    std::string stamp(when.data(), std::strftime(when.data(), when.size(), "%Y-%m-%dT%H:%M:%S%z", &local));
    if (stamp.size() > 2) stamp.insert(stamp.size() - 2, ":");
    const std::string line = std::format("at={}\trequested={}\tcurrent={}\tnew={}\tmonitor={}\tpid={}\tppid={}\tparent={}\tgppid={}\tgrandparent={}\n", stamp,
                                         requested, current, next, monitor, ::getpid(), up, name(up), top, name(top));
    const auto had = status(file);
    Fd fd(open_raw(AT_FDCWD, file, O_WRONLY | O_CREAT | O_APPEND | O_NOCTTY | O_NONBLOCK | (had && had->st_size > (1 << 18) ? O_TRUNC : 0)));
    if (fd) (void)write_all(fd, line, file);
}

int set_scale(const std::string &monitor, const std::string &wanted, const std::string &requested) {
    const auto screen = target(enabled_screens(), monitor);
    if (!screen || !plain_name(screen->name)) return refuse_name();
    const double clean = clean_scale(number<double>(wanted).value_or(0), screen->width, screen->height);
    if (clean <= 0) { note("Cannot tell the size of " + screen->name); return 1; }
    const std::string scale = g6(clean), size = screen->width_text + "x" + screen->height_text, mode = size + "@" + screen->rate_text;
    (void)save(screen->name, scale, "", "", "");
    (void)apply(screen->name, size, screen->scale_text, size, scale, mode, "");      // the script ended with its log, whatever this said
    audit(requested, screen->name, screen->scale_text, scale);
    return 0;
}

// -- the two switches of the built-in display

constexpr std::string_view off_flag = "internal-monitor-disable", mirror_flag = "internal-monitor-mirror";

bool flag(std::string_view name) { return is_file(toggle_file(name)); }
void flag_off(std::string_view name) {
    ::unlink(toggle_file(name).c_str());
    reload_hyprland();
}
bool flag_on(std::string_view name, const std::string &lua) {
    const std::string file = toggle_file(name);
    auto done = make_folders(std::string(folder_of(file)));
    if (done) done = write_file(file, lua);
    if (!done) { note(done.error().text); return false; }
    reload_hyprland();
    return true;
}
void wake() { (void)hyprland_ask(R"(/dispatch hl.dsp.dpms({ action = "enable" }))", std::chrono::seconds(5)); }

std::string laptop(const std::vector<Screen> &all) {
    auto at = std::ranges::find_if(all, [](const Screen &s) { return internal_screen(s.name); });
    return at == all.end() ? std::string() : at->name;
}
// Is a real external screen on? Hyprland stands in a FALLBACK output where there is none, which is not one.
bool external_active(const std::vector<Screen> &all) {
    return std::ranges::any_of(all, [](const Screen &s) { return !internal_screen(s.name) && s.name != "FALLBACK" && !s.disabled; });
}
int usage_of(std::string_view name) {
    note("Usage: " + std::string(name) + " {on|off|toggle|recover}");
    return 1;
}

// -- brightness of screens on a cable: the screen is slow to answer, so what it said is kept.

// NAME holds "70", or "-" for a screen that cannot be asked; NAME.screen says which screen that was. The brightness keys and the slider
// write NAME as well (entropy-keys).
std::string memory_file(const std::string &name) { return runtime_folder() + "/entropy-brightness/" + name; }
// Not kept, but read every time: a built-in screen, which is a file of the kernel's; Apple's displays, which answer over USB to a script
// that writes nothing down.
bool is_kept(const Screen &screen) { return !screen.apple && !internal_screen(screen.name); }
std::optional<std::string> remembered(const Screen &screen) {
    const std::string text = text_of(memory_file(screen.name), 4096), whose = text_of(memory_file(screen.name) + ".screen", 1U << 16U);
    const std::string level(first_line(text));
    if (!whose.empty() && whose != screen.description + "\n") return std::nullopt;
    if (level != "-" && !(all_digits(level) && level.size() <= 3)) return std::nullopt;
    return level;
}
// Which writing of a file this is: every one makes a new file.
struct Mark {
    ino_t file = 0;
    std::pair<time_t, long> when{};
    explicit Mark(const std::string &path) {
        if (const auto is = status(path)) file = is->st_ino, when = {is->st_mtim.tv_sec, is->st_mtim.tv_nsec};
    }
    bool operator==(const Mark &) const = default;
};
// What each says, "" for one that says nothing. All are asked at once: after one another a few would add up to seconds.
std::vector<std::string> ask_screens(const std::vector<Screen> &screens) {
    std::vector<std::optional<Child>> asked;
    for (const Screen &s : screens) {
        auto child = start({.words = {"entropy-brightness-display", "--monitor", s.name}, .answer = true});
        if (child) asked.emplace_back(std::move(*child));
        else asked.emplace_back();
    }
    const Deadline deadline(std::chrono::seconds(90));
    std::vector<std::string> out;
    for (auto &child : asked) {
        std::string &said = out.emplace_back();
        if (!child) continue;
        std::array<char, 256> buffer;
        while (said.size() < 4096 && !said.contains('\n') && ready(child->out, POLLIN, deadline)) {
            const ssize_t n = ::read(child->out.get(), buffer.data(), buffer.size());
            if (n <= 0) break;
            said.append(buffer.data(), static_cast<std::size_t>(n));
        }
        child->out.reset();
        (void)child->wait(deadline);
        said.resize(first_line(said).size());
        if (!all_digits(said) || said.size() > 3) said.clear();
    }
    return out;
}
// Asks those that nothing is known of, or ALL, and keeps what they say.
void learn(const std::vector<Screen> &screens, bool all) {
    if (all ? screens.empty() : std::ranges::all_of(screens, [](const Screen &s) { return remembered(s).has_value(); })) return;
    (void)make_folders(runtime_folder() + "/entropy-brightness");
    timespec now{};
    ::clock_gettime(CLOCK_REALTIME_COARSE, &now);
    const std::pair since{now.tv_sec, now.tv_nsec};
    auto lock = Lock::take(memory_file(".ask.lock"), Deadline(std::chrono::seconds(100)));
    std::vector<Screen> left;
    std::vector<Mark> before;
    for (const Screen &s : screens) {
        Mark mark(memory_file(s.name));
        if (remembered(s) && (!all || mark.when >= since)) continue;      // it was asked or set while we waited
        left.push_back(s), before.push_back(mark);
    }
    const auto said = ask_screens(left);
    for (std::size_t i = 0; i < left.size(); ++i) {
        const std::string file = memory_file(left[i].name);
        // Written meanwhile: a key or the slider changed it after the screen answered us.
        if (Mark(file) == before[i]) (void)write_file(file, (said[i].empty() ? "-" : said[i]) + "\n");
        (void)write_if_new(file + ".screen", left[i].description + "\n");
    }
}

}

int monitor_state(Words words) {
    const std::string mode = words.empty() ? "" : words.front();
    const std::string text = monitors_text(true);
    const auto screens = screens_in(text).value_or(std::vector<Screen>());
    std::vector<Screen> kept, others;
    for (const Screen &s : screens)
        if (!s.disabled && plain_name(s.name)) (is_kept(s) ? kept : others).push_back(s);
    if (mode != "--panel") learn(kept, mode == "--ask");
    const auto said = ask_screens(others);
    std::vector<std::pair<std::string, long>> levels;
    const State state = state_of(screens);
    std::string focused_level;
    auto add = [&](const Screen &s, const std::string &level) {
        if (s.name == state.focused) focused_level = level == "-" ? std::string() : level;
        if (all_digits(level)) levels.emplace_back(s.name, number<long>(level).value_or(0));
    };
    for (const Screen &s : kept) add(s, remembered(s).value_or(std::string()));
    for (std::size_t i = 0; i < others.size(); ++i) add(others[i], said[i]);
    print_line(focused_level);
    print(state.internal + "\n" + state.external + "\n" + state.internal_on + "\n" + state.mirrored + "\n" + state.focused + "\n");
    std::string scale;
    for (const Screen &s : screens)
        if (s.focused && !s.disabled) { scale = g6(s.scale); break; }
    print_line(scale);
    print_line(panel_list(text, levels).value_or(std::string()));
    print_line(flag(mirror_flag) ? "on" : "");
    return 0;
}

int scaling(Words words) {
    constexpr std::string_view usage = "Usage: entropy-hyprland-monitor-scaling [--monitor NAME] [up|down|SCALE]";
    bool bad = false;
    const std::string monitor = with_monitor(words, bad);
    if (bad) { note(usage); return 1; }
    const std::string wish = words.empty() ? "" : words.front();
    if (wish == "-h" || wish == "--help") { print_line(usage); return 0; }
    const auto screen = target(enabled_screens(), monitor);
    if (!screen) { note("No such monitor: " + (monitor.empty() ? std::string("focused") : monitor)); return 1; }
    if (wish.empty()) { print_line(g6(screen->scale)); return 0; }
    if (wish == "up" || wish == "down") {
        const std::string next = scale_step(screen->scale, screen->width, screen->height, wish == "up");
        if (next.empty()) { note("Cannot tell the size of " + screen->name); return 1; }
        return set_scale(monitor, next, wish);
    }
    const auto value = is_amount(wish) ? number<double>(wish) : std::nullopt;
    if (!value || *value < 1 || *value > 4) { note(usage); return 1; }
    return set_scale(monitor, wish, wish);
}

int resolution(Words words) {
    constexpr std::string_view usage = "Usage: entropy-hyprland-monitor-resolution [--monitor NAME] [WIDTHxHEIGHT[@RATE]]";
    bool bad = false;
    const std::string monitor = with_monitor(words, bad);
    if (bad) { note(usage); return 1; }
    const auto screen = target(enabled_screens(), monitor);
    if (!screen) { note("No such monitor: " + (monitor.empty() ? std::string("focused") : monitor)); return 1; }
    const std::string wish = words.empty() ? "" : words.front();
    if (wish.empty()) { print_line(screen->width_text + "x" + screen->height_text); return 0; }
    if (wish == "-h" || wish == "--help") { print_line(usage); return 0; }
    const std::size_t at = wish.find('@');
    const std::string size = wish.substr(0, at), rate = at == std::string::npos ? std::string() : wish.substr(at + 1);
    if (!is_size(size) || (at != std::string::npos && !is_amount(rate))) { note(usage); return 1; }
    if (!plain_name(screen->name)) return refuse_name();
    const auto mode = mode_for(screen->modes, size, rate);      // only what the screen says it can
    if (!mode) { note(screen->name + " does not support " + wish); return 1; }
    const std::size_t x = size.find('x');
    const double clean = clean_scale(screen->scale, number<double>(size.substr(0, x)).value_or(0), number<double>(size.substr(x + 1)).value_or(0));
    if (clean <= 0) { note("Cannot tell the scale of " + screen->name); return 1; }
    const std::string scale = g6(clean);
    (void)save(screen->name, scale, *mode, "", "");
    return apply(screen->name, screen->width_text + "x" + screen->height_text, screen->scale_text, size, scale, *mode, "");
}

int rotate(Words words) {
    constexpr std::string_view usage = "Usage: entropy-hyprland-monitor-rotate [--monitor NAME] [0|90|180|270]";
    bool bad = false;
    const std::string monitor = with_monitor(words, bad);
    if (bad) { note(usage); return 1; }
    const auto screen = target(enabled_screens(), monitor);
    if (!screen) { note("No such monitor: " + (monitor.empty() ? std::string("focused") : monitor)); return 1; }
    const std::string wish = words.empty() ? "" : words.front();
    if (wish.empty()) { print_line(screen->transform < 4 ? std::to_string(screen->transform * 90) : "flipped"); return 0; }
    if (wish == "-h" || wish == "--help") { print_line(usage); return 0; }
    long turn = -1;
    for (long i = 0; i < 4; ++i)
        if (wish == std::to_string(i * 90)) turn = i;
    if (turn < 0) { note(usage); return 1; }
    if (!plain_name(screen->name)) return refuse_name();
    const std::string size = screen->width_text + "x" + screen->height_text, turned = std::to_string(turn);
    (void)save(screen->name, screen->scale_text, "", "", turned);
    // A quarter turn swaps width and height in the layout, which reads the size through the turn that is now.
    const std::string new_size = screen->transform % 2 != turn % 2 ? screen->height_text + "x" + screen->width_text : size;
    return apply(screen->name, size, screen->scale_text, new_size, screen->scale_text, size + "@" + screen->rate_text, turned);
}

int layout(Words words) {
    if (!words.empty() && words.front() == "--resized") {
        if (words.size() < 6 || words.size() > 8) { note(layout_usage); return 1; }
        return resize(words[1], words[2], words[3], words[4], words[5], words.size() > 6 ? words[6] : "", words.size() > 7 ? words[7] : "");
    }
    return place(enabled_screens(), words, {});
}

int persist(Words words) {
    auto word = [&](std::size_t i) { return words.size() > i ? words[i] : std::string(); };
    if (word(0).empty() || word(1).empty()) { note("Usage: entropy-hyprland-monitor-persist OUTPUT SCALE [MODE] [POSITION] [TRANSFORM]"); return 1; }
    return save(word(0), word(1), word(2), word(3), word(4)) ? 0 : 1;
}

int internal(Words words) {
    const std::string wish = words.empty() ? "" : words.front();
    const auto all = every_screen();
    const std::string own = laptop(all.value_or(std::vector<Screen>()));
    auto on = [&] {
        if (flag(off_flag)) {
            flag_off(off_flag);
            (void)notify(monitor_glyph, phrase("monitor.laptopEnabled"));
        }
        wake();
        return 0;
    };
    auto off = [&] {
        auto say = [](const char *key, int code) { (void)notify(monitor_glyph, phrase(key)); return code; };
        if (own.empty()) return say("monitor.noLaptopDisplay", 1);
        if (!plain_name(own)) return say("monitor.unsafeName", 1);
        // Never without another lit screen. Where Hyprland cannot say, there is none.
        if (!all || !external_active(*all)) return say("monitor.onlyDisplay", 1);
        if (!flag(off_flag) && !flag(mirror_flag)) {
            const std::string file = toggle_file(off_flag);
            (void)make_folders(std::string(folder_of(file)));
            if (auto done = write_file(file, std::format("hl.monitor({{ output = \"{}\", disabled = true }})\n", own)); !done) { note(done.error().text); return 1; }
            (void)say("monitor.laptopDisabled", 0);
            reload_hyprland();
        }
        return 0;
    };
    if (wish == "on") return on();
    if (wish == "off") return off();
    if (wish == "toggle") return flag(off_flag) ? on() : off();
    if (wish == "recover") {
        // The watcher of the lid calls this every few seconds: it does nothing unless it brings a screen back.
        if ((all && external_active(*all)) || !flag(off_flag)) return 0;
        flag_off(off_flag);
        wake();
        return 0;
    }
    return usage_of("entropy-hyprland-monitor-internal");
}

int mirror(Words words) {
    const std::string wish = words.empty() ? "" : words.front();
    const auto all = every_screen();
    const std::string own = laptop(all.value_or(std::vector<Screen>()));
    std::vector<std::string> externals;
    for (const Screen &s : enabled_screens())
        if (!internal_screen(s.name)) externals.push_back(s.name);
    auto on = [&] {
        auto say = [](const char *key) { (void)notify(monitor_glyph, phrase(key)); return 1; };
        if (externals.empty()) return say("monitor.noExternalForMirror");
        if (own.empty()) return say("monitor.noLaptopToMirror");
        if (!plain_name(own) || !std::ranges::all_of(externals, plain_name)) return say("monitor.unsafeName");
        flag_off(off_flag);
        if (!flag(mirror_flag)) {
            std::string lua;
            for (const auto &external : externals) lua += std::format("hl.monitor({{ output = \"{}\", mode = \"preferred\", position = \"auto\", scale = 1, mirror = \"{}\" }})\n", external, own);
            if (!flag_on(mirror_flag, lua)) return 1;
        }
        return 0;
    };
    auto off = [&] {
        if (flag(mirror_flag)) flag_off(mirror_flag);
        return 0;
    };
    if (wish == "on") return on();
    if (wish == "off") return off();
    if (wish == "toggle") return flag(mirror_flag) ? off() : on();
    if (wish == "recover") {
        if (!(all && external_active(*all)) && flag(mirror_flag)) flag_off(mirror_flag);
        return 0;
    }
    return usage_of("entropy-hyprland-monitor-internal-mirror");
}

}
