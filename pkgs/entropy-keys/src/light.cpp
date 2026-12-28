// Author: etonedemid
// The brightness of screens and keyboards. A backlight is a file of the kernel's, written directly where we may and through logind
// where we may not, as brightnessctl does it. A monitor on a cable is asked over the cable (ddc.cpp), and by ddcutil where that fails.
#include "light.hpp"
#include "dbus.hpp"
#include "ddc.hpp"
#include "keys.hpp"
#include "once.hpp"
#include "pass.hpp"
#include <cmath>
#include <entropy/hypr.hpp>
#include <entropy/lock.hpp>
#include <fnmatch.h>

using namespace entropy;

namespace keys {

std::optional<Step> step_of(std::string_view text) {
    Step out;
    if (text.starts_with('+')) out.way = '+', text.remove_prefix(1);
    else if (text.ends_with('-')) out.way = '-', text.remove_suffix(1);
    if (!text.ends_with('%')) return std::nullopt;
    text.remove_suffix(1);
    if (!all_digits(text) || text.size() > 4 || (text.size() > 1 && text.front() == '0')) return std::nullopt;
    out.percent = number<long>(text).value_or(0);
    return out;
}

namespace {
float exact_percent(long level, long most) { return static_cast<float>(level) / static_cast<float>(most) * 100.0F; }
long rounded(float percent, long most) { return std::lround(percent / 100.0F * static_cast<float>(most)); }
}
long level_of(long percent, long most) { return std::clamp(rounded(static_cast<float>(percent), most), 0L, most); }
long percent_of(long level, long most) { return most > 0 ? std::lround(exact_percent(level, most)) : 0; }
long level_after(const Step &step, long level, long most) {
    if (step.way == '=') return level_of(step.percent, most);
    const long way = step.way == '+' ? 1 : -1;
    long next = rounded(exact_percent(level, most) + static_cast<float>(way * step.percent), most);
    // One that has few levels moves all the same.
    if (next == level && step.percent) next += way;
    return std::clamp(next, 0L, most);
}

std::optional<std::vector<Monitor>> monitors_in(std::string_view text) {
    const auto all = Json::read(text);
    if (!all || all->kind() != Json::Kind::list) return std::nullopt;
    std::vector<Monitor> out;
    for (const auto &one : all->list()) {
        std::string_view model = one["model"].text();
        bool studio = model.contains("StudioDisplay") || model.contains("ProDisplayXDR") || model.contains("Studio XDR");
        out.push_back({.name = std::string(one["name"].text()), .focused = one["focused"].yes(), .apple = one["make"].text() == "Apple Computer Inc" && studio,
            .off = !one["disabled"].no(), .lit = one["dpmsStatus"].yes()});
    }
    return out;
}

Displays displays_in(std::string_view text) {
    Displays out;
    for (std::string_view line : lines(text)) {
        const auto parts = words(line);
        if (parts.size() == 1 && parts[0] == "ddc-require-connector-ddc") out.only_with_ddc = true;
        if (parts.size() != 2 || parts[1].contains('/') || parts[1] == "." || parts[1] == "..") continue;
        if (parts[0] == "backlight-skip") out.skipped.emplace_back(parts[1]);
        if (parts[0] == "backlight-prefer") out.preferred.emplace_back(parts[1]);
    }
    return out;
}

std::optional<long> bus_in(std::string_view detected, std::string_view monitor) {
    std::string_view bus;
    for (std::string_view line : lines(detected)) {
        const auto parts = words(line);
        if (parts.empty()) continue;
        if (line.contains("I2C bus:")) {
            bus = parts.back();
            if (std::size_t at = bus.rfind("/i2c-"); at != std::string_view::npos) bus.remove_prefix(at + 5);
        }
        if (line.contains("DRM connector:")) {
            // "card1-DP-1"
            std::string_view name = parts.back();
            if (std::size_t dash = name.find('-'); name.starts_with("card") && dash != std::string_view::npos && all_digits(name.substr(4, dash - 4))) name.remove_prefix(dash + 1);
            if (name == monitor && !bus.empty()) return all_digits(bus) ? number<long>(bus) : std::nullopt;
            bus = {};
        }
    }
    return std::nullopt;
}

std::optional<Range> range_in(std::string_view answer) {
    // "VCP 10 C 50 100"
    for (std::string_view line : lines(answer)) {
        const auto parts = words(line);
        if (parts.size() < 5 || parts[0] != "VCP" || parts[1] != "10" || parts[2] != "C" || !all_digits(parts[3]) || !all_digits(parts[4])) continue;
        auto now = number<long>(parts[3]), most = number<long>(parts[4]);
        if (now && most && *most > 0 && *most < 1'000'000 && *now < 1'000'000) return Range{*now, *most};
    }
    return std::nullopt;
}

namespace {

using List = std::vector<std::string>;

constexpr std::string_view backlights = "/sys/class/backlight", leds = "/sys/class/leds";

// -- a light of the kernel's

struct Light {
    std::string kind, name;
    long now = 0, most = 0;
    [[nodiscard]] std::string file(std::string_view what) const { return "/sys/class/" + kind + "/" + name + "/" + std::string(what); }
    [[nodiscard]] long percent() const { return percent_of(now, most); }
};
std::optional<long> level_in(const std::string &file) {
    const std::string text = text_of(file, 64);
    auto value = number<long>(trim(text));
    return value && *value >= 0 && *value < 1L << 31U ? value : std::nullopt;
}
std::optional<Light> light(std::string kind, std::string name) {
    Light out{.kind = std::move(kind), .name = std::move(name)};
    auto now = level_in(out.file("brightness")), most = level_in(out.file("max_brightness"));
    if (!now || !most || *most <= 0) return std::nullopt;
    out.now = *now, out.most = *most;
    return out;
}
Result<> set(Light &light, long level) {
    level = std::clamp(level, 0L, light.most);
    const std::string file = light.file("brightness");
    if (::access(file.c_str(), W_OK) == 0) {
        Fd fd(open_raw(AT_FDCWD, file, O_WRONLY | O_TRUNC | O_NOCTTY));
        if (!fd) return failed(errno, "cannot open", file);
        if (auto done = write_all(fd, std::to_string(level), file); !done) return done;
        light.now = level;
        return {};
    }
    // The file is root's. logind writes it for whoever sits at the computer.
    Deadline deadline(std::chrono::seconds(5));
    std::string address = environment("DBUS_SYSTEM_BUS_ADDRESS");
    auto bus = Bus::open(address.empty() ? "/run/dbus/system_bus_socket" : Bus::socket_of(address), deadline);
    if (!bus) return std::unexpected(std::move(bus.error()));
    Packer body;
    body.text(light.kind), body.text(light.name), body.number(static_cast<std::uint32_t>(level));
    auto answer = bus->call({.to = "org.freedesktop.login1", .path = "/org/freedesktop/login1/session/auto", .interface = "org.freedesktop.login1.Session",
        .member = "SetBrightness", .signature = "ssu", .body = body.all()}, deadline);
    if (!answer) return std::unexpected(std::move(answer.error()));
    if (answer->type == 3) return fail("logind does not set the brightness of " + light.name + ": " + answer->error);
    light.now = level;
    return {};
}

Displays platform() {
    const std::string text = text_of("/usr/share/entropy-platform/displays.conf", text_limit);
    return displays_in(text);
}

// The panel's own backlight among those that the kernel has: "" when there is none.
std::string panel() {
    const std::string folder = or_else("ENTROPY_BACKLIGHT_PATH", backlights);
    const auto rules = platform();
    auto usable = [&](const std::string &name) {
        // The Touch Bar of a Mac has one too, which never drives the screen.
        return name != "appletb_backlight" && exists(folder + "/" + name)
            && std::ranges::none_of(rules.skipped, [&](const std::string &skip) { return ::fnmatch(skip.c_str(), name.c_str(), FNM_EXTMATCH) == 0; });
    };
    const auto all = names_in(folder);
    // gmux first: it is there only when the kernel has picked it. Then the platform's wishes, the graphics cards', ACPI's.
    List order{"gmux_backlight"};
    order.insert(order.end(), rules.preferred.begin(), rules.preferred.end());
    std::ranges::copy_if(all, std::back_inserter(order), [](const std::string &name) { return name.starts_with("amdgpu_bl"); });
    order.emplace_back("intel_backlight");
    std::ranges::copy_if(all, std::back_inserter(order), [](const std::string &name) { return name.starts_with("acpi_video"); });
    order.insert(order.end(), all.begin(), all.end());
    auto at = std::ranges::find_if(order, usable);
    return at == order.end() ? std::string() : *at;
}

// -- a monitor on a cable

long now() { return static_cast<long>(::time(nullptr)); }

class Cable {
    std::string monitor, folder, file;

