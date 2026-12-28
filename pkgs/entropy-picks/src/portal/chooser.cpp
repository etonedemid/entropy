// entropy-file-select: the desktop's file chooser over the portal. The portal answers with a signal to the connection that asked, so one
// connection is held across the call and the wait. The only part of entropy-picks that needs libsystemd.
#include <algorithm>
#include <array>
#include <chrono>
#include <csignal>
#include <entropy/run.hpp>
#include <memory>
#include <systemd/sd-bus.h>

using entropy::Error;

namespace {

// Callers act on these: nothing picked is a decision, a chooser that never ran is a fault.
constexpr int nothing_picked = 1, chooser_failed = 2;
constexpr auto answer_time = std::chrono::seconds(600);      // a dialog that nobody answers would keep the caller waiting forever

struct Unref {
    void operator()(sd_bus *bus) const { sd_bus_flush_close_unref(bus); }
    void operator()(sd_bus_message *m) const { sd_bus_message_unref(m); }
    void operator()(sd_bus_slot *s) const { sd_bus_slot_unref(s); }
};
template <class T> using Owned = std::unique_ptr<T, Unref>;

struct Answer {
    bool done = false, broken = false;
    std::vector<std::string> uris;
};

void note(std::string_view text) { (void)entropy::write_all(2, "entropy-file-select: " + std::string(text) + "\n", "a note"); }

bool take_uris(sd_bus_message *m, Answer &answer) {
    std::uint32_t code = 0;
    if (sd_bus_message_read(m, "u", &code) < 0 || sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return false;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char *key = nullptr;
        if (sd_bus_message_read(m, "s", &key) < 0 || !key) return false;
        if (std::string_view(key) == "uris" && code == 0) {
            if (sd_bus_message_enter_container(m, 'v', "as") < 0 || sd_bus_message_enter_container(m, 'a', "s") < 0) return false;
            const char *uri = nullptr;
            while (sd_bus_message_read(m, "s", &uri) > 0 && uri && answer.uris.size() < 10000) answer.uris.emplace_back(uri);
            if (sd_bus_message_exit_container(m) < 0 || sd_bus_message_exit_container(m) < 0) return false;
        } else if (sd_bus_message_skip(m, "v") < 0) return false;
        if (sd_bus_message_exit_container(m) < 0) return false;
    }
    return true;
}

int on_response(sd_bus_message *m, void *into, sd_bus_error *) {
    auto &answer = *static_cast<Answer *>(into);
    answer.done = true;
    answer.broken = !take_uris(m, answer);
    return 0;
}

Owned<sd_bus_slot> subscribe(sd_bus *bus, const std::string &path, Answer &answer) {
    sd_bus_slot *slot = nullptr;
    if (sd_bus_match_signal(bus, &slot, "org.freedesktop.portal.Desktop", path.c_str(), "org.freedesktop.portal.Request", "Response", on_response, &answer) < 0) return nullptr;
    return Owned<sd_bus_slot>(slot);
}

// g_filename_from_uri of a file: URI, without a host.
std::optional<std::string> file_of(std::string_view uri) {
    if (!uri.starts_with("file://")) return std::nullopt;
    uri.remove_prefix(7);
    const std::size_t slash = uri.find('/');
    if (slash == uri.npos) return std::nullopt;
    uri.remove_prefix(slash);
    std::string out;
    for (std::size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] != '%') { out += uri[i]; continue; }
        const int high = i + 2 < uri.size() ? entropy::hex_digit(uri[i + 1]) : -1, low = high >= 0 ? entropy::hex_digit(uri[i + 2]) : -1;
        if (low < 0 || (high == 0 && low == 0) || high * 16 + low == '/') return std::nullopt;
        out += static_cast<char>(high * 16 + low);
        i += 2;
    }
    return out;
}

struct Choice {
    std::string title, extensions;
    bool multiple = false, directory = false;
};

