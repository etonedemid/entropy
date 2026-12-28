// Text files open in the chosen editor from every app: the types of entropy-launch-editor.desktop point at it.
#include "picks.hpp"

namespace picks {
namespace {

constexpr std::string_view handler = "entropy-launch-editor.desktop";

// Written through links, as the shell's ">" writes: somebody may keep the list among their own.
bool put(std::string path, std::string_view text) {
    for (int links = 0; links < 40 && entropy::is_link(path); ++links) {
        const std::string to = entropy::link_text(path);
        path = to.starts_with('/') ? to : std::string(entropy::folder_of(path)) + "/" + to;
    }
    // One made read-only stays as it is, as with ">".
    if (entropy::exists(path) && ::access(path.c_str(), W_OK)) {
        note(path + " may not be written to");
        return false;
    }
    const auto done = entropy::write_file(path, text);
    if (!done) note(done.error().text);
    return done.has_value();
}

}

int editor_mimetypes(Words words) {
    Mime mime;
    mime.handler = handler;
    mime.unless_chosen = !words.empty() && words.front() == "--unless-chosen";
    const std::string data = or_else("XDG_DATA_HOME", in_home(".local/share")), config = or_else("XDG_CONFIG_HOME", in_home(".config"));
    const std::string applications = data + "/applications", shipped = desktop_folder() + "/applications/" + mime.handler;

    // The handler itself, for an install that is older than it.
    if (!entropy::is_file(applications + "/" + mime.handler)) {
        const auto text = entropy::read_file(shipped, 1U << 20U);
        auto made = entropy::make_folders(applications);
        if (!text) { note(text.error().text); return 1; }
        if (made) made = entropy::write_file(applications + "/" + mime.handler, *text);
        if (!made) { note(made.error().text); return 1; }
        if (!entropy::program("update-desktop-database").empty()) (void)entropy::run({.words = {"update-desktop-database", applications}, .time = seconds(30), .complain = true});
    }
    const auto desktop = entropy::read_file(shipped, 1U << 20U);
    if (!desktop) { note(desktop.error().text); return 1; }
    const std::string types = mime_types_of(*desktop);
    for (std::string_view line : entropy::lines(types)) mime.types.emplace_back(line);
    const std::string aliases = entropy::text_of("/usr/share/mime/aliases", 4U << 20U);
    for (std::string_view line : entropy::lines(aliases)) {
        const auto parts = entropy::words(line);
        if (!parts.empty()) mime.aliases.emplace_back(parts[0], parts.size() > 1 ? parts[1] : std::string_view());
    }

    const std::string list = config + "/mimeapps.list";
    if (auto made = entropy::make_folders(config); !made) { note(made.error().text); return 1; }
    std::string now = "[Default Applications]\n";
    if (entropy::is_file(list)) {
        auto read = entropy::read_file(list, 4U << 20U);
        if (!read) { note(read.error().text); return 1; }
        now = std::move(*read);
    }
    // GLib also reads a header with spaces around it, or a list with CRLF ends.
    std::string plain = now;
    std::erase(plain, '\r');
    const auto lines = entropy::lines(plain);
    if (std::ranges::none_of(lines, [](std::string_view line) { return entropy::trim(line) == "[Default Applications]"; })) now += "\n[Default Applications]\n";

    // The older list counts too, for a type ~/.config does not set: a line here would hide what was chosen there.
    const std::string older = applications + "/mimeapps.list";
    if (!put(list, chomp(mime_list(mime, entropy::is_file(older) ? entropy::text_of(older, 4U << 20U) : std::string(), now)) + "\n")) return 1;

    // Apps read the desktop's own list first: picking an editor clears the text types there.
    const std::string desktops = config + "/hyprland-mimeapps.list";
    const auto a = entropy::status(desktops), b = entropy::status(list);
    if (mime.unless_chosen || !a || !S_ISREG(a->st_mode) || (b && a->st_dev == b->st_dev && a->st_ino == b->st_ino)) return 0;
    const auto theirs = entropy::read_file(desktops, 4U << 20U);
    if (!theirs) { note(theirs.error().text); return 1; }
    return put(desktops, chomp(mime_cleared(mime, *theirs)) + "\n") ? 0 : 1;
}

}