    // "7 100 1766000000": the bus, its largest value and when that was read. Or "unavailable" and since when.
    struct Known {
        std::string first;
        std::optional<long> second, third;
    };
    [[nodiscard]] Known known() const {
        const std::string text = text_of(file, 4096);
        const auto parts = words(first_line(text));
        auto at = [&](std::size_t i) { return parts.size() > i && all_digits(parts[i]) ? number<long>(parts[i]) : std::nullopt; };
        return {.first = std::string(parts.empty() ? std::string_view() : parts[0]), .second = at(1), .third = parts.size() == 3 ? at(2) : std::nullopt};
    }
    void keep(const std::string &text) const {
        if (make_folders(folder)) (void)write_file(file, text + "\n");
    }
    void forget() const { (void)::unlink(file.c_str()); }
    void unavailable() const { keep("unavailable " + std::to_string(now())); }

    // To look for it takes a second and more. One that has no bus is left alone for a minute.
    [[nodiscard]] std::optional<long> bus() const {
        const Known is = known();
        if (all_digits(is.first)) return number<long>(is.first);
        if (is.first == "unavailable" && is.second && !is.third && now() - *is.second < 60) return std::nullopt;
        forget();
        auto found = ddc::bus_of(monitor);
        if (!found) {
            auto said = run({.words = {"ddcutil", "--skip-ddc-checks", "detect", "--brief"}, .time = std::chrono::seconds(60), .answer = true});
            if (said) found = bus_in(said->text, monitor);
        }
        if (found) keep(std::to_string(*found));
        else unavailable();
        return found;
    }
    struct State {
        long bus = 0;
        Range range;
    };
    // ddcutil knows ways around the faults of many monitors, so it gets a try where ours fails.
    static std::optional<Range> ask(long bus) {
        if (auto said = ddc::read(bus)) return *said;
        else if (said.error() == ddc::Fault::refused) return std::nullopt;
        auto said = run({.words = {"ddcutil", "--bus", std::to_string(bus), "--skip-ddc-checks", "getvcp", "10", "--brief"}, .time = std::chrono::seconds(30), .answer = true});
        return said ? range_in(said->text) : std::nullopt;
    }
    static bool tell(long bus, long level) {
        if (ddc::write(bus, level)) return true;
        auto done = run({.words = {"ddcutil", "--bus", std::to_string(bus), "--skip-ddc-checks", "--noverify", "setvcp", "10", std::to_string(level)}, .time = std::chrono::seconds(30)});
        return done && !done->code;
    }
    [[nodiscard]] std::optional<State> read() const {
        const Known before = known();
        auto number = bus();
        if (!number) return std::nullopt;
        const auto range = ask(*number);
        if (!range) {
            // One that answered before is looked for again next time; any other is left alone for a while.
            if (all_digits(before.first) && before.second) forget();
            else unavailable();
            return std::nullopt;
        }
        keep(std::to_string(*number) + " " + std::to_string(range->most) + " " + std::to_string(now()));
        return State{*number, *range};
    }
    static long percent(const Range &range) { return (range.now * 100 + range.most / 2) / range.most; }
    // What the screen last said, for the screens panel, which does not wait for it (docs/panels.md).
    [[nodiscard]] std::string memory() const { return lock_folder() + "/entropy-brightness/" + monitor; }
    // The level of a moment ago: a held key goes on from it, and need not ask in between.
    [[nodiscard]] std::optional<long> just_now() const {
        const auto is = status(memory());
        const long age = is ? now() - is->st_mtim.tv_sec : -1;
        const std::string text = text_of(memory(), 64);
        const auto level = age >= 0 && age < 2 ? number<long>(trim(text)) : std::nullopt;
        return level && *level >= 0 && *level <= 100 ? level : std::nullopt;
    }
    void remember(long level) const {
        if (make_folders(lock_folder() + "/entropy-brightness")) (void)write_file(memory(), std::to_string(level) + "\n");
    }
public:
    explicit Cable(std::string name) : monitor(std::move(name)), folder(lock_folder() + "/entropy-brightness-display-ddc") {
        std::string plain = monitor;
        for (char &c : plain)
            if (!is_word(c) && c != '.' && c != '-') c = '_';
        file = folder + "/" + plain + ".bus";
    }
    [[nodiscard]] std::optional<long> get() const {
        const std::string before = text_of(memory(), 64);
        auto state = read();
        // Not over a level that was set while the screen answered.
        if (state && text_of(memory(), 64) == before) remember(percent(state->range));
        return state ? std::optional(percent(state->range)) : std::nullopt;
    }
    // The new percentage.
    [[nodiscard]] std::optional<long> set(const Step &step) const {
        long bus = 0, most = 0, target = step.percent;
        const Known is = known();
        auto number = all_digits(is.first) ? entropy::number<long>(is.first) : std::nullopt;
        auto has = step.way == '=' ? std::optional(0L) : just_now();
        // A slider and a held key send many values a second: for these the monitor need not be read each time.
        if (long time = now(); has && number && is.second.value_or(0) > 0 && *is.second < 1'000'000 && is.third && *is.third <= time && time - *is.third < 10) bus = *number, most = *is.second;
        else {
            auto state = read();
            if (!state) return std::nullopt;
            bus = state->bus, most = state->range.most, has = percent(state->range);
        }
        if (step.way == '+') target = *has + (step.percent == 5 && *has < 5 ? 1 : step.percent);
        if (step.way == '-') target = *has - (step.percent == 5 && *has <= 5 ? 1 : step.percent);
        target = std::clamp(target, 1L, 100L);
        if (!tell(bus, (target * most + 50) / 100)) { forget(); return std::nullopt; }
        remember(target);
        return target;
    }
};

bool plain(std::string_view name) { return !name.empty() && std::ranges::all_of(name, [](char c) { return c > ' ' && c < 0x7f; }); }

// -- which of them

bool internal(std::string_view monitor) { return monitor.starts_with("eDP-") || monitor.starts_with("LVDS-") || monitor.starts_with("DSI-"); }

// A platform whose driver has no DDC says so: a search there finds only other things on the bus, slowly.
bool may_have_ddc(const std::string &monitor) {
    if (!platform().only_with_ddc) return true;
    const std::string folder = "/sys/class/drm";
    return std::ranges::any_of(entries(folder), [&](const Entry &entry) {
        return entry.name.starts_with("card") && entry.name.ends_with("-" + monitor) && exists(folder + "/" + entry.name + "/ddc");
    });
}

std::optional<std::vector<Monitor>> monitors() {
    auto said = hyprland_ask("j/monitors");
    return said ? monitors_in(*said) : std::nullopt;
}

int screen(bool on) {
    // The power panel counts how long the screen was on.
    behind([&] { tell_shell({"battery", "screen", on ? "on" : "off"}); });
    if (on) {
        // Not where every screen is lit: right after waking up, another one would make the panel black for a moment.
        const auto all = monitors();
        bool any = false, lit = true;
        for (const auto &one : all.value_or(std::vector<Monitor>()))
            if (!one.off) any = true, lit = lit && one.lit;
        if (any && lit) return 0;
    }
    (void)hyprland_ask(on ? R"(/dispatch hl.dsp.dpms({ action = "enable" }))" : R"(/dispatch hl.dsp.dpms({ action = "disable" }))", std::chrono::seconds(5));
    return 0;
}

// The next step of the key: one percent where it is dark, and never quite to nothing.
Step eased(const Step &step, long now) {
    if (step.way == '+' && step.percent == 5) return {.way = '=', .percent = std::min(now + (now < 5 ? 1 : 5), 100L)};
    if (step.way == '-' && step.percent == 5) return {.way = '=', .percent = std::max(now - (now <= 5 ? 1 : 5), 1L)};
    return step;
}

}

int display_device(Words) {
    std::string name = panel();
    if (name.empty()) return 1;
    print_line(name);
    return 0;
}

int monitor_brightness(Words words) {
    std::string monitor = words.empty() ? "" : words[0], wish = words.size() < 2 ? "" : words[1];
    if (monitor.empty()) return 1;
    auto step = step_of(wish);
    if (!plain(monitor) || (!wish.empty() && !step)) return become_script("brightness-display-ddc", words);
    const Cable cable(monitor);
    auto percent = step ? cable.set(*step) : cable.get();
    if (!percent) return 1;
    print_line(std::to_string(*percent));
    return 0;
}

int display_brightness(Words words) {
    const Words all = words;
    auto script = [&] { return become_script("brightness-display", all); };
    bool quiet = false;
    std::string monitor;
    while (!words.empty() && (words.front() == "--no-osd" || words.front() == "--monitor")) {
        if (words.front() == "--no-osd") { quiet = true, words = words.subspan(1); continue; }
        if (words.size() < 2) return 1;
        monitor = words[1], words = words.subspan(2);
    }
    const std::string wish = words.empty() ? "" : words.front();
    if (hyprland_folder().empty() || !exists(hyprland_folder() + "/.socket.sock") || !environment("ENTROPY_BACKLIGHT_PATH").empty()) return script();
    if (wish == "off" || wish == "on") return screen(wish == "on");
    auto step = step_of(wish);
    if (!words.empty() && !step) return script();

    // A held key comes again before we are done. That one is dropped: waiting, they would go on after the key is up.
    auto lock = step ? only_one(lock_folder() + "/entropy-brightness-display.lock") : std::optional<Fd>(Fd());
    if (!lock) return 0;
    const auto screens = monitors();
    if (!screens) return script();
    if (monitor.empty())
        if (auto at = std::ranges::find_if(*screens, &Monitor::focused); at != screens->end()) monitor = at->name;
    if (!internal(monitor)) {
        // Apple's displays take their brightness over USB: asdcontrol, which wants root.
        if (monitor.empty() || !plain(monitor) || std::ranges::any_of(*screens, [&](const Monitor &one) { return one.apple && one.name == monitor; })) return script();
        // The kernel's backlight is the panel's. A monitor that cannot be asked does not make that one darker.
        if (!may_have_ddc(monitor)) return 1;
        const Cable cable(monitor);
        auto percent = step ? cable.set(*step) : cable.get();
        if (!percent) return 1;
        if (!step) print_line(std::to_string(*percent));
        else if (!quiet) show({.icon = "brightness", .progress = std::to_string(*percent)}, &*lock);
        return 0;
    }
    const std::string device = panel();
    if (device.empty()) return 1;
    auto lamp = light("backlight", device);
    if (!lamp) return script();
    if (!step) { print_line(std::to_string(lamp->percent())); return 0; }
    if (auto done = set(*lamp, level_after(eased(*step, lamp->percent()), lamp->now, lamp->most)); !done) note(done.error().text);
    if (!quiet) show({.icon = "brightness", .progress = std::to_string(lamp->percent())}, &*lock);
    return 0;
}

int keyboard_brightness(Words words) {
    const Words all = words;
    bool quiet = !words.empty() && words.front() == "--no-osd";
    if (quiet) words = words.subspan(1);
    const std::string way = words.empty() || words.front().empty() ? "up" : words.front();
    std::string device;
    for (const auto &name : names_in(std::string(leds)))
        if (name.contains("kbd_backlight") && exists(std::string(leds) + "/" + name)) { device = name; break; }
    if (device.empty()) { note("No keyboard backlight device found"); return 1; }
    auto lamp = light("leds", device);
    if (!lamp) return become_script("brightness-keyboard", all);
    auto change = [&](long level) {
        auto done = set(*lamp, level);
        if (!done) note(done.error().text);
        return done.has_value();
    };

    if (way == "off" || way == "restore") {
        // The level from before the first "off" since the last "restore": the lock screen that goes dark again after waking up must
        // not save its own 0 over it. And dark and light may overlap, so one waits for the other.
        const std::string saved = lock_folder() + "/entropy-brightness-keyboard-" + device;
        auto lock = Lock::take(saved + ".lock", Deadline(std::chrono::seconds(10)));
        if (!lock) { note(lock.error().text); return 1; }
        lamp = light("leds", device);       // it may have changed while we waited
        if (!lamp) return 1;
        auto is = status(saved);
        if (way == "off") {
            // Never dark without a record of what to go back to.
            bool kept = is && is->st_size > 0;
            if (!kept) {
                auto done = write_file(saved, std::to_string(lamp->now) + "\n");
                if (!done) note(done.error().text);
                kept = done.has_value();
            }
            if (kept) (void)change(0);
        } else if (is && S_ISREG(is->st_mode)) {
            const std::string text = text_of(saved, 64);
            std::string_view level = trim(text);
            if (!all_digits(level) || change(number<long>(level).value_or(lamp->most))) (void)::unlink(saved.c_str());
        }
        return 0;
    }

    // A tenth of what there is; a keyboard with three levels goes up by one.
    const long by = std::max(lamp->most / 10, 1L);
    long level = way == "up" || way == "cycle" ? lamp->now + by : std::max(lamp->now - by, 0L);
    if (level > lamp->most) level = way == "cycle" ? 0 : lamp->most;
    (void)change(level);
    if (!quiet) show({.icon = "keyboard", .progress = std::to_string(level * 100 / lamp->most)});
    return 0;
}

int microphone_light(Words words) {
    constexpr std::string_view name = "platform::micmute";
    if (!exists(std::string(leds) + "/" + std::string(name) + "/brightness")) return 0;
    const std::string wish = words.empty() ? "" : words.front();
    if (wish != "on" && wish != "off") { note("Usage: entropy-brightness-keyboard-mute <on|off>"); return 1; }
    if (auto lamp = light("leds", std::string(name))) (void)set(*lamp, wish == "on" ? 1 : 0);
    return 0;
}

}
