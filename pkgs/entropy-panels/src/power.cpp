// Author: etonedemid
// Power: the profiles of the power daemon and what the battery says, both over the message bus.
#include "battery_read.hpp"
#include "dbus.hpp"
#include "panels.hpp"
#include <cmath>
#include <entropy/shell.hpp>
#include <format>

using namespace entropy;

namespace panels {
namespace {

constexpr std::string_view daemon = "org.freedesktop.UPower.PowerProfiles", daemon_path = "/org/freedesktop/UPower/PowerProfiles";
constexpr std::string_view upower = "org.freedesktop.UPower", upower_path = "/org/freedesktop/UPower";
Deadline patience() { return Deadline(std::chrono::seconds(10)); }

struct Profiles {
    std::vector<std::string> names;
    std::string active;
};
Profiles profiles_of(Bus &bus, const Deadline &deadline) {
    Profiles out;
    const auto all = bus.property(daemon, daemon_path, daemon, "Profiles", deadline);
    const auto active = bus.property(daemon, daemon_path, daemon, "ActiveProfile", deadline);
    if (!all || !active) return out;
    for (const Json &one : all->items) {
        const std::string name = one["Profile"].is_string() ? one["Profile"].text : std::string();
        if (!name.empty() && name.size() < 64 && std::ranges::all_of(name, [](char c) { return is_word(c) || c == '-'; })) out.names.push_back(name);
    }
    out.active = active->str();
    return out;
}

// -- battery

std::string minutes(long count) {
    if (count <= 0) return {};
    if (count < 60) return phrase("battery.durationMinutes", {std::to_string(count)});
    if (count % 60 == 0) return phrase("battery.durationHours", {std::to_string(count / 60)});
    return phrase("battery.durationHoursMinutes", {std::to_string(count / 60), std::to_string(count % 60)});
}
std::string line_of(const std::string &file) {
    std::string text = text_of(file, 4096);
    while (text.ends_with('\n')) text.pop_back();
    return text;
}
std::optional<long> sysfs_number(const std::string &file) {
    const std::string text = line_of(file);
    std::string_view digits = text;
    if (digits.starts_with('-')) digits.remove_prefix(1);
    if (!all_digits(digits)) return std::nullopt;
    return number<long>(text);
}
double value_of(const std::optional<std::string> &text) { return text ? number<double>(*text).value_or(0) : 0; }

}

int profiles_list(Words words) {
    const std::string wish = words.empty() ? "" : words.front();
    if (!wish.empty() && wish != "--active-state") { note("Usage: entropy-powerprofiles-list [--active-state]"); return 1; }
    const Deadline deadline = patience();
    auto bus = Bus::system(deadline);
    if (!bus) return 0;
    const Profiles found = profiles_of(*bus, deadline);
    for (const auto &name : found.names) print_line(wish.empty() ? name : name + "\t" + (name == found.active ? "1" : "0"));
    return 0;
}

int profiles_set(Words words) {
    constexpr std::string_view usage = "Usage: entropy-powerprofiles-set [autodetect|ac|battery] [power-saver|balanced|performance]";
    std::string action = words.empty() || words[0].empty() ? "autodetect" : words[0];
    const std::string requested = words.size() > 1 ? words[1] : "";
    if (words.size() > 2 || (action != "autodetect" && action != "ac" && action != "battery")) { note(usage); return 1; }
    const Deadline deadline = patience();
    auto bus = Bus::system(deadline);
    if (action == "autodetect") {
        const auto on = bus ? bus->property(upower, upower_path, upower, "OnBattery", deadline) : Result<Json>(fail("no bus"));
        action = on && on->type == Json::Bool && on->flag ? "battery" : "ac";
    }
    const Profiles found = bus ? profiles_of(*bus, deadline) : Profiles();
    auto available = [&](const std::string &name) { return std::ranges::find(found.names, name) != found.names.end(); };
    const std::string folder = env_or("ENTROPY_POWERPROFILES_STATE_DIR", state_home() + "/entropy/powerprofiles"), file = folder + "/" + action;
    std::string profile;
    if (!requested.empty()) {
        if (!available(requested)) { note("Power profile is not available: " + requested); return 1; }
        profile = requested;
    } else if (is_file(file)) profile = line_of(file);
    if (profile.empty() || !available(profile)) profile = action == "ac" && available("performance") ? "performance" : "balanced";
    if (!bus) { note("Cannot set the power profile: " + bus.error().text); return 1; }
    Packer body;
    body.text(daemon), body.text("ActiveProfile"), body.signature("s"), body.text(profile);
    if (auto done = bus->call(daemon, daemon_path, "org.freedesktop.DBus.Properties", "Set", "ssv", body.all(), deadline); !done) {
        note("Cannot set the power profile: " + done.error().text);
        return 1;
    }
    Shell shell;
    (void)shell.call({"battery", "refreshPowerProfile"});
    if (!requested.empty()) {
        auto done = make_folders(folder);
        if (done) done = write_file(file, requested + "\n");
        if (!done) { note(done.error().text); return 1; }
    }
    return 0;
}

int profiles_init(Words) { return profiles_set({}); }

int battery_status(Words words) {
    const std::string wish = words.empty() ? "" : words.front();
    if (!wish.empty() && wish != "--shell") { note("Usage: entropy-battery-status [--shell]"); return 2; }
    const bool shell = wish == "--shell";
    const std::string supplies = env_or("ENTROPY_POWER_SUPPLY_PATH", "/sys/class/power_supply"), sleep_folder = env_or("ENTROPY_SLEEP_RUN_DIR", "/run/entropy"),
                      state_folder = env_or("ENTROPY_BATTERY_STATE_DIR", state_home() + "/entropy/battery"),
                      surface = env_or("ENTROPY_SURFACE_BATTERY_DIR", "/run/surface-pro-11-battery");

    // The first battery that powers the machine: a wireless mouse is a battery too.
    const Deadline deadline = patience();
    auto bus = Bus::system(deadline);
    if (!bus) return 0;
    const auto devices = bus->call(upower, upower_path, upower, "EnumerateDevices", "", "", deadline);
    if (!devices || devices->items.empty()) return 0;
    Battery it;
    std::string path;
    for (const Json &device : devices->items.front().items) {
        if (!device.is_string() || !device.text.contains("/battery_")) continue;
        const auto all = bus->properties(upower, device.text, "org.freedesktop.UPower.Device", deadline);
        if (!all) continue;
        if (Battery one = battery_of(*all); one.power_supply) { it = std::move(one), path = device.text; break; }
    }
    if (path.empty()) return 0;

    const std::string battery = supplies + "/" + it.native_path;
    const long percentage = static_cast<long>(value_of(it.percentage));
    const std::string capacity = it.full ? std::to_string(static_cast<long>(value_of(it.full))) : std::string();

    // The kernel's own reading is newer than upower's, which can be tens of seconds old.
    double raw = value_of(it.rate);
    if (const auto micro = sysfs_number(battery + "/power_now")) raw = number<double>(std::format("{:.6g}", static_cast<double>(*micro) / 1e6)).value_or(0);
    else if (const auto amps = sysfs_number(battery + "/current_now"), volts = sysfs_number(battery + "/voltage_now"); amps && volts)
        raw = number<double>(std::format("{:.6g}", static_cast<double>(*amps) * static_cast<double>(*volts) / 1e12)).value_or(0);
    std::string rate = std::format("{:.1f}", std::fabs(raw));
    if (rate.ends_with(".0")) rate.resize(rate.size() - 2);

    const auto sysfs_end = sysfs_number(battery + "/charge_control_end_threshold"), sysfs_start = sysfs_number(battery + "/charge_control_start_threshold");
    const long upower_start = static_cast<long>(value_of(it.start)), upower_end = static_cast<long>(value_of(it.end));
    // The kernel's file is the truth: upower prints defaults of its own even where no limit is on. Of a battery that knows no limit it
    // says "not enabled" too, and that one may have another beside it that does.
    const bool not_enabled = it.has_thresholds && !it.enabled, switched_off = it.supported && not_enabled;
    std::optional<long> start, end;
    if (sysfs_end) {
        if (*sysfs_end > 0 && *sysfs_end < 100) {
            end = sysfs_end;
            if (sysfs_start && *sysfs_start > 0 && *sysfs_start < *end) start = sysfs_start;
        }
    } else if (!not_enabled && it.end && upower_end > 0 && upower_end < 100) {
        end = upower_end;
        if (it.start) start = upower_start;
    }
    const long limit = end.value_or(100);
    auto first_battery = [&](std::string_view name) {
        std::vector<std::string> found;
        for (const auto &entry : entries(supplies, 256))
            if (entry.name.starts_with("BAT") && exists(supplies + "/" + entry.name + "/" + std::string(name))) found.push_back(entry.name);
        std::ranges::sort(found);
        // One whose file is empty or cannot be read leaves the answer to the next.
        for (const auto &one : found)
            if (const std::string text = text_of(supplies + "/" + one + "/" + std::string(name), 4096); !text.empty()) return std::string(first_line(text));
        return std::string();
    };
    if (!sysfs_end && !switched_off) {
        if (!end)
            if (const std::string text = first_battery("charge_control_end_threshold"); all_digits(text))
                if (const long value = number<long>(text).value_or(0); value > 0 && value < 100) end = value;
        if (!start && end)
            if (const std::string text = first_battery("charge_control_start_threshold"); all_digits(text)) start = number<long>(text);
    }

    // Time left is the energy left over the draw shown beside it; charging counts up to the limit.
    double hours = it.hours.value_or(0);
    if (it.energy && it.full && std::fabs(raw) > 0.2)
        hours = it.state == "charging" ? (value_of(it.full) * static_cast<double>(limit) / 100 - value_of(it.energy)) / std::fabs(raw) : value_of(it.energy) / std::fabs(raw);
    const long left = hours > 0 && hours < 1e7 ? static_cast<long>(hours * 60 + 0.5) : 0;
    const std::string time = minutes(left);

    bool online = false;
    for (const auto &entry : entries(supplies, 256))
        if (const std::string one = supplies + "/" + entry.name; line_of(one + "/type") == "Mains" && line_of(one + "/online") == "1") online = true;
    const bool idle = std::fabs(raw) <= 0.2;
    bool holding = false;
    if (online && end) holding = it.state == "pending-charge" || (it.state == "fully-charged" && percentage < 99) || (it.state == "charging" && idle && *end < 99 && percentage >= *end);

    if (shell) {
        print_line("percentage\t" + std::to_string(percentage) + "%");
        print_line("state\t" + (holding ? std::string("holding") : it.state));
        print_line("rate\t" + rate + "W");
        print_line("size\t" + capacity + "Wh");
        print_line("time\t" + time);
        std::string well = health(value_of(it.full), value_of(it.design), value_of(it.capacity));
        if (well.empty()) {
            auto read = [&](const char *one, const char *other) { auto v = sysfs_number(battery + one); return static_cast<double>(v ? *v : sysfs_number(battery + other).value_or(0)); };
            well = health(read("/energy_full", "/charge_full"), read("/energy_full_design", "/charge_full_design"), 0);
        }
        if (!well.empty()) print_line("health\t" + well + "%");
        std::string cycles = line_of(battery + "/cycle_count");
        if (cycles.empty()) cycles = first_battery("cycle_count");
        // The Surface Pro 11's firmware keeps no count; its own controller has it.
        if (cycles.empty() || cycles == "0")
            if (const auto other = sysfs_number(surface + "/cycle-count")) cycles = std::to_string(*other);
        if (!cycles.empty()) print_line("cycles\t" + cycles);
        if (end) print_line("threshold\t" + (start && *start != *end ? std::to_string(*start) + "-" : std::string()) + std::to_string(*end) + "%");
        const bool file = is_file(battery + "/charge_control_end_threshold");
        const bool supported = it.supported || file;
        print_line(std::string("limit_supported\t") + (supported ? "1" : "0"));
        if (supported) {
            const std::string mode = it.supported && !file && !it.end ? "firmware" : "threshold";
            std::string state = "off";
            const bool once = is_file(state_folder + "/top-up-once");
            if ((!sysfs_end && it.has_thresholds && it.enabled) || (end && *end < 100)) state = "on";
            else if (mode == "firmware") {
                const auto now = bus->property(upower, path, "org.freedesktop.UPower.Device", "ChargeThresholdEnabled", deadline);
                if (now && now->type == Json::Bool && now->flag) state = "on";
                else if (once) state = "once";
            } else if (once) state = "once";
            std::string top = it.end ? std::to_string(upower_end) : end ? std::to_string(*end) : "";
            if (top.empty() && mode == "threshold") top = "80";
            print_line("limit_state\t" + state);
            print_line("limit_mode\t" + mode);
            if (!top.empty()) print_line("limit_end\t" + top);
            if (it.start) print_line("limit_start\t" + std::to_string(upower_start));
        }
        // What the last sleep took, as entropy-sleep-stats wrote it.
        const std::string last = text_of(sleep_folder + "/last-sleep", 1U << 16U);
        std::string mode, duration, plugged = "0", share, per_hour, watts, deep;
        auto whole = lines(last);
        if (!whole.empty() && !last.ends_with('\n')) whole.pop_back();      // `read` drops an unended line
        for (std::string_view line : whole) {
            const std::size_t tab = line.find('\t');
            const std::string_view key = line.substr(0, tab);
            const std::string value(tab == line.npos ? std::string_view() : line.substr(tab + 1));
            if (key == "mode") mode = value;
            else if (key == "duration_s") duration = value;
            else if (key == "ac_plugged") plugged = value;
            else if (key == "delta_pct") share = value;
            else if (key == "drain_pct_hr") per_hour = value;
            else if (key == "drain_w") watts = value;
            else if (key == "s0ix_pct") deep = value;
        }
        const long slept = all_digits(duration) && duration.size() < 12 ? number<long>(duration).value_or(0) : 0;
        if (plugged == "0" && slept >= 300)
            if (const std::string how_long = minutes((slept + 30) / 60); !how_long.empty()) {
                print_line("sleep_duration\t" + how_long);
                if (!share.empty()) print_line("sleep_drain_pct\t" + share + "%");
                if (!per_hour.empty()) print_line("sleep_drain_pct_hr\t" + per_hour + "%/h");
                if (!watts.empty()) print_line("sleep_drain_w\t" + watts + "W");
                if (!deep.empty()) print_line("sleep_s0ix\t" + deep + "%");
                if (!mode.empty()) print_line("sleep_mode\t" + mode);
            }
        return 0;
    }

    const bool full = it.state == "fully-charged" || (online && percentage >= 100 && (it.state != "discharging" || idle));
    auto local = [](const std::string &value) { return said({"entropy-i18n", "--number", value}); };
    std::vector<std::string> parts{phrase("battery.statusLabel", {std::to_string(percentage)})};
    if (holding) {
        const std::string label = start && *start != *end ? local(std::to_string(*start)) + "-" + local(std::to_string(*end)) + "%" : local(std::to_string(*end)) + "%";
        parts.push_back(phrase("battery.holdingAt", {label}));
    } else if (full) parts.push_back(phrase("battery.fullyCharged"));
    else if (!time.empty() && it.state == "charging") parts.push_back(phrase("battery.toFull", {time}));
    else if (!time.empty()) parts.push_back(phrase("battery.timeLeft", {time}));
    const std::string size = number<long>(capacity).value_or(0) > 0 ? local(capacity) + "Wh" : std::string();
    // No-break spaces (U+00A0) keep "13.1W / 53Wh" on one line, as the script did.
    if (!holding && !full && !idle) {
        // An arrow up while it fills, down while it drains.
        const std::string draw = std::string(it.state == "charging" ? "\uf062" : "\uf063") + "\u00a0" + local(rate) + "W";
        parts.push_back(size.empty() ? draw : draw + "\u00a0/\u00a0" + size);
    } else if (!size.empty()) parts.push_back(size);
    std::string line = parts.front();
    for (std::size_t i = 1; i < parts.size(); ++i) line += "  \u00b7  " + parts[i];
    print_line(line);
    return 0;
}

}
