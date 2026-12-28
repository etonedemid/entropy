// Author: etonedemid
// Files and programs, as the scripts looked at them.
#include "facts.hpp"
#include <entropy/json.hpp>
#include <entropy/text.hpp>
#include <fnmatch.h>
#include <regex.h>

using namespace entropy;

namespace facts {

std::string where(const std::string &name) {
    auto usable = [](const std::string &path) { return is_file(path) && !::access(path.c_str(), X_OK); };
    if (name.empty()) return {};
    if (name.contains('/')) return usable(name) ? name : std::string();
    const char *path = std::getenv("PATH");
    std::string_view rest = path ? std::string_view(path) : "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin";
    for (bool more = true; more;) {
        const std::size_t end = rest.find(':');
        const std::string folder(rest.substr(0, end));
        more = end != std::string_view::npos;
        rest.remove_prefix(more ? end + 1 : rest.size());
        if (std::string full = (folder.empty() ? "." : folder) + "/" + name; usable(full)) return full;
    }
    return {};
}

bool systems(const std::string &name) {
    const std::string at = where(name);
    return at == "/usr/bin/" + name || at == "/bin/" + name || at == "/usr/sbin/" + name;
}

bool replaced(const std::string &name) {
    if (!::geteuid()) return false;     // the scripts that run as root set their own PATH
    const std::string full = "entropy-" + name, at = where(full);
    return !at.empty() && !systems(full) && at != "/usr/share/entropy/desktop/bin/" + full;
}

Reply passed_on(const List &words) {
    auto answer = run({.words = words, .time = seconds(30), .answer = true, .complain = true, .limit = text_limit});
    if (!answer) return {127, {}};
    return {answer->code, std::move(answer->text)};
}

Reply neighbor(const std::string &name, Reply (*own)(Words), const List &words) {
    if (!replaced(name)) return own(words);
    List command{"entropy-" + name};
    command.insert(command.end(), words.begin(), words.end());
    return passed_on(command);
}

namespace {
std::string &called_folder() {
    static std::string folder;
    return folder;
}
}
void called_in(std::string folder) { called_folder() = std::move(folder); }

Reply beside(const std::string &name, Reply (*own)(Words)) {
    const std::string &folder = called_folder(), file = folder + "/entropy-" + name;
    if (folder.empty() || folder == "/usr/bin" || folder == "/usr/share/entropy/desktop/bin" || !there(file)) return own({});
    const std::string text = text_of(file, text_limit);
    return first_line(text) == "#!/usr/bin/entropy-facts" ? own({}) : passed_on({file});
}

Said ask(const List &words, seconds time, bool complain) {
    auto answer = run({.words = words, .time = time, .answer = true, .complain = complain, .limit = text_limit});
    if (!answer) return {};
    while (answer->text.ends_with('\n')) answer->text.pop_back();
    std::erase(answer->text, '\0');
    return {answer->code, std::move(answer->text)};
}

std::optional<std::string> text_in(const std::string &path) {
    auto text = read_file(path, text_limit);
    if (!text) return std::nullopt;
    std::erase(*text, '\0');
    while (text->ends_with('\n')) text->pop_back();
    return std::move(*text);
}

bool may(const std::string &path, int how) { return !::faccessat(AT_FDCWD, path.c_str(), how, AT_EACCESS); }
bool there(const std::string &path) { return exists(path); }

std::vector<std::string> each(const std::string &folder) {
    std::vector<std::string> out;
    for (const auto &entry : entries(folder))
        if (!entry.name.starts_with('.')) out.push_back(folder + "/" + entry.name);
    std::ranges::sort(out);
    return out;
}

std::vector<std::string> glob(const std::string &pattern) {
    constexpr std::size_t most = 100000;
    std::vector<std::string> found{pattern.starts_with('/') ? "/" : ""};
    std::string_view rest = pattern;
    for (bool last = false; !last;) {
        const std::size_t slash = rest.find('/');
        const std::string part(rest.substr(0, slash));
        last = slash == std::string_view::npos;
        rest.remove_prefix(last ? rest.size() : slash + 1);
        if (part.empty()) continue;
        std::vector<std::string> next;
        const bool wild = part.find_first_of("*?[") != std::string::npos;
        for (const auto &base : found) {
            const std::string start = base.empty() || base.ends_with('/') ? base : base + "/";
            if (!wild) {
                if (status(start + part, false)) next.push_back(start + part);
            } else {
                std::vector<std::string> names;
                for (const auto &entry : entries(base.empty() ? std::string(".") : base, most))
                    if (!::fnmatch(part.c_str(), entry.name.c_str(), FNM_PERIOD)) names.push_back(entry.name);
                std::ranges::sort(names);
                for (const auto &name : names) next.push_back(start + name);
            }
            if (next.size() > most) return {};
        }
        found = std::move(next);
    }
    if (pattern.empty()) return {};
    // A slash at the end asks for folders, and stays.
    if (pattern.ends_with('/')) {
        std::erase_if(found, [](const std::string &one) { return !is_folder(one); });
        for (auto &one : found)
            if (!one.ends_with('/')) one += '/';
    }
    return found;
}

namespace {
// The regular expressions of grep are the C library's.
class Pattern {
    regex_t compiled{};
    bool compiled_it;
public:
    Pattern(const std::string &pattern, int flags) : compiled_it(!::regcomp(&compiled, pattern.c_str(), flags | REG_NOSUB)) {}
    ~Pattern() { if (compiled_it) ::regfree(&compiled); }
    Pattern(const Pattern &) = delete;
    Pattern &operator=(const Pattern &) = delete;
    [[nodiscard]] bool valid() const { return compiled_it; }
    [[nodiscard]] bool in(const std::string &text) const { return compiled_it && !::regexec(&compiled, text.c_str(), 0, nullptr, 0); }
};

// The part of the pattern language that grep and regcomp() read alike. The rest (a star with nothing before it, intervals, \w and the
// other letters behind a backslash) is grep's own. Says whether the pattern counts characters: then a line with letters beyond
// ASCII, which are several bytes here, is grep's too. Nothing for a pattern that is not of this part.
std::optional<bool> counts(std::string_view s, bool extended) {
    bool counting = false, atom = false, branch = false;    // is there something to repeat; has this branch anything in it
    int deep = 0;
    const auto next = [&](std::size_t at) { return at + 1 < s.size() ? s[at + 1] : '\0'; };
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c < ' ' || c == 0x7f || c == ']' || c == '}') return std::nullopt;      // a letter beyond ASCII is below 0 here
        if (c == '^') {
            if (atom || branch) return std::nullopt;
            branch = true;
        } else if (c == '$') {
            if (next(i) && !(extended && (next(i) == ')' || next(i) == '|'))) return std::nullopt;
            atom = false;
            branch = true;
        } else if (c == '*' || (extended && (c == '+' || c == '?'))) {
            if (!atom) return std::nullopt;
            atom = false;
        } else if (extended && c == '(') {
            ++deep;
            atom = branch = false;
        } else if (extended && c == ')') {
            if (!deep-- || !branch) return std::nullopt;
            atom = true;
        } else if (extended && c == '|') {
            if (!branch) return std::nullopt;
            atom = branch = false;
        } else if (extended && c == '{') return std::nullopt;
        else {
            if (c == '\\') {
                if (!next(i) || !std::string_view(extended ? ".[*^$\\+?(){|" : ".[*^$\\").contains(next(i))) return std::nullopt;
                ++i;
            } else if (c == '.') counting = counting || next(i) != '*';
            else if (c == '[') {
                std::size_t end = i + 1;
                if (end < s.size() && s[end] == '^') counting = true, ++end;
                const std::size_t first = end;
                for (; end < s.size() && (s[end] != ']' || end == first); ++end) {
                    if (s[end] < ' ' || s[end] == '[') return std::nullopt;
                    if (s[end] != '-' || end == first || next(end) == ']') continue;
                    const char from = s[end - 1], to = next(end);       // a range is by the locale but for these
                    if (!((is_digit(from) && is_digit(to)) || (is_lower(from) && is_lower(to)) || (is_upper(from) && is_upper(to))) || from > to) return std::nullopt;
                }
                if (end >= s.size()) return std::nullopt;
                i = end;
            }
            atom = branch = true;
        }
    }
    if (deep || (extended && !s.empty() && !branch)) return std::nullopt;
    return counting;
}
}

