// Author: etonedemid
#include "act.hpp"
#include "clip.hpp"
#include "pick.hpp"
#include <ctime>

using namespace entropy;

namespace capture {
namespace {

std::string now(const char *how) {
    const std::time_t second = std::time(nullptr);
    std::tm parts{};
    ::localtime_r(&second, &parts);
    std::array<char, 64> out{};
    return {out.data(), std::strftime(out.data(), out.size(), how, &parts)};
}

// A new file of this name, or of the next one: two pictures in one second are two pictures.
Result<std::string> save(const std::string &folder, const std::string &name, std::string_view ending, std::string_view what) {
    if (auto done = make_folders(folder); !done) return std::unexpected(std::move(done.error()));
    const std::string beside = folder + "/." + name + ".new-" + std::to_string(::getpid());
    auto written = create_file(beside, what);
    for (int i = 1; written && i < 100; ++i) {
        const std::string path = folder + "/" + name + (i > 1 ? "-" + std::to_string(i) : "") + std::string(ending);
        if (!::renameat2(AT_FDCWD, beside.c_str(), AT_FDCWD, path.c_str(), RENAME_NOREPLACE)) return path;
        // A file system without that: a second name, which fails too when there is one already.
        if (errno == EINVAL && !::link(beside.c_str(), path.c_str())) { ::unlink(beside.c_str()); return path; }
        if (errno != EEXIST) written = failed(errno, "cannot name", path);
    }
    ::unlink(beside.c_str());
    return written ? Result<std::string>(fail("there are too many pictures of this second")) : std::unexpected(std::move(written.error()));
}

void tell_person(std::vector<std::string> words) {
    words.insert(words.begin(), {"notify-send", "-a", "Screenshot"});
    if (auto done = run({.words = std::move(words)}); !done) note(done.error().text);
}
int not_saved(const std::string &why, const std::string &where) {
    note(why);
    tell_person({"-u", "critical", "The picture was not saved", where});
    return 1;
}

int not_copied(const std::string &why, std::string_view what) {
    note(why);
    tell_person({"-u", "critical", std::string(what)});
    return 1;
}

constexpr std::string_view editor = "/usr/lib/entropy/capture-edit";

// The part of the screen that is picked, as a PNG; "" when it was none.
Result<std::string> picked(Mode mode) {
    auto taken = take(mode, false);
    if (!taken) return std::unexpected(std::move(taken.error()));
    if (!*taken) return std::string();
    std::string out = png((*taken)->picture());
    if (out.empty()) return fail("there is no memory for the picture");
    return out;
}
}

int shot(Texts words) {
    Mode mode = Mode::smart;
    bool fullscreen = false, copy = false, keep = false, edit = false;
    for (const auto &word : words) {
        if (word == "copy") copy = true;
        else if (word == "save") keep = true;
        else if (word == "edit") edit = true;
        else if (word == "region") mode = Mode::region, fullscreen = false;
        else if (word == "windows") mode = Mode::windows, fullscreen = false;
        else if (word == "smart") mode = Mode::smart, fullscreen = false;
        else if (word == "fullscreen") fullscreen = true;
    }
    if (!copy && !keep) copy = keep = true;
    keep = keep || edit;                        // the editor opens a file
    const std::string folder = from_root(or_else("ENTROPY_SCREENSHOT_DIR", user_folder("XDG_PICTURES_DIR", "Pictures") + "/Screenshots"));
    auto taken = take(mode, fullscreen);
    if (!taken) return not_saved(taken.error().text, folder);
    if (!*taken) return 0;
    const std::string picture = png((*taken)->picture());
    taken->reset();                             // hundreds of megabytes on a large screen
    if (picture.empty()) return not_saved("there is no memory for the picture", folder);
    std::string file;
    if (keep) {
        auto saved = save(folder, now("%Y-%m-%d_%H-%M-%S"), ".png", picture);
        if (!saved) return not_saved(saved.error().text, folder);
        file = std::move(*saved);
    }
    // Whoever pastes now would get what he copied before.
    int code = 0;
    if (copy)
        if (auto done = to_clipboard(picture, "image/png"); !done) code = not_copied(done.error().text, "The picture was not copied");
    if (edit) return std::max(code, become({std::string(editor), file}));
    if (keep) notice({"--app-name", "Screenshot", "--image", file, std::string(base_name(file)), "--action", word("screenshotEdit"), std::string(editor), "--action", word("screenshotOpen"), "xdg-open", "--with", file});
    else if (!code) tell_person({"Copied"});
    return code;
}

namespace {
// The picture stands for a program that asked for that, which ends us when it has what it wants.
constexpr auto longest_hold = std::chrono::seconds(120);

struct Asked {
    Mode mode = Mode::smart;
    bool fullscreen = false, stand = false, match = false;
};
std::string place_of(const Asked &asked, const Desk &desk, const Choice &choice) {
    if (asked.match)
        for (const auto &s : desk.screens)
            if (!s.gone && s.place == choice.place) return "monitor:" + s.name;
    return choice.place.text();
}

// We go on behind and the one that stays in front tells what was picked: its reader waits for nobody else.
int stand(const Asked &asked) {
    std::array<int, 2> ends{};
    if (::pipe2(ends.data(), O_CLOEXEC)) { note("there is no pipe left"); return 1; }
    Fd from(ends[0]), to(ends[1]);
    const pid_t child = ::fork();
    if (child < 0) { note("there is no room for a second process"); return 1; }
    if (child > 0) {
        to.reset();
        const std::string said = read_all(from, 4096, "the picker").value_or(std::string());
        print_line(said.empty() ? std::string() : std::to_string(child));
        if (said.empty()) return 1;
        print_line(said);
        return 0;
    }
    from.reset();
    if (Fd nothing(open_raw(AT_FDCWD, "/dev/null", O_RDWR)); nothing) for (const int fd : {0, 1}) (void)::dup2(nothing.get(), fd);
    auto taken = take(asked.mode, false, [&](Show &show, const Taken &t) {
        (void)write_all(to, place_of(asked, *t.desk, t.choice), "the choice");
        to.reset();
        if (Fd nothing(open_raw(AT_FDCWD, "/dev/null", O_RDWR)); nothing) (void)::dup2(nothing.get(), 2);
        show.hold(Deadline(longest_hold));
    });
    if (!taken) note(taken.error().text);
    return 0;
}
}

int region(Texts words) {
    const std::string first = words.empty() ? std::string() : words.front();
    if (first == "--take-fullscreen" || first == "--take-window") { (void)tell(first.substr(2)); return 0; }
    if (first == "--select-window") {
        const std::string where = words.size() > 1 ? words[1] : std::string();
        const bool known = std::ranges::contains(std::to_array<std::string_view>({"next", "prev", "left", "right", "up", "down"}), where);
        return tell(known ? where : "?") && !known ? 1 : 0;
    }
    Asked asked;
    for (const auto &word : words) {
        if (word == "--keep-freeze") asked.stand = true;
        else if (word == "--match-monitor") asked.match = true;
        else {
            asked.fullscreen = word == "fullscreen";
            asked.mode = word == "region" ? Mode::region : word == "windows" ? Mode::windows : Mode::smart;
        }
    }
    if (asked.fullscreen) {
        if (asked.stand) print_line("");            // nothing stands for that
        auto around = desktop();
        if (!around) { note(around.error().text); return 1; }
        auto here = std::ranges::find(around->monitors, true, &Monitor::focused);
        if (here == around->monitors.end()) return 1;
        print_line(asked.match ? "monitor:" + here->name : here->place.text());
        return 0;
    }
    if (asked.stand) return stand(asked);
    auto taken = take(asked.mode, false);
    if (!taken) { note(taken.error().text); return 1; }
    if (!*taken) return 1;
    print_line(place_of(asked, *(*taken)->desk, (*taken)->choice));
    return 0;
}

int text(Texts) {
    auto picture = picked(Mode::region);
    if (!picture) { note(picture.error().text); return 1; }
    if (picture->empty()) return 0;
    auto found = said_by({"tesseract", "stdin", "stdout", "--oem", "1", "--psm", "6", "-l", or_else("ENTROPY_OCR_LANGS", "eng"), "--dpi", "300", "-c", "preserve_interword_spaces=1"}, std::chrono::seconds(60), std::move(*picture));
    if (!found || found->empty()) return 1;
    if (auto done = to_clipboard(std::move(*found), "text/plain"); !done) return not_copied(done.error().text, "The text was not copied");
    notice({"-g", "\U000f0d11", word("textCopied")});
    return 0;
}

int qr(Texts) {
    auto picture = picked(Mode::region);
    if (!picture) { note(picture.error().text); return 1; }
    if (picture->empty()) return 0;
    // QR codes only: with the others switched on, dense content passes for an EAN or Code 39 barcode and takes over the clipboard.
    auto found = said_by({"zbarimg", "-q", "--raw", "-Sdisable", "-Sqrcode.enable", "-"}, std::chrono::seconds(30), std::move(*picture));
    const std::string sign = "\U000f0432";
    if (!found || found->empty()) {
        notice({"-g", sign, "-u", "critical", word("qrNone"), word("qrHelp")});
        return 1;
    }
    // Such a code often holds a secret, a second factor for one. So its value goes to the clipboard and nowhere else, and the history
    // of the clipboard does not keep it.
    if (auto done = to_clipboard(std::move(*found), "text/plain", true); !done) return not_copied(done.error().text, "The code was not copied");
    notice({"-g", sign, word("qrCopied")});
    return 0;
}

int color(Texts words) {
    // The same key again puts it away.
    if (!(words.size() == 1 && words.front() == "--again") && tell("cancel")) return 0;
    auto taken = take(Mode::point, false);
    if (!taken) { note(taken.error().text); return 1; }
    if (!*taken) return 1;
    const Choice &choice = (*taken)->choice;
    for (const auto &s : (*taken)->desk->screens) {
        const Box at = pixels_on(s, choice);
        if (at.empty()) continue;
        const Color c = pixel(*s.shot, at.x, at.y);
        const std::string name = hex_of(static_cast<std::uint32_t>(c.r) << 16U | static_cast<std::uint32_t>(c.g) << 8U | c.b);
        print_line(name);
        if (auto done = to_clipboard(name, "text/plain"); !done) return not_copied(done.error().text, "The color was not copied");
        if (auto done = run({.words = {"notify-send", "-a", "Entropy", "-e", "-t", "3000", name, "Copied."}}); !done) note(done.error().text);
        return 0;
    }
    return 1;
}

}
