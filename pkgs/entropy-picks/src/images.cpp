// The picture picker: what the shell shows is rows of "file<tab>thumbnail", kept in a cache that the themes' program looks at too.
#include "work.hpp"
#include <clocale>
#include <cstring>
#include <map>
#include <entropy/lock.hpp>
#include <entropy/md5.hpp>
#include <entropy/shell.hpp>
#include <mutex>
#include <sys/syscall.h>
#include <thread>

namespace picks {
namespace {

using entropy::Fd;
using entropy::is_file;

bool has_ending(std::string_view name, std::initializer_list<std::string_view> endings) {
    const std::string low = entropy::lower(name);
    return std::ranges::any_of(endings, [&](std::string_view e) { return low.ends_with(e); });
}
bool is_video(std::string_view path) { return has_ending(path, {".mp4", ".m4v", ".mov", ".webm", ".mkv", ".avi"}); }
bool is_picture(std::string_view path) { return is_video(path) || has_ending(path, {".jpg", ".jpeg", ".png", ".gif", ".bmp", ".webp"}); }

std::string joined(const std::string &folder, const std::string &name) { return folder + (folder.ends_with('/') ? "" : "/") + name; }

struct Job {
    std::string image, thumbnail;
};

unsigned processors() { return std::max(entropy::number<unsigned>(said({"nproc"}).text).value_or(1U), 1U); }

void make_thumbnail(const Job &job) {
    const std::string lock_path = job.thumbnail + ".lock";
    // Older releases used folders as locks, which a killed one left behind.
    if (const auto s = entropy::status(lock_path); s && S_ISDIR(s->st_mode) && ::time(nullptr) - s->st_mtim.tv_sec > 120) ::rmdir(lock_path.c_str());
    if (entropy::is_folder(lock_path)) return;      // a fresh one of those may still be somebody's
    auto lock = entropy::Lock::take(lock_path, entropy::Deadline(seconds(30)));
    if (!lock) return;
    // Only the holder writes these, so what is there now was left by a killed one.
    const std::string folder(entropy::folder_of(job.thumbnail)), prefix = std::string(entropy::base_name(job.thumbnail)) + ".";
    for (const auto &entry : entropy::entries(folder))
        if (entry.name.size() >= prefix.size() + 4 && entry.name.starts_with(prefix) && entry.name.ends_with(".jpg")) ::unlink((folder + "/" + entry.name).c_str());
    if (is_file(job.thumbnail)) return;

    const std::string tmp = job.thumbnail + "." + std::to_string(::getpid()) + ".jpg";
    const bool video = is_video(job.image);
    entropy::Command command;
    if (video) command = {.words = {"ffmpegthumbnailer", "-i", job.image, "-o", tmp, "-s", "1536", "-q", "8"}, .time = seconds(10)};
    else command = {.words = {"vipsthumbnail", job.image, "--size", "1536x864", "--smartcrop=centre", "--path", tmp + "[Q=82,strip]"}, .time = std::chrono::minutes(10),
                    .environment = {"VIPS_CONCURRENCY=1"}};
    const auto done = entropy::run(command);
    if (done && !done->code) { ::rename(tmp.c_str(), job.thumbnail.c_str()); return; }
    ::unlink(tmp.c_str());
    ::unlink(job.thumbnail.c_str());
    // A video the converter turned down costs nothing next time. One that took too long, or a converter that is not there, may do better.
    if (video && done && done->code != 124 && done->code != 126 && done->code != 127 && done->code != 137) (void)entropy::write_file(job.thumbnail + ".failed", "");
}

void make_all(const std::vector<Job> &jobs, unsigned at_once) {
    std::size_t next = 0;
    std::mutex guard;
    auto worker = [&] {
        for (;;) {
            std::size_t mine;
            {
                const std::scoped_lock held(guard);
                mine = next++;
            }
            if (mine >= jobs.size() || stopped_by) return;
            make_thumbnail(jobs[mine]);
        }
    };
    std::vector<std::jthread> others;
    for (std::size_t i = 1; i < std::min<std::size_t>(at_once, jobs.size()); ++i) others.emplace_back(worker);
    worker();
}

std::string as_queue(const std::vector<Job> &jobs) {
    std::string out;
    for (const auto &job : jobs) {
        (out += job.image) += '\0';
        (out += job.thumbnail) += '\0';
    }
    return out;
}

// Flock on a file that is emptied, as `exec {fd}>FILE; flock` does. NOW: only when nobody has it.
Fd lock_file(const std::string &path, bool now = false) {
    Fd fd(entropy::open_raw(AT_FDCWD, path, O_WRONLY | O_CREAT | O_TRUNC | O_NONBLOCK | O_NOCTTY));
    if (!fd) return {};
    const entropy::Deadline deadline{std::chrono::minutes(30)};
    while (::flock(fd.get(), LOCK_EX | LOCK_NB)) {
        if (now || (errno != EWOULDBLOCK && errno != EINTR) || deadline.over()) return {};
        nap(milliseconds(5));
    }
    return fd;
}

// Lazy thumbnails: the jobs go into a queue, and one quiet process behind works it off while the picker is open.
void queue_up(const std::string &rows_file, const std::vector<Job> &jobs) {
    const std::string queue = rows_file + ".thumbnails.pending", queue_lock = queue.substr(0, queue.size() - 7) + "queue.lock";
    {
        const Fd held = lock_file(queue_lock);
        if (!held) return;
        const Fd out(entropy::open_raw(AT_FDCWD, queue, O_WRONLY | O_CREAT | O_APPEND | O_NONBLOCK | O_NOCTTY));
        if (!out || !entropy::write_all(out, as_queue(jobs), queue)) return;
    }
    const pid_t child = ::fork();
    if (child != 0) return;
    // Nothing returns from here: the folder of the one who asked is his to remove.
    if (const Fd nowhere{entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)}; nowhere)
        for (int fd : {0, 1, 2}) ::dup2(nowhere.get(), fd);
    if (::nice(10) == -1) {}      // as it is, then
    ::syscall(SYS_ioprio_set, 1, 0, 3 << 13);      // the idle class
    {
        const Fd owner = lock_file(rows_file + ".thumbnails.lock", true);
        const unsigned at_once = std::clamp(processors() / 2, 1U, 2U);
        while (owner) {
            std::string batch;
            const Fd held = lock_file(queue_lock);
            if (!held) break;
            batch = entropy::text_of(queue);
            if (batch.empty()) {
                // Ownership goes while putting in is still locked: who comes after the empty look starts the next one.
                ::flock(owner.get(), LOCK_UN);
                break;
            }
            ::unlink(queue.c_str());
            ::flock(held.get(), LOCK_UN);
            std::vector<Job> more;
            for (std::string_view rest = batch; !rest.empty();) {
                auto next = [&] {
                    const std::string_view one = rest.substr(0, rest.find('\0'));
                    rest.remove_prefix(std::min(rest.size(), one.size() + 1));
                    return std::string(one);
                };
                Job job{next(), {}};
                job.thumbnail = next();
                more.push_back(std::move(job));
            }
            make_all(more, at_once);
        }
    }
    ::_exit(0);
}

struct Options {
    std::string selected;
    List folders;
    bool print_name = false, labels = false, filterable = false, lazy = false, prepare = false, preload = false, cache = false, print_rows = false;
};

std::string cache_folder() { return or_else("XDG_CACHE_HOME", home() + "/.cache") + "/entropy/image-selector"; }

// size and time of every plain file, as `find -L -printf '%f:%s:%T@\n'`: the themes' program compares the same lines.
std::string quick_signature(const List &folders) {
    std::string out = "v4\n";
    for (const auto &folder : folders) {
        if (!entropy::is_folder(folder)) continue;
        std::string files;
        for (const auto &entry : entropy::entries(folder)) {
            const auto s = entropy::status(joined(folder, entry.name));
            if (!s || !S_ISREG(s->st_mode)) continue;
            const std::string part = std::to_string(s->st_mtim.tv_nsec);
            files += entry.name + ":" + std::to_string(s->st_size) + ":" + std::to_string(s->st_mtim.tv_sec) + "." + std::string(9 - part.size(), '0') + part + "0\n";
        }
        out += folder + "\n" + chomp(std::move(files)) + "\n";
    }
    return out;
}

struct Rows {
    std::string text;       // "image<tab>thumbnail" lines, no end behind the last
};

// The thumbnails that are not there yet, and the rows; puts them into the cache when they are whole.
Rows build_rows(const Options &o, const std::string &base, const std::string &quick) {
    const std::string rows_file = base + ".rows", signature_file = base + ".signature", quick_file = base + ".fast-signature";
    std::vector<std::pair<std::string, std::string>> images;       // path, "size:seconds"
    std::string signature = "v4\n";
    for (const auto &folder : o.folders) {
        if (!entropy::is_folder(folder)) continue;
        const auto at = entropy::status(folder);
        signature += folder + ":" + std::to_string(at ? at->st_mtim.tv_sec : 0) + "\n";
        List found;
        for (const auto &entry : entropy::entries(folder)) {
            if (!is_picture(entry.name)) continue;
            const std::string path = joined(folder, entry.name);
            if (const auto s = entropy::status(path); s && S_ISREG(s->st_mode)) found.push_back(path + "\t" + std::to_string(s->st_size) + ":" + std::to_string(s->st_mtim.tv_sec));
        }
        std::ranges::sort(found, in_order);
        for (const auto &line : found) {
            const std::size_t tab = line.rfind('\t');
            images.emplace_back(line.substr(0, tab), line.substr(tab + 1));
            signature += images.back().first + ":" + images.back().second + "\n";
        }
    }
    const bool have_rows = is_file(rows_file);
    if (have_rows && is_file(signature_file) && entropy::text_of(signature_file) == signature) {
        (void)entropy::write_file(quick_file, quick);
        return {chomp(entropy::text_of(rows_file))};
    }

    const std::string index_file = cache_folder() + "/index.tsv";
    std::map<std::string, std::string> index;
    const std::string kept = entropy::text_of(index_file, 64U << 20U);
    for (std::string_view line : entropy::lines(kept)) {
        std::array<std::string_view, 3> field;
        for (std::size_t i = 0; i < 3; ++i) {
            while (line.starts_with('\t')) line.remove_prefix(1);
            field.at(i) = i == 2 ? line : line.substr(0, line.find('\t'));
            line.remove_prefix(field.at(i).size());
        }
        // The name of a thumbnail is a digest; anything else in that place would be a path of somebody's choosing.
        const bool digest = !field[2].empty() && std::ranges::all_of(field[2], [](char c) { return entropy::hex_digit(c) >= 0; });
        if (!field[0].empty() && !field[1].empty() && digest) index.try_emplace(std::string(field[0]) + "\t" + std::string(field[1]), field[2]);
    }

    const bool lazy = o.lazy && !o.cache;
    bool cacheable = true;
    std::vector<std::pair<std::string, std::string>> rows;
    std::vector<Job> pending, videos;
    std::string added;
    for (const auto &[image, part] : images) {
        const std::string key = image + "\t" + part;
        auto had = index.find(key);
        if (had == index.end()) {
            had = index.emplace(key, entropy::md5(key)).first;
            added += key + "\t" + had->second + "\n";
        }
        const std::string thumbnail = cache_folder() + "/" + had->second + ".jpg";
        std::string show = thumbnail;
        if (!is_file(thumbnail)) {
            const bool video = is_video(image);
            if (video && is_file(thumbnail + ".failed")) { cacheable = false; continue; }
            if (lazy && !video) {
                cacheable = false;
                if (!o.prepare) pending.push_back({image, thumbnail});
                show = image;
            } else (video ? videos : pending).push_back({image, thumbnail});
        }
        rows.emplace_back(image, std::move(show));
    }
    if (!added.empty()) {
        const Fd out(entropy::open_raw(AT_FDCWD, index_file, O_WRONLY | O_CREAT | O_APPEND | O_NONBLOCK | O_NOCTTY));
        if (out) (void)entropy::write_all(out, added, index_file);
    }

    if (!pending.empty()) {
        if (lazy) queue_up(rows_file, pending);
        else make_all(pending, processors());
    }
    if (!videos.empty()) make_all(videos, std::max(processors() / 4, 1U));
    const bool made = !pending.empty() || !videos.empty();

    Rows out;
    for (const auto &[image, show] : rows) {
        if (made && !entropy::exists(show)) { cacheable = false; continue; }
        if (!out.text.empty()) out.text += '\n';
        out.text += image + "\t" + show;
    }
    if (stopped_by) return out;

    // Rows go first, so that a cut between the renames leaves signatures that are older or describe the same folders.
    if (const auto lock = entropy::Lock::take(rows_file + ".lock", entropy::Deadline(seconds(30)))) {
        if (cacheable) {
            const std::string prefix = std::string(entropy::base_name(base)) + ".";
            for (const auto &entry : entropy::entries(cache_folder()))
                if (entry.name.starts_with(prefix) && entry.name.ends_with(".tmp")) ::unlink((cache_folder() + "/" + entry.name).c_str());
            using Pair = std::pair<const std::string &, const std::string &>;
            for (const auto &[file, text] : {Pair(rows_file, out.text), Pair(signature_file, signature), Pair(quick_file, quick)})
                if (auto done = entropy::write_file(file, text); !done) note(done.error().text);
        } else
            for (const auto *file : {&rows_file, &signature_file, &quick_file}) ::unlink(file->c_str());
    }
    return out;
}

// The file in one of FOLDERS that is the one the caller has selected.
std::string selected_in(const Options &o) {
    if (o.selected.empty()) return {};
    // readlink -f: everything but the last part has to be there.
    const std::string current = entropy::real_path(o.selected);
    if (current.empty() || !entropy::is_folder(std::string(entropy::folder_of(current)))) return {};
    const auto want = entropy::status(current);
    const std::size_t slash = o.selected.rfind('/');
    for (const auto &folder : o.folders) {
        if (!entropy::is_folder(folder)) continue;
        if (is_file(o.selected) && o.selected.substr(0, slash) == folder) return o.selected;
        if (!want) continue;
        for (const auto &entry : entropy::entries(folder)) {
            const std::string path = joined(folder, entry.name);
            const auto s = entropy::status(path);
            if (s && S_ISREG(s->st_mode) && s->st_dev == want->st_dev && s->st_ino == want->st_ino) return path;
        }
    }
    return {};
}

int images(const Options &o) {
    catch_signals();
    Work work;
    if (!work) return 1;
    const std::string chosen = work.file("selection"), done = work.file("done");
    if (auto made = entropy::write_file(chosen, ""); !made) { note(made.error().text); return 1; }
    const std::string selected = selected_in(o);

    std::string folders;
    for (const auto &folder : o.folders) (folders += folders.empty() ? "" : "\n") += folder;
    if (auto made = entropy::make_folders(cache_folder()); !made) note(made.error().text);
    const std::string base = cache_folder() + "/" + entropy::md5(folders), quick = quick_signature(o.folders);
    const Rows rows = is_file(base + ".rows") && is_file(base + ".fast-signature") && entropy::text_of(base + ".fast-signature") == quick
                        ? Rows{chomp(entropy::text_of(base + ".rows"))} : build_rows(o, base, quick);
    if (stopped_by) return 1;
    if (o.cache || o.prepare) return 0;
    if (o.print_rows) { print(rows.text + "\n"); return 0; }

    const std::string packed = entropy::base64(rows.text);
    const std::string labels = o.labels ? "true" : "false", filterable = o.filterable ? "true" : "false";
    entropy::Shell shell;
    if (o.preload) {
        (void)shell.call({"image-selector", "preload", packed, selected, labels, filterable}, seconds(10));
        return 0;
    }
    // An empty picker never appears, since it waits for a picture, and yet holds the keyboard.
    if (rows.text.empty()) return 3;
    const auto opened = shell.call({"image-selector", "open", "", packed, selected, chosen, done, labels, filterable}, seconds(10));
    if (!opened || *opened != "ok") { note("Image selector failed to accept request"); return 1; }
    if (!until_done(done, milliseconds(10))) return 1;
    const std::string answer = entropy::text_of(chosen);
    if (answer.empty()) return 1;
    if (!o.print_name) { print(answer); return 0; }
    std::string name = chomp(answer);
    name.erase(0, name.rfind('/') + 1);
    print_line(name.substr(0, name.rfind('.')));
    return 0;
}

}

