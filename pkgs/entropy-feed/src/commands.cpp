// Author: etonedemid
// What the clipboard's panel and other programs start: one entry of the history, a text or a file goes to the clipboard, and is pasted
// or opened. What is on the clipboard has to come from a program that is there: a small one stays behind until somebody else copies.
#include "clipboard.hpp"
#include "decode.hpp"
#include "feed.hpp"
#include "selection.hpp"
#include <clocale>
#include <csignal>
#include <cwctype>
#include <entropy/hypr.hpp>
#include <entropy/run.hpp>
#include <entropy/text.hpp>
#include <sys/prctl.h>
#include <thread>

using namespace entropy;

namespace feed {
namespace {

constexpr std::uint64_t most_file = 2ULL << 30U;

int complain(std::string_view text) { (void)write_all(STDERR_FILENO, std::string(text) + "\n", "the terminal"); return 1; }

std::string history() { return environment("HOME") + "/.local/state/entropy/clipboard-history.json"; }
std::string state() {
    const std::string folder = environment("XDG_STATE_HOME");
    return (folder.empty() ? environment("HOME") + "/.local/state" : folder) + "/entropy";
}

// An entry of the history by its place, without keeping the others. The errors are jq's exit codes, as callers had them.
Result<Json> entry(const std::string &place) {
    const auto code = [](int number) { return std::unexpected(Error{"", number}); };
    if (place.empty() || !std::ranges::all_of(place, is_digit)) return code(1);
    const auto all = read_file(history(), 1U << 30U);
    if (!all) return code(1);
    if (!json_read::valid_utf8(*all)) return code(5);
    json_read::Reader in{*all};
    in.space();
    if (in.i == all->size()) return code(4);
    const bool list = in.at('[');
    Json found;
    if (!list) { if (!in.value(&found)) return code(5); }
    else {
        const auto wanted_at = number<std::uint64_t>(place);
        in.take('[');
        std::uint64_t at = 0;
        if (!in.take(']')) {
            do if (!in.value(wanted_at == at++ ? &found : nullptr)) return code(5); while (in.take(','));
            if (!in.take(']')) return code(5);
        }
    }
    in.space();
    if (in.i != all->size()) return code(5);
    if (!list && found.type != Json::Null) return code(5);
    return found;
}

// GOODS are the clipboard from here on. This program goes on; a copy of it stays behind and hands them out.
bool put_there(std::shared_ptr<const Goods> goods) {
    Loop loop;
    bool there = false;
    auto selection = Selection::open(loop, Part::clip, {{}, [&] { loop.end(0); }, [&](const std::string &) { loop.end(1); }});
    if (!selection) { complain("cannot copy: " + selection.error().text); return false; }
    (*selection)->offer(std::move(goods));
    {
        const auto late = loop.after(Part::clip, ms(2000), [&] { loop.end(1); });
        (*selection)->settled([&] { there = true; loop.end(0); });
        (void)loop.run();
    }
    if (!there) { complain("cannot copy: the compositor does not answer"); return false; }
    const pid_t child = ::fork();
    if (child < 0) return false;
    if (child > 0) return true;
    ::setsid();
    (void)!::chdir("/");
    if (const Fd nothing(open_raw(AT_FDCWD, "/dev/null", O_RDWR)); nothing) for (int fd : {0, 1, 2}) (void)::dup2(nothing.get(), fd);
    loop.go_on();
    ::_exit((*selection)->ours() ? loop.run() : 0);
}

std::shared_ptr<const Goods> goods_of(std::string text, bool secret = false) {
    auto out = std::make_shared<Goods>();
    out->secret = secret;
    const std::size_t size = text.size();
    out->pieces.push_back({names_for("text/plain"), std::make_shared<const std::string>(std::move(text)), nullptr, size});
    return out;
}

// What the shell orders: a text, or a picture of its history.
std::shared_ptr<const Goods> ordered(const Json &order) {
    if (order["type"].str() != "image") {
        const Json &text = order["text"];
        return text.is_string() && !text.text.empty() ? goods_of(text.text, order["secret"].truthy()) : nullptr;
    }
    auto file = open_file(order["path"].str());
    const auto is = file ? status(file->get()) : std::nullopt;
    const std::string kind = order["mime"].str();
    if (!is || kind.empty() || kind.size() > 256) return nullptr;
    auto out = std::make_shared<Goods>();
    out->pieces.push_back({names_for(kind), nullptr, std::make_shared<const Fd>(*std::move(file)), static_cast<std::uint64_t>(is->st_size)});
    return out;
}

// All that a pipe brings, into TO. It may be slow, and nobody may be at its other end yet.
Result<> drain(const Fd &pipe, const Fd &to, const std::string &name) {
    const Deadline deadline(ms(60000));
    std::string buffer(1U << 16U, '\0');
    for (std::uint64_t have = 0;;) {
        if (!ready(pipe, POLLIN, deadline)) return fail(name + " brings nothing");
        const ssize_t n = ::read(pipe.get(), buffer.data(), buffer.size());
        if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (n < 0) return failed(errno, "cannot read", name);
        if (n == 0) return {};
        if ((have += static_cast<std::uint64_t>(n)) > most_file) return too_large(name + " is larger than it may be");
        if (auto done = write_all(to, std::string_view(buffer).substr(0, static_cast<std::size_t>(n)), name); !done) return done;
    }
}

// The clipboard has it before the window behind the panel has the keys again. wtype waits itself: a window has to hear of its keyboard
// first, or half of the time the Shift is lost and a bare Insert arrives.
constexpr ms moment(150);
void press(std::vector<std::string> keys, ms time = ms(60000)) {
    keys.insert(keys.begin(), {"wtype", "-s", std::to_string(moment.count())});
    (void)run({.words = std::move(keys), .time = time});
}
void press_paste() { press({"-M", "shift", "-k", "Insert", "-m", "shift"}); }

// Becomes that program.
int become(std::vector<std::string> words) {
    auto pointers = detail::pointers(words);
    std::signal(SIGPIPE, SIG_DFL);
    ::execvp(pointers.front(), pointers.data());
    return complain("cannot start " + words.front()), 127;
}

std::wstring wide(std::string_view text) {
    std::wstring out;
    for (std::size_t i = 0; i < text.size();) if (const long letter = utf8_next(text, i); letter > 0) out += static_cast<wchar_t>(letter);
    return out;
}
bool space(wchar_t c) { return std::iswspace(static_cast<wint_t>(c)); }

// The first address in TEXT; or all of it, where it is a site's bare name: "example.org/page".
std::string address(std::string_view text) {
    for (std::size_t at = 0; (at = text.find("http", at)) != std::string_view::npos; ++at) {
        const std::string_view rest = text.substr(at), scheme = rest.starts_with("https://") ? "https://" : "http://";
        if (!rest.starts_with(scheme)) continue;
        std::size_t end = scheme.size();
        while (end < rest.size()) {
            std::size_t next = end;
            const long letter = utf8_next(rest, next);
            if (letter <= 0 || space(static_cast<wchar_t>(letter)) || std::string_view("\"'<>").contains(static_cast<char>(letter < 128 ? letter : 1))) break;
            end = next;
        }
        if (end > scheme.size()) return std::string(rest.substr(0, end));
    }
    std::wstring all = wide(text);
    const auto first = std::ranges::find_if_not(all, space), last = std::find_if_not(all.rbegin(), all.rend(), space).base();
    if (first >= last) return {};
    const std::wstring name(first, last), host = name.substr(0, name.find(L'/'));
    const auto letter = [](wchar_t c) { return std::iswalnum(static_cast<wint_t>(c)) != 0; };
    const std::size_t dot = host.rfind(L'.');
    if (std::ranges::any_of(name, space) || dot == std::wstring::npos || dot < 2 || host.size() - dot < 3 || !letter(host.front())) return {};
    if (!std::ranges::all_of(host, [&](wchar_t c) { return letter(c) || c == L'.' || c == L'-'; })) return {};
    if (!std::ranges::all_of(host.substr(dot + 1), [](wchar_t c) { return std::iswalpha(static_cast<wint_t>(c)) != 0; })) return {};
    std::string out = "https://";
    for (wchar_t c : name) utf8_put(out, static_cast<long>(c));
    return out;
}

}

// Started by `serve` for the shell, with the order as input: that is the clipboard until somebody else copies, or its seconds are over.
int hold(Words words) {
    sigset_t none;
    ::sigemptyset(&none);
    ::sigprocmask(SIG_SETMASK, &none, nullptr);
    ::prctl(PR_SET_NAME, "entropy-feed");       // it was started as /proc/self/exe
    ::setsid();
    (void)!::chdir("/");
    std::optional<Json> order;
    {
        const Fd in(::fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 3)), nothing(open_raw(AT_FDCWD, "/dev/null", O_RDWR));
        for (int fd : {0, 1, 2}) (void)::dup2(nothing.get(), fd);
        if (const auto text = read_all(in, 256U << 20U, "the order")) order = Json::parse(*text);
    }
    const auto goods = order ? ordered(*order) : nullptr;
    const long seconds = order ? (*order)["seconds"].integer() : 0;
    order.reset();
    if (!goods) return 1;
    Loop loop;
    auto made = Selection::open(loop, Part::clip, {{}, [&] { loop.end(0); }, [&](const std::string &) { loop.end(1); }});
    if (!made) return 1;
    Selection &selection = **made;
    auto late = loop.after(Part::clip, ms(2000), [&] { loop.end(1); });
    Loop::Timer over;
    selection.settled([&] {
        // The last entry again, now that its program is gone: not over what somebody copied in the meantime.
        if (!words.empty() && words.front() == "offer" && !selection.empty()) return loop.end(0);
        late.reset();
        selection.offer(goods);
        if (seconds > 0) over = loop.after(Part::clip, std::chrono::seconds(std::min(seconds, 86400L)), [&] {
            selection.clear();
            late = loop.after(Part::clip, ms(2000), [&] { loop.end(1); });
            selection.settled([&] { loop.end(0); });
        });
    });
    return loop.run();
}

