// Author: etonedemid
// Reminders: a timer of the user's systemd for each, and its words in a file until it fires.
#include "panels.hpp"
#include <entropy/json.hpp>
#include <entropy/lock.hpp>
#include <entropy/shell.hpp>
#include <ctime>

using namespace entropy;

namespace panels {
namespace {

std::string message_folder() { return runtime_folder() + "/entropy-reminders"; }
void refresh_indicator() {
    Shell shell;
    (void)shell.call({"entropy.indicators", "refresh"});
}
std::string clock_of(std::time_t when, const char *format) {
    std::tm local{};
    ::localtime_r(&when, &local);
    std::array<char, 32> out{};
    return std::string(out.data(), std::strftime(out.data(), out.size(), format, &local));
}

struct Timer {
    std::string unit;       // without ".timer"
    long next = 0;          // seconds since 1970
};
std::vector<Timer> timers(long now) {
    // systemd keeps a file for every timer of this kind, so none there means none, and there is nothing to ask.
    const std::string units = runtime_folder() + "/systemd/transient";
    if (is_folder(units) && std::ranges::none_of(entries(units), [](const Entry &e) { return e.name.starts_with("entropy-reminder-") && e.name.ends_with(".timer"); })) return {};
    const auto listed = ask({"systemctl", "--user", "list-timers", "--all", "--output=json", "entropy-reminder-*.timer"});
    const auto all = listed ? Json::parse(listed->text) : std::nullopt;
    std::vector<Timer> out;
    if (!all || all->type != Json::Array) return out;
    for (const Json &one : all->items) {
        if (!one["unit"].is_string() || one["next"].type != Json::Number) continue;
        const long next = one["next"].integer() / 1000000;
        std::string unit = one["unit"].text;
        if (next <= now || unit.size() > 200 || unit.contains('/') || unit.find_first_of("\t\n") != std::string::npos) continue;
        if (unit.ends_with(".timer")) unit.resize(unit.size() - 6);
        out.push_back({std::move(unit), next});
    }
    return out;
}
// The minutes in "entropy-reminder-30m-1766000000".
std::string minutes_of(std::string_view unit) {
    if (unit.starts_with("entropy-reminder-")) unit.remove_prefix(17);
    return std::string(unit.substr(0, unit.find("m-")));
}
std::string message_of(const std::string &unit) {
    std::string text = text_of(message_folder() + "/" + unit + ".message", 1U << 16U);
    while (text.ends_with('\n')) text.pop_back();
    return text;
}
std::string remaining_of(long seconds) {
    const long minutes = seconds / 60, rest = seconds % 60;
    if (minutes > 0 && rest > 0) return phrase("reminder.durationMinutesSeconds", {std::to_string(minutes), std::to_string(rest)});
    if (minutes > 0) return phrase("battery.durationMinutes", {std::to_string(minutes)});
    return phrase("reminder.durationSeconds", {std::to_string(rest)});
}
std::string counted(long count, const std::string &key, const List &arguments) {
    List words{"entropy-i18n", "--count", std::to_string(count), key};
    words.insert(words.end(), arguments.begin(), arguments.end());
    return said(std::move(words));
}

int show() {
    std::string body;
    const long now = std::time(nullptr);
    for (const Timer &t : timers(now)) {
        std::string message = message_of(t.unit);
        if (message.empty()) message = phrase("reminder.minuteLabel", {minutes_of(t.unit)});
        body += phrase("reminder.inRemaining", {message, remaining_of(t.next - now), clock_of(t.next, "%-H:%M")}) + "\n";
    }
    if (body.empty()) body = phrase("reminder.none");
    else body.pop_back();
    return notify(reminder_glyph, phrase("reminder.upcoming"), body);
}

int show_json() {
    const long now = std::time(nullptr);
    Json reminders = Json::array();
    for (const Timer &t : timers(now)) {
        const std::string digits = minutes_of(t.unit), message = message_of(t.unit);
        const long minutes = all_digits(digits) ? number<long>(digits).value_or(0) : 0;
        Json item = Json::object();
        item.set("unit", Json(t.unit)), item.set("timer", Json(t.unit + ".timer")), item.set("minutes", Json(minutes)), item.set("message", Json(message));
        item.set("label", Json(message.empty() ? phrase("reminder.minuteLabel", {std::to_string(minutes)}) : message));
        item.set("remaining", Json(remaining_of(t.next - now))), item.set("atTime", Json(clock_of(t.next, "%-H:%M")));
        item.set("at", Json(t.next)), item.set("remainingSeconds", Json(t.next - now));
        // jq was given them in this order.
        Json ordered = Json::object();
        for (const char *key : {"unit", "timer", "minutes", "message", "label", "remaining", "remainingSeconds", "at", "atTime"}) ordered.set(key, item[key]);
        reminders.push(std::move(ordered));
    }
    const long count = static_cast<long>(reminders.items.size());
    Json out = Json::object();
    out.set("count", Json(count)), out.set("active", Json(count > 0));
    out.set("tooltip", Json(count > 0 ? counted(count, "reminder.count", {std::to_string(count)}) : phrase("reminder.setTooltip")));
    out.set("reminders", std::move(reminders));
    print_line(out.dump(false, true));
    return 0;
}

int clear() {
    const auto listed = ask({"systemctl", "--user", "list-timers", "--all", "--no-legend", "--no-pager", "entropy-reminder-*.timer"});
    List stop{"systemctl", "--user", "stop"};
    if (listed)
        for (std::string_view line : lines(listed->text))
            if (const auto parts = words(line); parts.size() >= 2) stop.emplace_back(parts[parts.size() - 2]), stop.emplace_back(parts.back());
    if (stop.size() > 3) (void)pass(stop, std::chrono::seconds(30));
    const std::string folder = message_folder();
    for (const auto &entry : entries(folder))
        if (entry.name.starts_with("entropy-reminder-") && entry.name.ends_with(".message")) ::unlink((folder + "/" + entry.name).c_str());
    refresh_indicator();
    return notify(reminder_glyph, phrase("reminder.cleared"));
}

}

int reminder(Words words) {
    constexpr std::string_view usage =
        "Usage: entropy-reminder [-i|--interactive]\n       entropy-reminder <minutes> [message]\n       entropy-reminder show [-j|--json]\n       entropy-reminder clear\n";
    const std::string first = words.empty() ? "" : words.front();
    if (first == "-i" || first == "--interactive") {
        (void)pass({"entropy-shell", "shell", "summon", "entropy.reminders", "{}"});
        return 0;
    }
    if (first == "show" || first == "list") {
        const std::string how = words.size() > 1 ? words[1] : "";
        if (how == "-j" || how == "--json") return show_json();
        if (!how.empty()) { print(usage); return 1; }
        return show() ? 1 : 0;
    }
    if (first == "clear") return clear() ? 1 : 0;

    // "08" is eight: the script counted in octal and stopped there.
    const long minutes = all_digits(first) && first.size() <= 7 ? number<long>(first).value_or(0) : 0;
    if (minutes <= 0) { print(usage); return 1; }
    std::string custom;
    for (std::size_t i = 1; i < words.size(); ++i) custom += (i > 1 ? " " : "") + words[i];
    if (custom.size() > 4096) { note("That reminder is too long"); return 1; }
    const std::string count = std::to_string(minutes);
    const std::string message = custom.empty() ? counted(minutes, "reminder.minutesUp", {first}) : custom;
    const long now = std::time(nullptr);
    const std::string folder = message_folder();
    const std::string confirmation = phrase("reminder.willRemindAt", {clock_of(now + minutes * 60, "%H:%M")});
    std::string title = counted(minutes, "reminder.setForMinutes", {first});
    if (auto made = make_folders(folder); !made) { note(made.error().text); return 1; }
    // Two for as many minutes in one second would have one name, and the second took the first one's words. The name goes on counting.
    auto lock = Lock::take(runtime_folder() + "/entropy-reminders.lock", Deadline(std::chrono::seconds(10)));
    std::string unit, file;
    for (long at = now; unit.empty() || (at < now + 1000 && (exists(file) || exists(runtime_folder() + "/systemd/transient/" + unit + ".timer"))); ++at)
        unit = "entropy-reminder-" + count + "m-" + std::to_string(at), file = folder + "/" + unit + ".message";
    if (!custom.empty()) {
        if (auto done = write_file(file, custom); !done) { note(done.error().text); return 1; }
        title = counted(minutes, "reminder.customInMinutes", {custom, first});
    }
    // The timer starts this program, not a shell. systemd would take a "$5" in the words for a variable
    // of its own.
    if (const int code = pass({"systemd-run", "--user", "--quiet", "--collect", "--expand-environment=no", "--on-active=" + count + "m", "--unit=" + unit,
                               "/usr/lib/entropy/entropy-panels", "reminder-fire", message, file}, std::chrono::seconds(30))) {
        if (!custom.empty()) ::unlink(file.c_str());
        return code;
    }
    if (lock) lock->release();
    refresh_indicator();
    return notify(reminder_glyph, title, confirmation) ? 1 : 0;
}

int reminder_fire(Words words) {
    if (words.empty()) return 1;
    const int code = notify(reminder_glyph, phrase("reminder.title"), words[0]);
    if (words.size() > 1 && words[1].starts_with(message_folder() + "/entropy-reminder-") && words[1].ends_with(".message")) ::unlink(words[1].c_str());
    refresh_indicator();
    return code;
}

}