bool in_order(const std::string &a, const std::string &b) {
    static const bool set = std::setlocale(LC_COLLATE, "") != nullptr;
    const int by_language = set ? std::strcoll(a.c_str(), b.c_str()) : 0;
    return by_language ? by_language < 0 : a < b;
}

int menu_images(Words words) {
    constexpr std::string_view usage = "Usage: entropy-menu-images [--selected <image>] [--print-name] [--show-labels] [--filterable] [--lazy-thumbnails] [--preload] "
                                       "[--prepare-only] [--cache-only] [--print-rows] <image-dir>...";
    Options o;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string &word = words[i];
        bool *on = word == "--print-name" ? &o.print_name : word == "--show-labels" ? &o.labels : word == "--filterable" ? &o.filterable
                 : word == "--lazy-thumbnails" ? &o.lazy : word == "--prepare-only" ? &o.prepare : word == "--preload" ? &o.preload
                 : word == "--cache-only" ? &o.cache : word == "--print-rows" ? &o.print_rows : nullptr;
        if (on) *on = true;
        else if (word == "--selected") {
            if (++i == words.size()) { note(usage); return 1; }
            o.selected = words[i];
        } else if (word == "--help" || word == "-h") { print_line(std::string(usage)); return 0; }
        else o.folders.push_back(word);
    }
    if (o.folders.empty()) { note(usage); return 1; }
    return images(o);
}

