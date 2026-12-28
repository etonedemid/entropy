// The text menus: choosing from a list, the time zone, the region's formats, sharing with a phone and a drive; and two that wait.
#include "work.hpp"
#include <entropy/shell.hpp>
#include <map>

namespace picks {
namespace {

std::optional<std::string> read_input() {
    auto all = entropy::read_all(entropy::Fd(::fcntl(0, F_DUPFD_CLOEXEC, 3)), text_limit, "the list");
    if (!all) { note(all.error().text); return std::nullopt; }
    return std::move(*all);
}

Json strings(const List &list) {
    Json out = Json::array();
    for (const auto &text : list) out.push(Json(text));
    return out;
}

// jq's `tonumber? // 0 | trunc`
long long whole(const std::string &text) {
    const auto value = Json::parse(text);
    if (!value || value->type != Json::Number) return 0;
    const double n = value->num();
    return std::isfinite(n) && std::fabs(n) < 9e15 ? static_cast<long long>(n) : 0;
}

// entropy-notification-send -g "" WORDS
int say(const List &words) { return pass(with({"entropy-notification-send", "-g", ""}, words)); }

}

int menu_select(Words words) {
    constexpr std::string_view usage = "Usage: entropy-menu-select <prompt> [option...] [-- menu args...]";
    if (words.empty()) { note(usage); return 1; }
    const std::string &prompt = words.front();
    List options, selected;
    std::string width, height, on_change = "[]", change_key;
    bool multiple = false;
    for (std::size_t i = 1; i < words.size(); ++i) {
        if (words[i] != "--") { options.push_back(words[i]); continue; }
        for (++i; i < words.size(); ++i) {
            const std::string &word = words[i];
            if (word == "--multiple") { multiple = true; continue; }
            std::string *into = word == "--on-change" ? &on_change : word == "--change-key" ? &change_key : word == "--width" ? &width
                              : word == "--height" || word == "--maxheight" ? &height : nullptr;
            if (!into && word != "--selected") continue;
            if (++i == words.size()) {
                note("entropy-menu-select: " + word + (word == "--on-change" ? " requires a JSON command array" : " requires a value"));
                return 1;
            }
            if (into) *into = words[i];
            else selected.push_back(words[i]);
        }
    }
    if (options.empty() && !::isatty(0)) {
        auto text = read_input();
        if (!text) return 1;
        for (std::string_view line : entropy::lines(*text)) options.emplace_back(line);
    }
    if (options.empty()) { note(usage); return 1; }

    catch_signals();
    Work work;
    if (!work) return 1;
    const std::string chosen = work.file("selection"), done = work.file("done");
    if (auto made = entropy::write_file(chosen, ""); !made) { note(made.error().text); return 1; }
    auto change = Json::parse(on_change);
    if (!change) { note("entropy-menu-select: --on-change is not JSON: " + on_change); return 2; }

    Json payload = Json::object();
    payload.set("mode", Json("select"));
    payload.set("prompt", Json(prompt));
    payload.set("options", strings(options));
    payload.set("multiple", Json(multiple));
    payload.set("selected", strings(selected));
    payload.set("onChange", std::move(*change));
    payload.set("changeKey", Json(change_key));
    payload.set("selectionFile", Json(chosen));
    payload.set("doneFile", Json(done));
    if (!width.empty()) payload.set("width", Json(whole(width)));
    if (!height.empty()) payload.set("maxHeight", Json(whole(height)));

    if (!entropy::Shell().call({"shell", "summon", "entropy.menu", payload.dump(false, true)}, seconds(10))) return 2;
    if (!until_done(done, milliseconds(20))) return 1;
    const std::string answer = entropy::text_of(chosen);
    if (answer.empty()) return 1;
    print(answer);
    return 0;
}

int menu_timezone(Words) {
    const Said zones = said({"timedatectl", "list-timezones"});
    const Said zone = said({"entropy-menu-select", phrase("timezone.setTitle"), "--", "--width", "520", "--maxheight", "520"}, zones.text + "\n", false, a_day);
    if (zones.code || zone.code) return 1;
    for (const List &step : {List{"sudo", "timedatectl", "set-timezone", zone.text}, List{"entropy-shell", "-q", "entropy.clock", "refresh"}})
        if (const int code = pass(step)) return code;
    return pass({"entropy-notification-send", phrase("timezone.changed", {zone.text})});
}

int menu_region_formats(Words) {
    const Said current = said({"entropy-region-formats"});
    if (current.code) return current.code;
    const std::string same = phrase("region.sameAsLanguage"), locale = said({"entropy-language", "locale"}).text;
    const std::string samples = desktop_folder() + "/default/i18n/format-samples.json";
    auto file = entropy::read_file(samples, text_limit);
    if (!file) { note(file.error().text); return 2; }
    const auto table = Json::parse(*file);
    if (!table || !table->is_object()) { note("entropy-menu-region-formats: " + samples + " is not a table"); return 5; }
    const Json *sample = table->find(locale);

    auto mark = [&](std::string_view code) { return std::string(code == current.text ? "✓" : "\U000f00f0"); };
    std::string rows = mark("default") + '\t' + same + '\t' + (sample && sample->type != Json::Null ? sample->str() : std::string()) + '\n';
    std::map<std::string, std::string> codes;
    const std::string list = said({"entropy-region-formats", "list"}).text;
    for (std::string_view line : entropy::lines(list)) {
        // `read` with a tab in IFS: tabs in a row are one, and none counts at either end.
        auto next = [&] {
            while (line.starts_with('\t')) line.remove_prefix(1);
            const std::string_view field = line.substr(0, line.find('\t'));
            line.remove_prefix(field.size());
            return std::string(field);
        };
        const std::string code = next(), name = next();
        while (line.starts_with('\t')) line.remove_prefix(1);
        while (line.ends_with('\t')) line.remove_suffix(1);
        rows += mark(code) + '\t' + name + '\t' + std::string(line) + '\n';
        codes[name + '\t' + std::string(line)] = code;
    }
    const Said choice = said({"entropy-menu-select", phrase("region.formatsTitle"), "--", "--width", "520", "--maxheight", "520"}, rows, false, a_day);
    if (choice.code) return 0;
    if (choice.text.substr(0, choice.text.find('\t')) == same) return pass({"entropy-region-formats", "default"});
    const auto code = codes.find(choice.text);
    return code == codes.end() || code->second.empty() ? 0 : pass({"entropy-region-formats", code->second});
}

int menu_share(Words words) {
    const std::string mode = words.empty() ? std::string() : words.front();
    if (mode != "clipboard" && mode != "file") { print_line("Usage: entropy-menu-share clipboard|file [path...]"); return 1; }
    const std::string list = said({"kdeconnect-cli", "--list-available", "--id-name-only"}, {}, true).text;
    const auto found = entropy::lines(list);
    if (found.empty()) { say({"no phone in reach", "open KDE Connect on it, in the same network"}); return 1; }
    auto name_of = [](std::string_view line) { const auto space = line.find(' '); return std::string(space == line.npos ? line : line.substr(space + 1)); };
    std::string_view phone = found.front();
    if (found.size() > 1) {
        List ask{"entropy-menu-select", "send to"};
        for (std::string_view one : found) ask.push_back(name_of(one));
        const Said picked = said(ask, {}, true, a_day);
        if (picked.code) return 0;
        const auto at = std::ranges::find_if(found, [&](std::string_view one) { return name_of(one) == picked.text; });
        phone = at == found.end() ? found.back() : *at;     // as the script's loop, which ends on the last
    }
    const std::string id(phone.substr(0, phone.find(' '))), name = name_of(phone);

    if (mode == "clipboard") {
        const Said text = said({"wl-paste", "--no-newline"}, {}, true);
        if (text.code) { say({"the clipboard is empty"}); return 1; }
        const int sent = pass({"kdeconnect-cli", "--device", id, "--share-text", text.text}, true);
        return sent ? sent : say({"clipboard sent", name});
    }
    List files(words.begin() + 1, words.end());
    if (files.empty()) {
        const Said picked = said({"entropy-file-select", "--title", phrase("share.filesTitle"), "--multiple"}, {}, false, a_day);
        if (picked.code > 1) { say({"-u", "critical", phrase("share.couldNot"), phrase("share.chooserClosed")}); return 1; }
        if (picked.text.empty()) return 0;
        for (std::string_view line : entropy::lines(picked.text)) files.emplace_back(line);
    }
    long sent = 0;
    for (const auto &file : files) {
        if (!entropy::is_file(file)) { say({"-u", "critical", phrase("share.couldNot"), phrase("share.pathMissing", {file})}); continue; }
        if (!pass({"kdeconnect-cli", "--device", id, "--share", entropy::real_path(file)}, true)) ++sent;
    }
    return sent ? say({std::to_string(sent) + " sent", name}) : 0;
}

int drive_select(Words words) {
    std::string drives;
    if (words.empty()) {
        const std::string all = said({"lsblk", "-dpno", "NAME"}).text;
        for (std::string_view line : entropy::lines(all))
            for (std::string_view kind : {"sd", "hd", "vd", "nvme", "mmcblk", "xv"})
                if (line.contains("/dev/" + std::string(kind))) { (drives += line) += '\n'; break; }
    } else
        for (const auto &word : words) (drives += drives.empty() ? "" : " ") += word;
    std::string with_info;
    for (std::string_view drive : entropy::lines(drives))
        if (!drive.empty()) with_info += said({"entropy-drive-info", std::string(drive)}).text + '\n';
    const std::string header = phrase("drive.select");
    // It draws on the terminal and reads keys there.
    auto answer = entropy::run({.words = {"gum", "choose", "--header", header}, .time = a_day, .input = with_info.empty() ? "\n" : with_info, .terminal = true, .answer = true, .complain = true});
    if (!answer || answer->code) return 1;
    const std::string picked = chomp(answer->text);
    for (std::string_view line : entropy::lines(picked)) {
        const auto parts = entropy::words(line);
        print_line(parts.empty() ? std::string() : std::string(parts.front()));
    }
    if (picked.empty()) print("\n");
    return 0;
}

int notification_wait(Words words) {
    const std::string given = words.empty() || words.front().empty() ? "10" : words.front();
    auto timeout = entropy::number<long long>(given);
    if (!timeout && entropy::is_digit(given.front())) { note("entropy-notification-wait: " + given + " is not a number of seconds"); return 1; }
    const long long attempts = std::clamp<long long>(timeout.value_or(0), 0, 86400) * 10;
    if (environment("DBUS_SESSION_BUS_ADDRESS").empty()) {
        const std::string runtime = or_else("XDG_RUNTIME_DIR", "/run/user/" + std::to_string(::getuid()));
        const auto bus = entropy::status(runtime + "/bus");
        if (bus && S_ISSOCK(bus->st_mode)) {
            ::unsetenv("DBUS_SESSION_BUS_ADDRESS");
            ::setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
        }
    }
    catch_signals();
    const entropy::Deadline deadline{seconds(std::max<long long>(attempts / 10, 0) * 2 + 5)};
    for (long long left = attempts; left > 0 && !stopped_by && !deadline.over(); --left) {
        if (entropy::Shell().call({"notifications", "ping"})) {
            auto ready = entropy::run({.words = {"busctl", "--user", "call", "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "GetServerInformation"}});
            if (ready && !ready->code) return 0;
        }
        nap(milliseconds(100));
    }
    return 1;
}

// The portal answers on the connection that asked, over D-Bus: a program of its own, with libsystemd (portal/chooser.cpp).
int file_select(Words words) { return become(with({"/usr/lib/entropy/entropy-picks-portal"}, words)); }

}
