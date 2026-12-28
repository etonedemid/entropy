// Author: etonedemid
#include "journal.hpp"
#include <algorithm>
#include <array>
#include <poll.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/xattr.h>

namespace home {
using namespace entropy;
namespace {

constexpr std::array<std::string_view, 10> verbs{"move", "whole", "text", "link", "aim", "drop", "gone", "folder", "rest", "turn"};
constexpr std::string_view first_words = "entropy-move-home 1", last_words = "end";

std::string escaped(std::string_view text) {
    std::string out;
    for (char c : text)
        if (static_cast<unsigned char>(c) < ' ' || c == '%' || c == '\x7f') {
            constexpr std::string_view digits = "0123456789abcdef";
            const auto byte = static_cast<unsigned char>(c);
            (out += '%') += digits[byte >> 4U];
            out += digits[byte & 15U];
        } else out += c;
    return out;
}
std::optional<std::string> plain(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') { out += text[i]; continue; }
        const int high = i + 1 < text.size() ? hex_digit(text[i + 1]) : -1, low = i + 2 < text.size() ? hex_digit(text[i + 2]) : -1;
        if (high < 0 || low < 0) return std::nullopt;
        out += static_cast<char>(high * 16 + low);
        i += 2;
    }
    return out;
}
// A path of a plan stays inside the home: a plan is a file, and files can be broken.
bool inside(std::string_view path) {
    if (path.empty() || path.starts_with('/')) return false;
    for (std::string_view rest = path; !rest.empty();) {
        std::string_view part = rest.substr(0, rest.find('/'));
        rest.remove_prefix(std::min(rest.size(), part.size() + 1));
        if (part.empty() || part == "..") return false;
    }
    return !path.contains('\0');
}
std::optional<Step> step_of(std::string_view line) {
    std::vector<std::string> part;
    for (;;) {
        const std::size_t tab = line.find('\t');
        auto one = plain(line.substr(0, tab));
        if (!one) return std::nullopt;
        part.push_back(std::move(*one));
        if (tab == std::string_view::npos) break;
        line.remove_prefix(tab + 1);
    }
    const auto verb = std::ranges::find(verbs, part.front());
    if (verb == verbs.end() || part.size() < 2 || part.size() > 4) return std::nullopt;
    part.resize(4);
    Step step{static_cast<Verb>(verb - verbs.begin()), std::move(part[1]), std::move(part[2]), std::move(part[3])};
    if (!inside(step.a)) return std::nullopt;
    if ((step.verb == Verb::move || step.verb == Verb::whole || step.verb == Verb::rest || step.verb == Verb::turn) && !inside(step.b)) return std::nullopt;
    if ((step.verb == Verb::link || step.verb == Verb::aim || step.verb == Verb::drop) && step.b.empty()) return std::nullopt;
    return step;
}

Result<> folders_for(const std::string &path) { return make_folders(std::string(folder_of(path))); }
void settle(const std::string &folder) {
    if (Fd fd(open_raw(AT_FDCWD, folder, O_RDONLY | O_DIRECTORY)); fd) (void)::fsync(fd.get());
}

// All that was changed so far is on the disk, in the order it was done: when the power goes, a file system keeps what was asked for by
// name and may lose the renames around it. A second process waits for it, for the disk may be slow and a sign-in is not to hang on it.
Result<> all_on_disk([[maybe_unused]] const std::string &folder) {
#ifndef ENTROPY_NO_SYNC     // the tests cut the program off a thousand times on somebody's disk
    const Fd place(open_raw(AT_FDCWD, folder, O_RDONLY | O_DIRECTORY));
    if (!place) return failed(errno, "cannot open", folder);
    const pid_t child = ::fork();
    if (child < 0) return failed(errno, "cannot start a second process for", folder);
    if (child == 0) {
        // It may stay longer than this program, and nobody is to wait for it at the other end of these.
        for (int fd : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) ::close(fd);
        ::_exit(::syncfs(place.get()) ? 1 : 0);
    }
    const Fd handle(static_cast<int>(::syscall(SYS_pidfd_open, child, 0U)));
    int how = 0;
    pollfd ended{handle.get(), POLLIN, 0};
    if (handle && ::poll(&ended, 1, 6000) == 0) return fail("the disk takes too long");
    while (::waitpid(child, &how, 0) < 0) if (errno != EINTR) return failed(errno, "cannot wait for the disk of", folder);
    if (how) return fail("the disk does not take what was written");
#endif
    return {};
}

// The attributes a file has beside its text: labels, and who may read it besides.
void copy_attributes(const Fd &from, const Fd &to) {
    std::array<char, 4096> names{};
    const ssize_t size = ::flistxattr(from.get(), names.data(), names.size());
    std::string_view rest(names.data(), size > 0 ? static_cast<std::size_t>(size) : 0);
    while (!rest.empty()) {
        const std::string name(rest.substr(0, rest.find('\0')));
        rest.remove_prefix(std::min(rest.size(), name.size() + 1));
        std::array<char, 4096> value{};
        if (const ssize_t n = ::fgetxattr(from.get(), name.c_str(), value.data(), value.size()); n >= 0) (void)::fsetxattr(to.get(), name.c_str(), value.data(), static_cast<std::size_t>(n), 0);
    }
}
// What stands beside FILE while it is replaced: always of this name, so that a run which was cut off leaves nothing that the next
// one would not find.
std::string half_of(const std::string &file) { return std::string(folder_of(file)) + "/." + std::string(base_name(file)) + ".entropy-moving"; }
Result<> give_name(const std::string &half, const std::string &file) {
    if (!::rename(half.c_str(), file.c_str())) return {};
    const int code = errno;
    ::unlink(half.c_str());
    return failed(code, "cannot replace", file);
}
// FROM as TO, a file of its own: with its mode, attributes and time.
Result<> copy_file(const std::string &from, const std::string &to) {
    auto source = open_file(from);
    if (!source) return std::unexpected(std::move(source.error()));
    const auto what = status(source->get());
    if (auto made = folders_for(to); !made) return made;
    const std::string half = half_of(to);
    ::unlink(half.c_str());
    Fd fd(open_raw(AT_FDCWD, half, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
    if (!fd) return failed(errno, "cannot write beside", to);
    const auto gone = [&](Result<> why) { ::unlink(half.c_str()); return why; };
    if (auto done = copy_bytes(*source, fd, 1ULL << 40U, from); !done) return gone(done);
    copy_attributes(*source, fd);
    if (what) {
        (void)::fchmod(fd.get(), what->st_mode & 07777U);
        const std::array<timespec, 2> times{what->st_atim, what->st_mtim};
        (void)::futimens(fd.get(), times.data());
    }
    if (::fsync(fd.get())) return gone(failed(errno, "cannot write", to));
    return give_name(half, to);
}
Result<> copy_tree(const std::string &from, const std::string &to, unsigned depth = 0) {
    if (depth > 60) return fail("folders lie too deep in " + from);
    const auto what = status(from, false);
    if (!what) return failed(errno, "cannot look at", from);
    if (S_ISLNK(what->st_mode)) return ::symlink(link_text(from).c_str(), to.c_str()) && errno != EEXIST ? failed(errno, "cannot make the link", to) : Result<>();
    if (S_ISREG(what->st_mode)) return copy_file(from, to);
    if (!S_ISDIR(what->st_mode)) return fail(from + " is no file, folder or link");
    if (::mkdir(to.c_str(), 0700) && errno != EEXIST) return failed(errno, "cannot make the folder", to);
    auto folder = open_folder(from, AT_FDCWD, false);
    if (!folder) return std::unexpected(std::move(folder.error()));
    auto list = entries(*folder);
    if (!list) return std::unexpected(std::move(list.error()));
    for (const auto &entry : *list)
        if (auto done = copy_tree(from + "/" + entry.name, to + "/" + entry.name, depth + 1); !done) return done;
    return ::chmod(to.c_str(), what->st_mode & 07777U) ? failed(errno, "cannot set the mode of", to) : Result<>();
}

// Is all that is left in FOLDER in folders that this account may not take things out of? A full disk is another matter: it is tried again.
bool stuck(const std::string &folder, unsigned depth = 0) {
    if (::access(folder.c_str(), W_OK)) return errno == EACCES || errno == EPERM;
    const auto left = entries(folder);
    return depth < 50 && !left.empty() && std::ranges::all_of(left, [&](const Entry &entry) { return entry.type == DT_DIR && stuck(folder + "/" + entry.name, depth + 1); });
}

// Never over something. On another disk the whole of it is copied first, and only then goes here.
Result<> rename_to(const std::string &from, const std::string &to) {
    if (auto made = folders_for(to); !made) return made;
    if (!::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE)) return {};
    int code = errno;
    if (code == EINVAL && !status(to, false) && !::rename(from.c_str(), to.c_str())) return {};     // a file system without that flag
    if (code != EXDEV) return failed(code, "cannot rename to", to);
    const std::string half = to + ".half";
    if (auto gone = remove_tree(half); !gone) return gone;
    if (auto copied = copy_tree(from, half); !copied) { (void)remove_tree(half); return copied; }
    if (::rename(half.c_str(), to.c_str())) return failed(errno, "cannot rename to", to);
    settle(std::string(folder_of(to)));
    return remove_tree(from);
}
}

Result<Journal> Journal::begin(const std::string &home, std::string_view what) {
    const std::string all = place(home);
    if (auto made = make_folders(all); !made) return std::unexpected(std::move(made.error()));
    (void)::chmod(all.c_str(), 0700);
    // What a run that was cut off had only prepared.
    for (const auto &entry : entries(all))
        if (entry.type == DT_DIR ? !exists(all + "/" + entry.name + "/plan") : entry.name.starts_with('.') && entry.name.contains(".new-")) (void)remove_tree(all + "/" + entry.name);
    unsigned last = 0;
    for (const auto &entry : entries(all)) last = std::max(last, number<unsigned>(entry.name.substr(0, entry.name.find('-'))).value_or(0));
    if (last < 9999) {
        std::string count = std::to_string(last + 1), folder = all + "/" + std::string(4 - count.size(), '0') + count + "-" + std::string(what);
        if (!::mkdir(folder.c_str(), 0700)) return Journal(home, folder);
        return failed(errno, "cannot make the folder", folder);
    }
    return fail("no name is left for a folder in " + all);
}

std::vector<Journal> Journal::all(const std::string &home) {
    std::vector<Journal> out;
    std::vector<std::string> names;
    for (const auto &entry : entries(place(home))) if (entry.type == DT_DIR) names.push_back(entry.name);
    std::ranges::sort(names);
    for (const auto &name : names) {
        Journal one(home, place(home) + "/" + name);
        const std::string text = text_of(one.folder + "/plan");
        const auto all_lines = lines(text);
        if (all_lines.size() < 2 || all_lines.front() != first_words || all_lines.back() != last_words) continue;
        bool good = true;
        for (std::size_t i = 1; i + 1 < all_lines.size() && good; ++i) {
            auto step = step_of(all_lines[i]);
            if (step) one.list.push_back(std::move(*step));
            else good = false;
        }
        if (good) out.push_back(std::move(one));
    }
    return out;
}

Result<> Journal::prepare(const std::string &file, std::string_view text, const std::string &here) {
    const std::string from = real_path(at(here.empty() ? file : here)), kept = was(file), next = now(file);
    if (auto made = folders_for(kept); !made) return made;
    if (auto made = folders_for(next); !made) return made;
    // The very file of before is kept, under a second name: nothing about it is lost, and it takes no room.
    if (::link(from.c_str(), kept.c_str()))
        if (auto copied = copy_file(from, kept); !copied) return copied;
    if (auto copied = copy_file(from, next); !copied) return copied;
    (void)::chmod(next.c_str(), 0600);
    Fd fd(open_raw(AT_FDCWD, next, O_WRONLY | O_TRUNC));
    if (!fd) return failed(errno, "cannot open", next);
    if (auto done = write_all(fd, text, next); !done) return done;
    if (const auto what = status(kept)) (void)::fchmod(fd.get(), what->st_mode & 07777U);
    if (::fsync(fd.get())) return failed(errno, "cannot write", next);
    add({Verb::text, file});
    return {};
}
Result<> Journal::prepare_from(const std::string &file, const std::string &original, const std::string &here) {
    const std::string from = real_path(at(here.empty() ? file : here)), kept = was(file), next = now(file);
    if (auto made = folders_for(kept); !made) return made;
    if (auto made = folders_for(next); !made) return made;
    if (::link(from.c_str(), kept.c_str()))
        if (auto copied = copy_file(from, kept); !copied) return copied;
    if (::link(original.c_str(), next.c_str()))
        if (auto copied = copy_file(original, next); !copied) return copied;
    add({Verb::text, file, "original"});
    return {};
}

Result<> Journal::write() const {
    std::string text = std::string(first_words) + "\n";
    for (const Step &step : list) {
        text += verbs.at(static_cast<std::size_t>(step.verb));
        for (const std::string *part : {&step.a, &step.b, &step.c}) if (!part->empty()) (text += '\t') += escaped(*part);
        text += '\n';
    }
    text += std::string(last_words) + "\n";
    const std::string plan = folder + "/plan";
    if (text.size() > usual_limit) return fail("too many files to move at once");      // no later run could read this
    // The files of before have their second names before anything takes the first.
    if (auto done = all_on_disk(folder); !done) return done;
    auto beside = Beside::of(plan, 0600);
    if (!beside) return std::unexpected(std::move(beside.error()));
    if (auto done = write_all(beside->file(), text, plan); !done) return done;
    if (::fsync(beside->file().get())) return failed(errno, "cannot write", plan);
    if (auto done = beside->keep(); !done) return done;
    settle(folder);
    return {};
}

Result<> Journal::apply(const Step &step) const {
    const std::string a = at(step.a);
    const auto here = status(a, false);
    const bool a_link = here && S_ISLNK(here->st_mode);
    switch (step.verb) {
    case Verb::whole:
    case Verb::move: {
        const std::string b = at(step.b);
        const auto there = status(b, false);
        // Once the old folder is a link, all that was in it has moved: what is found through it is the new one's.
        if (const std::size_t old = step.a.find("/omarchy/"); old != std::string::npos && is_link(at(step.a.substr(0, old + 8)))) return {};
        if (!here || (there && (a_link || (here->st_dev == there->st_dev && here->st_ino == there->st_ino)))) return {};   // done, and the old name may lead there by now
        if (there && b.starts_with(folder + "/aside/")) return {};      // that place is this step's alone: what has the name now came after it
        if (step.verb == Verb::whole && there) return fail(step.b + " came to be meanwhile");
        return rename_to(a, b);
    }
    case Verb::text: {
        const std::string file = real_path(a), old = was(step.a), next = now(step.a);
        // Taken back: the file of before gets its name again. It may have been done, and then it is nowhere else.
        if (!is_file(next)) return is_file(file) ? Result<>() : fail(step.a + " is gone");
        if (!is_file(file)) return {};      // the person deleted it
        const std::string now_text = text_of(next), text = text_of(file);
        if (text != text_of(old)) {
            if (text == now_text) return {};
            return fail(step.a + " was changed meanwhile");
        }
        if (step.b == "original") {
            const std::string half = half_of(file);
            ::unlink(half.c_str());
            return ::link(next.c_str(), half.c_str()) ? copy_file(next, file) : give_name(half, file);
        }
        return copy_file(next, file);
    }
    case Verb::link: {
        if (here) return a_link && link_text(a) == step.b ? Result<>() : fail("something is in the way at " + step.a);
        if (auto made = folders_for(a); !made) return made;
        return ::symlink(step.b.c_str(), a.c_str()) ? failed(errno, "cannot make the link", step.a) : Result<>();
    }
    case Verb::aim:
        if (!a_link || link_text(a) != step.c) return {};
        ::unlink(half_of(a).c_str());
        return ::symlink(step.b.c_str(), half_of(a).c_str()) ? failed(errno, "cannot make a link beside", step.a) : give_name(half_of(a), a);
    case Verb::drop:
        if (!a_link || link_text(a) != step.b) return {};
        return ::unlink(a.c_str()) ? failed(errno, "cannot remove the link", step.a) : Result<>();
    case Verb::gone:
        if (!here || a_link) return {};
        return ::rmdir(a.c_str()) && errno != ENOTEMPTY && errno != EEXIST ? failed(errno, "cannot remove the folder", step.a) : Result<>();
    case Verb::folder:
        return make_folders(a);
    case Verb::turn: {
        const std::string b = at(step.b);
        if (!here || !S_ISDIR(here->st_mode) || !is_link(b)) return {};
        // On the way back the link leads to itself until then.
        if (const auto other = status(b); other && (other->st_dev != here->st_dev || other->st_ino != here->st_ino)) return {};
        return ::renameat2(AT_FDCWD, a.c_str(), AT_FDCWD, b.c_str(), RENAME_EXCHANGE) ? failed(errno, "cannot exchange", b) : Result<>();
    }
    case Verb::rest: {
        if (!here || !S_ISDIR(here->st_mode) || !stuck(a)) return {};
        if (auto done = rename_to(a, at(step.b)); !done) return done;
        return fail("a folder of another account in ~/" + step.a + " is in ~/" + step.b + " now");
    }
    }
    return {};
}

void Journal::sweep() const {
    for (const Step &step : list) {
        if (step.verb == Verb::text) ::unlink(half_of(real_path(at(step.a))).c_str());
        if (step.verb == Verb::aim) ::unlink(half_of(at(step.a)).c_str());
    }
}

std::vector<std::string> Journal::carry_out() const {
    std::vector<std::string> bad;
    for (const Step &step : list)
        if (auto done = apply(step); !done) bad.push_back(done.error().text);
    if (auto done = all_on_disk(folder); !done) bad.push_back(done.error().text);
    if (bad.empty())
        if (auto done = mark("done"); !done) bad.push_back(done.error().text);
    return bad;
}

}
