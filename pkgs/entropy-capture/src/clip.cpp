// Author: etonedemid
#include "clip.hpp"
#include "screens.hpp"
#include <sys/sendfile.h>

using namespace entropy;

namespace capture {
namespace {
constexpr auto slow = std::chrono::seconds(60);     // so long somebody may read nothing before we hang up
constexpr std::string_view secret_type = "x-kde-passwordManagerHint";

// One that pastes. Several may at once, and none keeps another waiting.
struct Reader {
    Fd to;
    off_t have = 0;
    bool secret = false;            // wants only the word that it is one
    Deadline patience{slow};
};

// True when it is done, or gone.
bool give(Reader &r, off_t size) {
    if (r.secret) { (void)write_all(r.to, "secret", "the clipboard"); return true; }
    while (r.have < size) {
        const ssize_t n = ::sendfile(r.to.get(), 0, &r.have, static_cast<std::size_t>(size - r.have));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) return false;
        if (n <= 0) return true;
        r.patience = Deadline(slow);
    }
    return true;
}
}

Result<> to_clipboard(std::string what, std::string_view type, bool secret) {
    std::vector<std::string> words{self(), "hold-clipboard"};
    if (secret) words.emplace_back("--secret");
    if (type.starts_with("text/plain")) words.insert(words.end(), {"text/plain", "text/plain;charset=utf-8", "TEXT", "STRING", "UTF8_STRING"});
    else words.emplace_back(type);
    auto child = start({.words = std::move(words), .input = std::move(what), .answer = true, .complain = true});
    if (!child) return std::unexpected(std::move(child.error()));
    const Deadline deadline(std::chrono::seconds(5));
    // It says one letter when the clipboard is ours, and nothing when that failed.
    std::array<char, 1> said{};
    ssize_t n = -1;
    if (ready(child->out, POLLIN, deadline)) do n = ::read(child->out.get(), said.data(), said.size()); while (n < 0 && errno == EINTR);
    if (n != 1) return fail("the clipboard did not take it");
    child->leave();
    return {};
}

int hold_clipboard(Texts words) {
    // Whoever started us, a terminal too, may go, and so may the disk we were started from.
    std::signal(SIGHUP, SIG_IGN);
    (void)!::chdir("/");
    const bool secret = !words.empty() && words.front() == "--secret";
    if (secret) words = words.subspan(1);
    const auto data = status(0);
    if (words.empty() || !data || !S_ISREG(data->st_mode)) { note("hold-clipboard needs a type, and a file to read"); return 2; }

    const Deadline deadline(std::chrono::seconds(5));
    auto wire = Wire::open(deadline);
    if (!wire) { note(wire.error().text); return 1; }
    Desk desk(std::move(*wire));
    if (auto done = desk.begin(deadline, false); !done) { note(done.error().text); return 1; }
    // The older protocol has another name and the same numbers.
    std::string kind = "ext_data_control_manager_v1";
    if (!desk.has(kind)) kind = "zwlr_data_control_manager_v1";
    const Object manager = desk.bind(kind, 1), seat = desk.bind("wl_seat", 1);
    if (!manager || !seat) { note("the compositor lets nobody hold its clipboard"); return 1; }

    using namespace protocol;
    std::list<Reader> readers;
    bool ours = true;
    const Object source = desk.wire.make([&](unsigned what, Words &w) {
        if (what == ext_data_control_source_v1::cancelled) { ours = false; return; }
        if (what != ext_data_control_source_v1::send) return;
        const std::string type(w.text());
        Reader r;
        r.to = w.file();
        if (!r.to || readers.size() >= 64) return;
        r.secret = secret && type == secret_type;
        (void)::fcntl(r.to.get(), F_SETFL, O_NONBLOCK);
        readers.push_back(std::move(r));
    });
    const Object device = desk.wire.make([&](unsigned what, Words &) { if (what == ext_data_control_device_v1::finished) ours = false; });
    desk.wire.ask(manager, ext_data_control_manager_v1::create_data_source, source);
    desk.wire.ask(manager, ext_data_control_manager_v1::get_data_device, device, seat);
    for (const auto &type : words) desk.wire.ask(source, ext_data_control_source_v1::offer, type);
    if (secret) desk.wire.ask(source, ext_data_control_source_v1::offer, secret_type);
    desk.wire.ask(device, ext_data_control_device_v1::set_selection, source);
    if (auto done = desk.wire.round(deadline); !done) { note(done.error().text); return 1; }
    (void)write_all(1, ".", "the answer");
    if (Fd nothing(open_raw(AT_FDCWD, "/dev/null", O_RDWR)); nothing) for (const int fd : {1, 2}) (void)::dup2(nothing.get(), fd);

    while (ours || !readers.empty()) {
        std::erase_if(readers, [&](Reader &r) { return r.patience.over() || give(r, data->st_size); });
        if (!desk.wire.flush(Deadline(std::chrono::seconds(5)))) return 0;
        std::vector<pollfd> ends{{desk.wire.fd(), POLLIN, 0}};
        int wait = -1;
        for (const auto &r : readers) ends.push_back({r.to.get(), POLLOUT, 0}), wait = wait < 0 ? r.patience.left() : std::min(wait, r.patience.left());
        if (!ours && readers.empty()) break;
        if (::poll(ends.data(), ends.size(), wait) < 0 && errno != EINTR) return 1;
        // The compositor went, and the clipboard with it.
        if (ends.front().revents && !desk.wire.take()) return 0;
    }
    return 0;
}

}