std::optional<int> grep_here(const std::string &pattern, const List &files, bool extended, bool any_case) {
    const auto counting = counts(pattern, extended);
    if (!counting) return std::nullopt;
    const Pattern wanted(pattern, (extended ? REG_EXTENDED : 0) | (any_case ? REG_ICASE : 0));
    if (!wanted.valid()) return std::nullopt;
    int code = files.empty() ? 2 : 1;       // a glob that fits nothing stays as it is, and is no file
    bool sure = true;
    for (const auto &file : files) {
        if (const auto what = status(file); what && (!S_ISREG(what->st_mode) || what->st_size > static_cast<off_t>(text_limit))) { sure = false; continue; }
        const auto text = read_file(file, text_limit);
        if (!text) { code = 2; continue; }
        for (std::string_view rest = *text; !rest.empty();) {
            // grep ends a line at a NUL too, once it has seen one.
            const std::size_t end = std::min(rest.find('\n'), rest.find('\0'));
            const std::string one(rest.substr(0, end));
            rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
            if (std::ranges::any_of(one, [](char c) { return static_cast<unsigned char>(c) >= 0x80; }) && (*counting || any_case || !json_read::valid_utf8(one))) sure = false;
            else if (wanted.in(one)) return 0;
        }
    }
    return sure ? std::optional(code) : std::nullopt;
}

int grep_code(const std::string &pattern, const List &files, bool any_case) {
    if (const auto code = grep_here(pattern, files, false, any_case)) return *code;
    List command{"grep", any_case ? "-qsi" : "-qs", "--", pattern};
    command.insert(command.end(), files.begin(), files.end());
    return ask(command).code;
}

std::optional<long long> shell_number(std::string_view text) {
    text = trim(text);
    int base = 10;
    if (text.starts_with("0x") || text.starts_with("0X")) text.remove_prefix(2), base = 16;
    else if (text.size() > 1 && text.starts_with('0')) base = 8;
    return number<long long>(text, base);
}

}