int paste_text(Words words) {
    bool insert = false, universal = false, only = false;
    std::string place;
    for (; !words.empty(); words = words.subspan(1)) {
        const std::string &one = words.front();
        if (one == "--shift-insert") insert = true;
        else if (one == "--universal") universal = true;
        else if (one == "--copy-only") only = true;
        else if (one != "--history-index") break;
        else if (words.size() < 2) return complain("Usage: entropy-clipboard-paste-text [--shift-insert|--universal] [--copy-only] [--history-index <index>|<text>]");
        else place = words[1], words = words.subspan(1);
    }
    std::string text;
    if (!place.empty()) {
        const auto found = entry(place);
        if (!found) return found.error().code;
        if (!found->is_object() || (*found)["type"].type != Json::String || (*found)["type"].text != "text" || !(*found)["text"].is_string()) return 4;
        text = from_utf8((*found)["text"].text);
        insert = insert || !only;
    } else {
        text = words.empty() ? std::string() : words.front();
        if (text.empty()) return 1;
    }
    // Typing needs no clipboard. A paste would bring what was there before.
    if (!put_there(goods_of(text)) && (only || universal || insert)) return 1;
    if (only) return 0;
    if (universal) std::this_thread::sleep_for(moment), (void)hyprland_ask("/dispatch o.universal_paste", ms(2000));
    else if (insert) press_paste();
    else press({"--", text}, ms(60000) + ms(20) * text.size());        // wtype takes four a letter
    return 0;
}

