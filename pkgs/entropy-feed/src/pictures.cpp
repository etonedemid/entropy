// Author: etonedemid
#include "clipboard.hpp"
#include "selection.hpp"
#include <clocale>
#include <ctime>
#include <entropy/lock.hpp>
#include <entropy/text.hpp>

using namespace entropy;

namespace feed {

Wanted wanted(const std::vector<std::string> &kinds) {
    const auto there = [&](std::string_view kind) { return std::ranges::contains(kinds, kind); };
    Wanted out;
    for (std::string_view kind : {"image/png", "image/jpeg", "image/webp", "image/gif", "image/bmp", "image/tiff"})
        if (out.picture.empty() && there(kind)) out.picture = kind;
    for (std::string_view kind : {"text/plain;charset=utf-8", "text/plain", "UTF8_STRING", "STRING", "TEXT"})
        if (out.text.empty() && there(kind)) out.text = kind;
    // Next to a picture, any other text is a browser's page around it.
    if (out.text.empty() && out.picture.empty())
        if (const auto any = std::ranges::find_if(kinds, is_text_kind); any != kinds.end()) out.text = *any;
    return out;
}

std::optional<std::set<std::string>> pictures_in(std::string_view history) {
    if (!json_read::valid_utf8(history)) return std::nullopt;
    json_read::Reader in{history};
    std::set<std::string> out;
    // Only what is asked for is kept: the texts in it may be many times what this program takes.
    const auto entry = [&] {
        in.space();
        if (!in.at('{')) return in.value(nullptr);
        ++in.i;
        if (in.take('}')) return true;
        Json type, old_type, path;
        do {
            std::string key;
            in.space();
            if (!in.string(&key) || !in.take(':')) return false;
            Json value;
            Json *to = key == "type" ? &type : key == "kind" ? &old_type : key == "path" ? &path : nullptr;
            if (!in.value(to ? &value : nullptr)) return false;
            if (to) *to = std::move(value);
        } while (in.take(','));
        if (!in.take('}')) return false;
        const Json &what = type.truthy() ? type : old_type;
        if (what.is_string() && what.text == "image" && path.is_string() && !path.text.empty()) out.insert(path.text);
        return true;
    };
    if (!in.take('[')) return std::nullopt;
    if (!in.take(']')) {
        do if (!entry()) return std::nullopt; while (in.take(','));
        if (!in.take(']')) return std::nullopt;
    }
    in.space();
    return in.i == history.size() ? std::optional(std::move(out)) : std::nullopt;
}

std::string captured_at() {
    std::string file = environment("ENTROPY_LANGUAGE_FILE"), folder = environment("ENTROPY_PATH");
    if (file.empty()) file = environment("HOME") + "/.config/entropy/language";
    if (folder.empty()) folder = "/usr/share/entropy/desktop";
    std::string code;
    const std::string text = text_of(file, 4096);
    for (char c : first_line(text)) if (!is_space(c)) code += c;
    const auto all = Json::parse(text_of(folder + "/default/i18n/locales.json", 1U << 20U));
    std::string name;
    if (all) name = ((*all)[code].is_object() ? (*all)[code] : (*all)["en"])["locale"].str();
    struct Free { void operator()(locale_t l) const { ::freelocale(l); } };
    const std::unique_ptr<std::remove_pointer_t<locale_t>, Free> there(::newlocale(LC_TIME_MASK, name.c_str(), nullptr)), plain(::newlocale(LC_TIME_MASK, "C", nullptr));
    const std::time_t now = std::time(nullptr);
    std::tm when{};
    ::tzset();      // localtime_r() looks at the zone once: a program that stays would miss it when the owner travels
    ::localtime_r(&now, &when);
    std::array<char, 256> out{};
    const std::size_t size = ::strftime_l(out.data(), out.size(), "%A %H:%M", &when, there ? there.get() : plain.get());
    return {out.data(), size};
}

Picture::Picture(Picture &&from) noexcept
    : folder(std::move(from.folder)), kind(std::move(from.kind)), path(std::exchange(from.path, {})), fd(std::move(from.fd)), sum(std::move(from.sum)), size(from.size) {}

Result<Picture> Picture::begin(const std::string &folder, const std::string &kind) {
    const Private mine;
    if (auto made = make_folders(folder); !made) return std::unexpected(std::move(made.error()));
    ::chmod(folder.c_str(), 0700);
    Picture out;
    out.folder = folder, out.kind = kind, out.path = folder + "/clipboard.XXXXXX";
    out.fd = Fd(::mkostemp(out.path.data(), O_CLOEXEC));
    if (out.fd) return out;
    const int code = errno;
    out.path.clear();
    return failed(code, "cannot write into", folder);
}

Result<> Picture::add(std::string_view bytes) {
    if ((size += bytes.size()) > most_picture) return too_large("the picture is larger than it may be");
    sum.add(bytes);
    return write_all(fd, bytes, path);
}

Result<std::string> Picture::keep() {
    const Private mine;
    std::string end = kind.substr(kind.find('/') + 1);
    if (end == "jpeg") end = "jpg";
    const std::string whole = folder + "/" + sum.hex() + "." + end, counter = folder + "/.gen";
    const auto held = Lock::take(folder + "/.lock", Deadline(std::chrono::milliseconds(1000)));
    if (!held) return std::unexpected(held.error());
    if (::rename(path.c_str(), whole.c_str())) return failed(errno, "cannot rename to", whole);
    path.clear();
    const std::string before = text_of(counter, 4096);
    const std::uint64_t gen = number<std::uint64_t>(trim(first_line(before))).value_or(0) + 1;
    (void)write_file(counter, std::to_string(gen) + "\n");
    const auto is = status(whole, false);
    if (!is) return failed(errno, "cannot look at", whole);
    std::string out = R"({"type":"image","mime":)";
    Json::quote(out, kind, false);
    Json::quote(out += ",\"path\":", whole, false);
    out += ",\"inode\":\"" + std::to_string(is->st_ino) + "\",\"gen\":" + std::to_string(gen) + ",\"capturedAt\":";
    Json::quote(out, captured_at(), false);
    return out += '}';
}

namespace {

// Pictures that no entry names, a minute old: what was copied when a computer went down, and entries from before their files were known.
void tidy(const std::string &history, const std::string &pictures) {
    const auto held = Lock::take(pictures + "/.lock", Deadline(std::chrono::milliseconds(1000)));
    if (!held) return;
    std::set<std::string> keep;
    {
        const auto text = read_file(history, 512U << 20U, AT_FDCWD, false);
        const auto named = text ? pictures_in(*text) : std::nullopt;
        if (!named) return;
        for (const auto &path : *named) keep.insert(path), keep.insert(real_path(path));
    }
    const std::time_t minute_ago = std::time(nullptr) - 60;
    for (const Entry &e : entries(pictures)) {
        if (e.name.starts_with('.') || e.type != DT_REG) continue;
        const std::string path = pictures + "/" + e.name;
        const auto is = status(path, false);
        if (!is || !S_ISREG(is->st_mode) || is->st_mtime >= minute_ago || keep.contains(path) || keep.contains(real_path(path))) continue;
        ::unlink(path.c_str());
    }
}

}

Result<> prepare(const std::string &history, const std::string &pictures) {
    const Private mine;
    if (auto made = make_folders(std::string(folder_of(history))); !made) return made;
    if (is_link(history)) ::unlink(history.c_str());
    const bool had = is_file(history);
    if (had) ::chmod(history.c_str(), 0600);
    else if (!status(history, false)) if (auto made = create_file(history, "[]\n"); !made) return made;
    if (auto made = make_folders(pictures); !made) return made;
    ::chmod(pictures.c_str(), 0700);
    if (had) tidy(history, pictures);
    return {};
}

void forget(const std::string &pictures, const Json &list) {
    if (!is_folder(pictures)) return;
    const Private mine;
    const auto held = Lock::take(pictures + "/.lock", Deadline(std::chrono::milliseconds(1000)));
    if (!held) return;
    for (const Json &one : list.items) {
        const std::string path = one["path"].str(), inode = one["inode"].str();
        if (folder_of(path) != pictures || inode.empty()) continue;
        if (const auto is = status(path, false); is && S_ISREG(is->st_mode) && std::to_string(is->st_ino) == inode) ::unlink(path.c_str());
    }
}

}
