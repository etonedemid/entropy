// Author: etonedemid
// The screensaver, and the camera's small window.
#include "moves.hpp"
#include "parse.hpp"
#include <entropy/text.hpp>
#include <sys/file.h>

using namespace entropy;

namespace moves {
namespace {

// The name by which the lock, waking and the idle service find the screensaver.
constexpr std::string_view saver_name = "/usr/lib/entropy/entropy-screensaver";
constexpr std::string_view saver_usage = "Usage: entropy-launch-screensaver [force] [--input PATH]";

// The first 64 KiB of a plain file. What is no plain file, a pipe or a device, gives nothing and never makes us wait.
std::string beginning(const std::string &path) {
    const auto fd = open_file(path);
    if (!fd) return "";
    std::string text(saver_read, '\0');
    std::size_t have = 0;
    while (have < text.size()) {
        const ssize_t n = ::read(fd->get(), &text.at(have), text.size() - have);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        have += static_cast<std::size_t>(n);
    }
    text.resize(have);
    return text;
}
// The person's own text, when it is another one than a new home gets.
std::string own_text() {
    const std::string path = in_home(".config/entropy/branding/screensaver.txt");
    if (!is_file(path)) return "";
    const std::string own = beginning(path);
    return own == beginning("/etc/skel/.config/entropy/branding/screensaver.txt") ? "" : own;
}
// `sed -n 's/^\(box|faint|dim|hot|text|pale\)=//p' | paste -sd' '`
std::string shades() {
    const std::string palette = text_of(in_home(".local/state/entropy/look/palette"), 1U << 16U);
    std::string out;
    bool first = true;
    for (std::string_view line : lines(palette))
        for (std::string_view name : {"box=", "faint=", "dim=", "hot=", "text=", "pale="})
            if (line.starts_with(name)) {
                if (!first) out += ' ';
                out += line.substr(name.size());
                first = false;
            }
    return out;
}

// The lock the script holds through its descriptor 9, which the screensaver keeps until it ends.
bool alone() {
    const std::string path = or_else("XDG_RUNTIME_DIR", "/tmp") + "/entropy-screensaver.lock";
    Fd fd(open_raw(AT_FDCWD, path, O_WRONLY | O_CREAT | O_NOCTTY | O_NONBLOCK));
    if (!fd || ::flock(fd.get(), LOCK_EX | LOCK_NB)) return false;
    if (fd.get() == 9) return ::fcntl(9, F_SETFD, 0) == 0 && fd.release() == 9;
    return ::dup2(fd.get(), 9) == 9;
}

int dispatch(const std::string &lua, const std::string &plain) {
    if (took(hypr("/dispatch " + lua))) return 0;
    const auto answer = hypr("/dispatch " + plain);
    if (took(answer)) return 0;
    if (answer) note(*answer);
    return 7;       // hyprctl's code for that
}

}

int screensaver(Words words) {
    bool force = false;
    std::optional<std::string> input;
    for (auto at = words.begin(); at != words.end(); ++at) {
        const std::string &word = *at;
        if (word == "force") force = true;
        else if ((word == "--input" || word == "-i") && std::next(at) != words.end()) input = *++at;
        else if (word.starts_with("--input=")) input = word.substr(8);
        else if (word == "--help") return print_line(std::string(saver_usage)), 0;
        else return note(std::string(saver_usage)), 2;
    }
    if (!force && switched("screensaver-off")) return 0;
    if (!alone()) return 0;
    if (hypr("j/getoption animations:enabled").value_or("").contains("\"bool\": false")) ::setenv("ENTROPY_STILL", "1", 1);
    ::setenv("ENTROPY_INK", shades().c_str(), 1);
    for (const char *name : {"QS_DISABLE_FILE_WATCHER", "QS_NO_RELOAD_POPUP", "QS_DISABLE_CRASH_HANDLER"}) ::setenv(name, "1", 1);
    // Its own text, cleaned here: the screensaver only draws.
    const std::string text = saver_text(input ? beginning(*input) : own_text());
    if (input && text.empty()) note("Nothing to show in " + *input);
    if (text.empty()) ::unsetenv("ENTROPY_SAVER_TEXT");
    else ::setenv("ENTROPY_SAVER_TEXT", text.c_str(), 1);
    List argv{std::string(saver_name), "-p", "/usr/share/entropy/screensaver"};
    std::signal(SIGPIPE, SIG_DFL);
    auto pointers = detail::pointers(argv);
    ::execvp("quickshell", pointers.data());
    note("cannot start quickshell: " + std::generic_category().message(errno));
    return 127;
}

int webcam_list(Words) {
    const auto list = said({"v4l2-ctl", "--list-devices"}, seconds(10));
    std::size_t group = static_cast<std::size_t>(-1);
    for (const auto &device : video_devices(list.text)) {
        if (device.group == group) continue;        // one for each camera
        if (!takes_pictures(said({"v4l2-ctl", "--device", device.path, "--info"}, seconds(5)).text)) continue;
        group = device.group;
        print_line(device.path + "  " + device.name);
    }
    return 0;
}

int webcam_resize(Words words) {
    const std::string action = words.empty() ? "" : words.front();
    if (!std::ranges::contains(std::to_array<std::string_view>({"smaller", "larger", "reset", "small", "medium", "large"}), action)) {
        note("Usage: entropy-capture-webcam-resize <smaller|larger|reset|small|medium|large>");
        return 1;
    }
    const auto now = webcam_window(hypr("j/clients").value_or(""));
    if (!now) return 0;
    const auto screen = monitor_area(hypr("j/monitors").value_or(""), now->monitor);
    if (!screen) return 0;
    // The corner of the recorded region where there is one, else of the monitor.
    const std::string region = or_else("XDG_RUNTIME_DIR", or_else("XDG_STATE_HOME", in_home(".local/state")) + "/entropy") + "/entropy-screenrecord-region";
    const Area anchor = is_file(region) ? recorded_region(text_of(region, 256)).value_or(*screen) : *screen;
    const Area to = placed(action, *now, anchor);
    const std::string window = "address:" + now->address, w = std::to_string(to.width), h = std::to_string(to.height), x = std::to_string(to.x), y = std::to_string(to.y);
    if (const int code = dispatch("hl.dsp.window.resize({ window = \"" + window + "\", x = " + w + ", y = " + h + " })", "resizewindowpixel exact " + w + " " + h + "," + window)) return code;
    return dispatch("hl.dsp.window.move({ window = \"" + window + "\", x = " + x + ", y = " + y + " })", "movewindowpixel exact " + x + " " + y + "," + window);
}

}
