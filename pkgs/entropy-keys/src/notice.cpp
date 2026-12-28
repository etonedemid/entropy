// Author: etonedemid
// entropy-notification-send. A text that somebody else wrote stays one text of the message, whatever it looks like, and what a click
// starts comes only from --exec and --action.
#include "dbus.hpp"
#include "json.hpp"
#include "keys.hpp"
#include "pass.hpp"
#include <charconv>

using namespace entropy;

namespace keys {
namespace {

constexpr std::string_view usage =
    "Usage: entropy-notification-send [--app-name <app-name>] [-g <glyph>] [-u <low|normal|critical>] [-i <icon>] [-t <ms>] [-r <id>] [-p] [--transient] [--sticky] "
    "[--image <path-or-uri>] <headline> [description] [--exec <program> [args...] | --action <label> <program> [words...]... [--with <args...>]]";

struct Action {
    std::string label;
    std::vector<std::string> words;
};
struct Notice {
    std::string headline, description, glyph, urgency = "low", app = "entropy-action", icon, image, time = "-1", replaces = "0";
    bool print_number = false, transient = false, sticky = false;
    std::optional<std::vector<std::string>> exec;
    std::vector<Action> actions;
    std::vector<std::string> with;
};

bool is_flag(std::string_view word) { return word == "-p" || word == "--print-id" || word == "--transient" || word == "--sticky"; }
bool takes_value(std::string_view word) {
    for (std::string_view known : {"-g", "--glyph", "-u", "--urgency", "--app-name", "-i", "--icon", "--image", "-r", "--replace-id", "-t", "--expire-time"})
        if (word == known) return true;
    return false;
}

enum class Took : unsigned char { none, some, wrong };
// An option at the front of WORDS, as "--flag value" or "--flag=value".
Took option(Words &words, Notice &out) {
    std::string_view word = words.front();
    if (is_flag(word)) {
        (word == "--transient" ? out.transient : word == "--sticky" ? out.sticky : out.print_number) = true;
        words = words.subspan(1);
        return Took::some;
    }
    std::size_t sign = word.starts_with("--") ? word.find('=', 3) : std::string_view::npos;
    bool joined = sign != std::string_view::npos;
    std::string_view name = word.substr(0, sign);
    if (!takes_value(name)) return Took::none;
    if (!joined && words.size() < 2) { note("Missing value for " + std::string(name)); return Took::wrong; }
    std::string value = joined ? std::string(word.substr(sign + 1)) : words[1];
    if (name == "-g" || name == "--glyph") out.glyph = value;
    else if (name == "-u" || name == "--urgency") out.urgency = value;
    else if (name == "--app-name") out.app = value;
    else if (name == "-i" || name == "--icon") out.icon = value;
    else if (name == "--image") out.image = value;
    else if (name == "-r" || name == "--replace-id") {
        if (!all_digits(value)) { note("Invalid " + std::string(name) + " value (numeric id expected): " + value); return Took::wrong; }
        out.replaces = value;
    } else {
        std::string_view digits = value;
        if (digits.starts_with('-')) digits.remove_prefix(1);
        if (!all_digits(digits)) { note("Invalid " + std::string(name) + " value (milliseconds expected): " + value); return Took::wrong; }
        out.time = value;
    }
    words = words.subspan(joined ? 1 : 2);
    return Took::some;
}
bool known(std::string_view word) {
    std::size_t sign = word.starts_with("--") ? word.find('=') : std::string_view::npos;
    return is_flag(word) || word == "--exec" || word == "--action" || takes_value(word.substr(0, sign));
}

// A whole command in one word would run a program of that name.
bool one_text(std::span<const std::string> words) { return words.size() == 1 && std::ranges::any_of(words.front(), is_space); }

// The code to end with, or nothing when OUT is complete.
std::optional<int> read(Words words, Notice &out) {
    while (!words.empty()) {
        if (words.front() == "-h" || words.front() == "--help") { print_line(std::string(usage)); return 0; }
        auto took = option(words, out);
        if (took == Took::wrong) return 1;
        if (took == Took::none) break;
    }
    if (words.empty()) { note(usage); return 1; }
    out.headline = words.front();
    words = words.subspan(1);
    // The next word is the description, also one like "-50% off". Only an option that we know is not.
    if (!words.empty() && !known(words.front())) out.description = words.front(), words = words.subspan(1);
    while (!words.empty()) {
        if (words.front() == "--exec") {
            out.exec.emplace(words.begin() + 1, words.end());
            break;
        }
        if (words.front() == "--with") {
            out.with.assign(words.begin() + 1, words.end());
            break;
        }
        if (words.front() == "--action") {
            words = words.subspan(1);
            if (words.size() < 2 || words[0].empty() || words[1].empty()) { note("--action needs a label and a command: --action <label> <program> [words...]"); return 1; }
            Action action{.label = words.front(), .words = {}};
            for (words = words.subspan(1); !words.empty() && words.front() != "--action" && words.front() != "--with" && words.front() != "--exec"; words = words.subspan(1)) action.words.push_back(words.front());
            if (one_text(action.words)) {
                note("--action takes the command as separate words, not one quoted string.\nWrite:  --action \"" + action.label + "\" " + action.words.front());
                return 1;
            }
            // A button without a program starts nothing. Without this empty word, what follows --with would be the program.
            if (action.words.empty()) action.words.emplace_back();
            out.actions.push_back(std::move(action));
            continue;
        }
        const std::string &word = words.front();
        auto took = option(words, out);
        if (took == Took::wrong) return 1;
        if (took == Took::none) { note("Unknown option: " + word), note(usage); return 1; }
    }
    if (out.urgency != "low" && out.urgency != "normal" && out.urgency != "critical") { note("Unknown urgency: " + out.urgency + " (use low, normal, or critical)"); return 1; }
    if (out.exec) {
        if (out.exec->empty() || out.exec->front().empty()) { note("--exec needs a command: --exec <program> [args...]"); return 1; }
        if (one_text(*out.exec)) { note("--exec takes the command as separate words, not one quoted string.\nWrite:  --exec " + out.exec->front()); return 1; }
    }
    if (!out.actions.empty()) {
        if (out.exec) { note("--exec and --action cannot be combined: the card click runs the first action."); return 1; }
        if (out.actions.size() > 3) { note("A notification takes at most 3 actions."); return 1; }
    } else if (!out.with.empty()) { note("--with gives arguments to --action; it needs at least one --action before it."); return 1; }
    return std::nullopt;
}

// Notify(name, number, icon, headline, description, actions, hints, time). A hint is a name and a value that says its own kind.
std::string body(const Notice &notice, std::uint32_t replaces, std::int32_t time) {
    Packer out;
    out.text(notice.app), out.number(replaces), out.text(notice.icon), out.text(notice.headline), out.text(notice.description);
    out.number(0);
    out.align(4);
    std::size_t size_at = out.size();
    out.number(0), out.align(8);
    std::size_t begin = out.size();
    auto hint = [&](std::string_view name, std::string_view kind) { out.align(8), out.text(name), out.signature(kind); };
    auto text = [&](std::string_view name, std::string_view value) { hint(name, "s"), out.text(value); };
    hint("urgency", "y"), out.byte(notice.urgency == "low" ? 0 : notice.urgency == "normal" ? 1 : 2);
    if (!notice.glyph.empty()) text("entropy-glyph", notice.glyph);
    if (!notice.image.empty()) text("image-path", notice.image);
    if (notice.transient) hint("transient", "b"), out.number(1);
    if (notice.sticky) hint("entropy-sticky", "b"), out.number(1);
    if (notice.exec) text("entropy-exec-argv", json_list(*notice.exec));
    if (!notice.actions.empty()) {
        std::string all = "[", first;
        for (const auto &action : notice.actions) {
            std::string argv = json_list(with(action.words, notice.with));
            all += (all.size() > 1 ? ",{\"label\":" : "{\"label\":") + json_text(action.label) + ",\"argv\":" + argv + "}";
            if (first.empty()) first = std::move(argv);
        }
        text("entropy-actions", all += ']'), text("entropy-exec-argv", first);
    }
    out.put_size(size_at, out.size() - begin);
    out.number(static_cast<std::uint32_t>(time));
    return out.all();
}

std::string session_bus() {
    std::string address = environment("DBUS_SESSION_BUS_ADDRESS");
    return address.empty() ? session_folder() + "/bus" : Bus::socket_of(address);
}

}

int notice(Words words) {
    Notice wish;
    if (auto code = read(words, wish)) return *code;
    // What busctl alone knows how to read or refuse, and a bus that is no plain socket: the script.
    auto odd = [](std::string_view digits) { return digits.starts_with("0") && digits.size() > 1; };
    auto replaces = number<std::uint32_t>(wish.replaces);
    auto time = number<std::int32_t>(wish.time);
    const std::string_view plain_time = std::string_view(wish.time).substr(wish.time.starts_with('-') ? 1 : 0);
    if (!replaces || !time || odd(wish.replaces) || odd(plain_time)) return become_script("notification-send", words);
    for (const auto *text : {&wish.app, &wish.icon, &wish.headline, &wish.description, &wish.glyph, &wish.image})
        if (!is_utf8(*text)) return become_script("notification-send", words);
    Deadline deadline(std::chrono::seconds(25));        // busctl's
    auto bus = Bus::open(session_bus(), deadline);
    if (!bus) return become_script("notification-send", words);
    auto answer = bus->call({.to = "org.freedesktop.Notifications", .path = "/org/freedesktop/Notifications", .interface = "org.freedesktop.Notifications",
        .member = "Notify", .signature = "susssasa{sv}i", .body = body(wish, *replaces, *time)}, deadline);
    if (!answer) { note("Call failed: " + answer.error().text); return 1; }
    Unpacker in(answer->body);
    if (answer->type == 3) {
        auto why = answer->signature.starts_with('s') ? in.text() : std::nullopt;
        note("Call failed: " + std::string(why && !why->empty() ? *why : std::string_view(answer->error)));
        return 1;
    }
    auto number = answer->signature == "u" ? in.number() : std::nullopt;
    if (wish.print_number) print_line(number ? std::to_string(*number) : std::string());
    return 0;
}

}