int paste_file(Words words) {
    const bool only = !words.empty() && words.front() == "--copy-only";
    if (only) words = words.subspan(1);
    if (words.size() < 2 || words[0].empty() || words[1].empty()) return complain("Usage: entropy-clipboard-paste-file [--copy-only] <mime-type> <path>");
    const auto what = status(words[1]);
    const bool pipe = what && S_ISFIFO(what->st_mode);
    auto file = pipe ? Result<Fd>(Fd(open_raw(AT_FDCWD, words[1], O_RDONLY | O_NONBLOCK))) : open_file(words[1]);
    if (!file || !*file) return what && !pipe && !S_ISREG(what->st_mode) ? complain(words[1] + " is no file") : 1;
    // As it is now, whatever becomes of the file: on the same disk that takes no room.
    const std::string folder = state() + "/clipboard-images";
    Fd copy(open_raw(AT_FDCWD, folder, O_TMPFILE | O_RDWR, 0600));
    if (!copy) copy = Fd(::memfd_create("clipboard", MFD_CLOEXEC));
    if (!copy) return complain("cannot copy " + words[1]);
    if (auto done = pipe ? drain(*file, copy, words[1]) : copy_bytes(*file, copy, most_file, words[1]); !done) return complain(done.error().text);
    const auto is = status(copy.get());
    auto goods = std::make_shared<Goods>();
    goods->pieces.push_back({names_for(words[0]), nullptr, std::make_shared<const Fd>(std::move(copy)), is ? static_cast<std::uint64_t>(is->st_size) : 0});
    if (!put_there(std::move(goods))) return 1;
    if (!only) press_paste();
    return 0;
}

int open_entry(Words words) {
    std::string place;
    for (; !words.empty(); words = words.subspan(2)) {
        if (words.front() != "--history-index" || words.size() < 2) return complain("Usage: entropy-clipboard-open --history-index <index>");
        place = words[1];
    }
    const auto found = entry(place);
    if (!found || !found->is_object()) return 1;
    const std::string kind = (*found)["type"].is_string() ? (*found)["type"].text : "";
    if (const Json &path = (*found)["path"]; kind == "image" && path.is_string()) {
        if (::access(path.text.c_str(), R_OK)) return 1;
        return become({"xdg-open", path.text});
    }
    if (kind != "text" || !(*found)["text"].is_string()) return 1;
    std::string text = from_utf8((*found)["text"].text);
    std::erase(text, '\0');
    std::setlocale(LC_CTYPE, "");
    if (std::string url = address(text); !url.empty()) return become({"entropy-launch-browser", std::move(url)});
    const std::string folder = state() + "/clipboard-open";
    if (auto made = make_folders(folder); !made) return complain(made.error().text);
    std::string path = folder + "/clipboard.XXXXXX.txt";
    const Fd file(::mkostemps(path.data(), 4, O_CLOEXEC));
    if (!file || !write_all(file, text, path)) {
        if (file) ::unlink(path.c_str());
        return complain("cannot write " + path);
    }
    return become({"entropy-launch-editor", path});
}

}
