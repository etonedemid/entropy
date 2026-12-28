// Author: etonedemid
#include "desk.hpp"
#include "entry.hpp"
#include <algorithm>
#include <array>

using namespace entropy;

namespace desk {

namespace {

constexpr const char *group = "Desktop Entry";

// KDE writes "URL[$e]=...", which GLib does not take: the "[$e]" goes.
std::string without_marks(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    while (!text.empty()) {
        const std::size_t end = std::min(text.find('\n'), text.size() - 1) + 1;
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end);
        std::size_t at = 0;
        while (at < line.size() && (is_digit(line[at]) || is_upper(line[at]) || is_lower(line[at]) || line[at] == '-')) ++at;
        const auto mark = [&](std::size_t from) -> std::size_t {      // how long "[$e]" is there, or 0
            if (!line.substr(from).starts_with("[$")) return 0;
            std::size_t to = from + 2;
            while (to < line.size() && is_lower(line[to])) ++to;
            return to > from + 2 && to < line.size() && line[to] == ']' ? to + 1 - from : 0;
        };
        if (at) {
            std::size_t length = mark(at);
            if (!length && line.substr(at).starts_with("[")) {        // "Name[de][$e]="
                const std::size_t close = line.find_first_of("]$", at + 1);
                if (close != std::string_view::npos && close > at + 1 && line[close] == ']') length = mark(at = close + 1);
            }
            if (length) {
                out += line.substr(0, at);
                line.remove_prefix(at + length);
            }
        }
        out += line;
    }
    return out;
}

}

std::optional<Launcher> Launcher::read(std::string text) {
    text = without_marks(text);
    auto keys = own(g_key_file_new());
    constexpr auto all = static_cast<GKeyFileFlags>(G_KEY_FILE_KEEP_COMMENTS | G_KEY_FILE_KEEP_TRANSLATIONS);
    if (!g_key_file_load_from_data(keys.get(), text.data(), text.size(), all, nullptr)) return std::nullopt;
    Launcher found(std::move(keys));
    const std::string type = found.word("Type");
    if (type != "Application" && type != "Link") return std::nullopt;
    return found;
}

std::optional<Launcher> Launcher::of(const std::string &path) {
    if (!path.ends_with(".desktop") || !is_file(path)) return std::nullopt;
    const auto file = open_file(path);
    if (!file) return std::nullopt;
    std::string text(largest_launcher, '\0');
    std::size_t have = 0;
    while (have < text.size()) {
        const auto room = std::span(text).subspan(have);
        const ssize_t n = ::read(file->get(), room.data(), room.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return std::nullopt;
        if (n == 0) break;
        have += static_cast<std::size_t>(n);
    }
    text.resize(have);
    return read(std::move(text));
}

std::string Launcher::word(const char *name) const { return said(own(g_key_file_get_string(keys.get(), group, name, nullptr))); }
std::string Launcher::local_word(const char *name) const { return said(own(g_key_file_get_locale_string(keys.get(), group, name, nullptr, nullptr))); }

std::string Launcher::address() const {
    std::string url = word("URL");
    replace_all(url, "$HOME", home());
    if (!url.starts_with('/')) return url;
    return said(own(g_file_get_uri(here(url).get())));
}

std::string Launcher::renamed(const std::string &name) const {
    const auto there = own(g_key_file_get_keys(keys.get(), group, nullptr, nullptr));
    const auto names = texts(there.get());
    for (const std::string &language : texts(g_get_language_names()))
        if (std::ranges::contains(names, "Name[" + language + "]")) g_key_file_set_locale_string(keys.get(), group, "Name", language.c_str(), name.c_str());
    g_key_file_set_string(keys.get(), group, "Name", name.c_str());
    if (!word("URL").empty()) g_key_file_set_string(keys.get(), group, "URL", address().c_str());
    gsize size = 0;
    const auto text = own(g_key_file_to_data(keys.get(), &size, nullptr));
    return text ? std::string(text.get(), size) : std::string();
}

Result<bool> trusted(const std::string &path) {
    const std::string ends = real(path);
    const auto is = status(ends);
    if (!is) return why(errno);
    constexpr std::array<std::string_view, 4> systems{"/usr/", "/var/lib/", "/opt/", "/etc/"};
    if (is->st_uid == 0 && std::ranges::any_of(systems, [&](std::string_view s) { return ends.starts_with(s); })) return true;
    return (is->st_mode & S_IXUSR) && (!is_link(path) || ends.starts_with(real(home()) + "/"));
}

bool ours(const std::string &path) {
    const std::string where = real(std::string(folder_of(path)));
    std::vector<std::string> places{desktop(), said(g_get_user_data_dir()) + "/applications"};
    for (const std::string &data : texts(g_get_system_data_dirs())) places.push_back(data + "/applications");
    return std::ranges::any_of(places, [&](const std::string &place) { return !place.empty() && where == real(place); });
}

}
