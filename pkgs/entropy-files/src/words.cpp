// Author: etonedemid
// Names, addresses and notices: what every part of entropy-files says and is told.
#include "desk.hpp"
#include "g.hpp"
#include <entropy/run.hpp>

using namespace entropy;

namespace desk {

namespace {
// What Python takes for a blank, so that a name typed with one at its end is the same name as before.
bool blank(gunichar c) {
    if (c < 0x80) return (c >= '\t' && c <= '\r') || (c >= 0x1c && c <= ' ');
    const auto type = g_unichar_type(c);
    return c == 0x85 || type == G_UNICODE_SPACE_SEPARATOR || type == G_UNICODE_LINE_SEPARATOR || type == G_UNICODE_PARAGRAPH_SEPARATOR;
}
}

std::vector<std::pair<std::size_t, std::size_t>> pieces(std::string_view text) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    bool inside = false;
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t from = i;
        const long letter = utf8_next(text, i);
        if (letter >= 0 && blank(static_cast<gunichar>(letter))) { inside = false; continue; }
        if (!inside) out.emplace_back(from, i);
        out.back().second = i;
        inside = true;
    }
    return out;
}

Result<std::string> proper(const std::string &typed) {
    const auto words = pieces(typed);
    std::string name = words.empty() ? std::string() : typed.substr(words.front().first, words.back().second - words.front().first);
    if (name.empty() || name == "." || name == ".." || name.contains('/') || name.size() > 255) return fail("a file cannot have this name");
    return name;
}

std::string plain(const std::string &path) {
    std::vector<std::string_view> steps;
    for (std::string_view rest = path; !rest.empty();) {
        const std::string_view step = rest.substr(0, rest.find('/'));
        rest.remove_prefix(std::min(rest.size(), step.size() + 1));
        if (step.empty() || step == ".") continue;
        if (step != "..") steps.push_back(step);
        else if (!steps.empty()) steps.pop_back();
    }
    std::string out;
    for (const auto step : steps) (out += '/') += step;
    return out.empty() ? "/" : out;
}

// As Python's "replace" has it: one mark for each longest beginning of a letter that does not go on.
std::string shown(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (std::size_t i = 0; i < name.size();) {
        const std::size_t from = i;
        if (const long letter = utf8_next(name, i); letter >= 0 && (letter < 0xd800 || letter > 0xdfff)) {
            out += name.substr(from, i - from);
            continue;
        }
        const auto byte = [&](std::size_t at) { return at < name.size() ? static_cast<unsigned char>(name[at]) : 0U; };
        const unsigned first = byte(from), second = byte(from + 1);
        const auto tail = [](unsigned b) { return (b & 0xc0U) == 0x80U; };
        i = from + 1;
        const bool three = first >= 0xe0 && first < 0xf0, four = first >= 0xf0 && first < 0xf5;
        const bool begins = tail(second) && (three || four) && !(first == 0xe0 && second < 0xa0) && !(first == 0xed && second > 0x9f) &&
                            !(first == 0xf0 && second < 0x90) && !(first == 0xf4 && second > 0x8f);
        if (begins) ++i;
        if (begins && four && tail(byte(from + 2))) ++i;
        out += "\xef\xbf\xbd";
    }
    return out;
}

std::string key(const std::string &name) {
    if (json_read::valid_utf8(name)) return name;
    constexpr std::string_view digits = "0123456789ABCDEF", plain = "_.-~/";
    std::string out = "\xef\xbf\xbd";
    for (const char c : name) {
        if (is_digit(c) || is_upper(c) || is_lower(c) || plain.contains(c)) { out += c; continue; }
        const auto byte = static_cast<unsigned char>(c);
        out += {'%', digits.at(byte >> 4U), digits.at(byte & 15U)};
    }
    return out;
}

std::string spoken(const std::string &path) { return json_read::valid_utf8(path) ? path : said(own(g_file_get_uri(here(path).get()))); }

Result<std::string> local(const std::string &path) {
    if (!path.starts_with("file://")) return path;
    const auto plain = own(g_filename_from_uri(path.c_str(), nullptr, nullptr));
    if (!plain) return fail("only files of this computer");
    return said(plain);
}

std::string home() { return said(g_get_home_dir()); }

std::string real(const std::string &path) {
    std::string to = real_path(path);
    return to.empty() ? path : to;
}

std::string desktop() {
    const char *set = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP);
    const std::string path = set ? std::string(set) : home() + "/Desktop";
    return real(path) == real(home()) ? std::string() : path;
}

Result<Placed> placed(const std::string &path) {
    auto folder = Fd(open_raw(AT_FDCWD, std::string(folder_of(path)), O_RDONLY | O_DIRECTORY));
    // One that may be used and not read is enough for all that needs no list of it.
    if (!folder && errno == EACCES) folder = Fd(open_raw(AT_FDCWD, std::string(folder_of(path)), O_PATH | O_DIRECTORY));
    if (!folder) return why(errno);
    return Placed{std::move(folder), std::string(base_name(path))};
}

void print(std::string_view text) { (void)write_all(STDOUT_FILENO, text, "the answer"); }      // whoever asked may be gone

void print_names(const std::vector<std::string> &names) {
    if (names.empty()) return;
    Json out = Json::array();
    for (const auto &name : names) out.push(key(name));
    print(out.dump(true, false));
}

int tell(const Troubles &bad) {
    if (bad.empty()) return 0;
    std::string all, first;
    std::size_t lines = 0;
    for (const Trouble &one : bad) {
        const std::string line = shown(one.name.empty() ? one.text : one.name + ": " + one.text);
        (all += line) += '\n';
        if (++lines <= 4) (first += first.empty() ? "" : "\n") += line;
    }
    if (lines > 4) first += "\n...";
    (void)write_all(STDERR_FILENO, all, "it");
    std::string about = std::to_string(lines) + " files";
    if (lines == 1) about = bad.front().name.empty() ? "Desktop" : shown(bad.front().name), first = shown(bad.front().text);
    if (about.size() > 200) {      // letters, not bytes
        std::size_t end = 0;
        for (int letters = 0; letters < 200 && end < about.size(); ++letters) (void)utf8_next(about, end);
        about.resize(end);
    }
    (void)entropy::run({.words = {"notify-send", "-a", "Desktop", "--", about, first}, .time = std::chrono::milliseconds(5000)});
    return 1;
}
int tell(const Error &error) { return tell(Troubles{{"", error.text}}); }

}