int open_request(sd_bus *bus, const Choice &c, const std::string &token, Owned<sd_bus_message> &reply, std::string &why) {
    sd_bus_message *made = nullptr;
    int r = sd_bus_message_new_method_call(bus, &made, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.FileChooser", "OpenFile");
    if (r < 0) return r;
    const Owned<sd_bus_message> call(made);
    auto *m = call.get();
    auto entry = [&](const char *key, const char *type, auto value) {
        return sd_bus_message_append(m, "{sv}", key, type, value) >= 0;
    };
    bool good = sd_bus_message_append(m, "ss", "", c.title.c_str()) >= 0 && sd_bus_message_open_container(m, 'a', "{sv}") >= 0
             && entry("handle_token", "s", token.c_str()) && entry("multiple", "b", static_cast<int>(c.multiple));
    if (good && c.directory) good = entry("directory", "b", 1);
    // Filters name file formats, which a folder chooser has no use for. The chooser's matching knows case, so both.
    std::vector<std::string> patterns;
    std::string label;
    if (!c.directory && !c.extensions.empty()) {
        std::vector<std::string> extensions;
        for (std::string_view one : entropy::words(c.extensions)) {
            while (one.starts_with('.')) one.remove_prefix(1);
            extensions.push_back(entropy::lower(one));
        }
        for (const auto &e : extensions) patterns.push_back("*." + e), label += (label.empty() ? "*." : " *.") + e;
        for (const auto &e : extensions) {
            std::string upper = e;
            for (char &letter : upper) letter = entropy::to_upper(letter);
            patterns.push_back("*." + upper);
        }
        auto filter = [&] {
            bool fine = sd_bus_message_append(m, "s", label.c_str()) >= 0 && sd_bus_message_open_container(m, 'a', "(us)") >= 0;
            for (const auto &p : patterns) fine = fine && sd_bus_message_append(m, "(us)", 0U, p.c_str()) >= 0;
            return fine && sd_bus_message_close_container(m) >= 0;
        };
        auto put = [&](const char *key, bool many) {
            const char *type = many ? "a(sa(us))" : "(sa(us))";
            bool fine = sd_bus_message_open_container(m, 'e', "sv") >= 0 && sd_bus_message_append(m, "s", key) >= 0 && sd_bus_message_open_container(m, 'v', type) >= 0;
            if (many) fine = fine && sd_bus_message_open_container(m, 'a', "(sa(us))") >= 0;
            fine = fine && sd_bus_message_open_container(m, 'r', "sa(us)") >= 0 && filter() && sd_bus_message_close_container(m) >= 0;
            if (many) fine = fine && sd_bus_message_close_container(m) >= 0;
            return fine && sd_bus_message_close_container(m) >= 0 && sd_bus_message_close_container(m) >= 0;
        };
        good = good && put("filters", true) && put("current_filter", false);
    }
    if (!good || sd_bus_message_close_container(m) < 0) return -EINVAL;
    sd_bus_error error{};
    sd_bus_message *got = nullptr;
    r = sd_bus_call(bus, m, 60ULL * 1000000, &error, &got);
    reply.reset(got);
    if (r < 0) why = error.message ? error.message : std::generic_category().message(-r);
    sd_bus_error_free(&error);
    return r;
}

}

int main(int count, char **arguments) {
    std::signal(SIGPIPE, SIG_IGN);
    Choice c;
    bool titled = false;
    const std::span all(arguments, static_cast<std::size_t>(count));
    std::vector<std::string> words;
    for (const char *word : all.subspan(all.empty() ? 0 : 1)) words.emplace_back(word);
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string &word = words[i];
        const std::size_t equals = word.find('=');
        const std::string name = word.substr(0, equals);
        if (name == "--multiple") c.multiple = true;
        else if (name == "--directory") c.directory = true;
        else if (name == "--title" || name == "--extensions") {
            std::string value;
            if (equals != std::string::npos) value = word.substr(equals + 1);
            else if (i + 1 < words.size()) value = words[++i];
            else { note("argument " + name + ": expected one argument"); return chooser_failed; }
            if (name == "--title") c.title = value, titled = true;
            else c.extensions = value;
        } else { note("unknown option " + word); return chooser_failed; }
    }
    if (!titled) {
        const auto phrase = entropy::run({.words = {"entropy-i18n", "files.selectFile"}, .answer = true});
        if (phrase) c.title = phrase->text;
        if (c.title.empty() || c.title == "files.selectFile") c.title = "Select file";
    }

    sd_bus *opened = nullptr;
    if (int r = sd_bus_open_user(&opened); r < 0) { note("cannot reach the session bus: " + std::generic_category().message(-r)); return chooser_failed; }
    const Owned<sd_bus> bus(opened);
    const char *unique = nullptr;
    if (sd_bus_get_unique_name(bus.get(), &unique) < 0 || !unique) { note("the session bus gave no name"); return chooser_failed; }
    // The request's path follows from our name and the token, so it is listened to before asking: a quick answer is not missed.
    std::string sender(std::string_view(unique).substr(1));
    std::ranges::replace(sender, '.', '_');
    const std::string token = "entropy" + std::to_string(::getpid()), predicted = "/org/freedesktop/portal/desktop/request/" + sender + "/" + token;
    Answer answer;
    std::vector<Owned<sd_bus_slot>> slots;
    slots.push_back(subscribe(bus.get(), predicted, answer));
    Owned<sd_bus_message> reply;
    std::string why = "cannot listen for the answer";
    if (!slots.back() || open_request(bus.get(), c, token, reply, why) < 0) { note(why); return chooser_failed; }
    const char *handle = nullptr;
    if (sd_bus_message_read(reply.get(), "o", &handle) < 0 || !handle) { note("the portal named no request"); return chooser_failed; }
    // Portals older than the token answer on a path of their own.
    if (predicted != handle) slots.push_back(subscribe(bus.get(), handle, answer));

    const entropy::Deadline deadline{answer_time};
    while (!answer.done && !deadline.over()) {
        const int r = sd_bus_process(bus.get(), nullptr);
        if (r < 0) { note("the session bus is gone"); return chooser_failed; }
        if (r == 0 && sd_bus_wait(bus.get(), static_cast<std::uint64_t>(deadline.left()) * 1000) < 0 && errno != EINTR) break;
    }
    if (answer.broken) { note("cannot read the portal's answer"); return chooser_failed; }
    std::string out;
    for (const auto &uri : answer.uris) {
        const auto file = file_of(uri);
        if (!file) { note("not a file here: " + uri); return chooser_failed; }
        out += *file + "\n";
    }
    if (!entropy::write_all(1, out, "the answer")) return chooser_failed;
    return answer.uris.empty() ? nothing_picked : 0;
}