int theme_bg_cache(Words) {
    const std::string name = chomp(entropy::text_of(in_home(".local/state/entropy/current/theme.name"), 4096));
    Options o;
    o.cache = true;
    o.folders = {in_home(".local/state/entropy/current/theme/backgrounds"), in_home(".config/entropy/backgrounds/") + name};
    return images(o);
}

int theme_bg_generate(Words words) {
    if (words.empty() || words.front().empty()) { note("entropy-theme-bg-generate: Usage: entropy-theme-bg-generate <theme-dir>"); return 1; }
    const std::string &theme = words.front(), colors = theme + "/colors.toml";
    auto color = [&](const char *name) { return said({"entropy-theme-color", "--file", colors, name}, {}, true).text; };
    const std::string background = color("background"), accent = color("accent");
    if (background.empty() || accent.empty()) { note("entropy-theme-bg-generate: " + colors + " names no background and accent"); return 1; }
    if (auto made = entropy::make_folders(theme + "/backgrounds"); !made) { note(made.error().text); return 1; }
    return pass({"magick", "-size", "3840x2160", "xc:" + background, "-font", "entropy", "-pointsize", "432", "-fill", accent, "-gravity", "center",
                 "-annotate", "+0+0", "\ue900", theme + "/backgrounds/entropy.png"});
}

int theme_available(Words words) {
    if (words.empty() || words.front().empty()) { note("Usage: entropy-theme-available <theme-name>"); return 1; }
    const std::string hardware = desktop_folder() + "/themes/" + words.front() + "/hardware";
    if (!is_file(hardware)) return 0;
    List ask{"entropy-hw-match-device-tree"};
    const std::string listed = entropy::text_of(hardware, 1U << 16U);
    for (std::string_view line : entropy::lines(listed)) ask.emplace_back(line);
    return pass(ask);
}

}
