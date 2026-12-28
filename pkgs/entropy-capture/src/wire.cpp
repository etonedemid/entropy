// Author: etonedemid
#include "wire.hpp"
#include <fcntl.h>

using namespace entropy;

namespace capture {
namespace {
constexpr std::size_t head = 8;
constexpr std::size_t padded(std::size_t size) { return (size + sizeof(std::size_t) - 1) / sizeof(std::size_t) * sizeof(std::size_t); }
constexpr std::size_t control_head = padded(sizeof(cmsghdr)), control_size = control_head + padded(Wire::most_files * sizeof(int));
constexpr std::size_t most_waiting = 32U << 20U;        // a compositor that is not read from hangs up long before
}

Result<Wire> Wire::open(const Deadline &deadline) {
    std::string name = environment("WAYLAND_DISPLAY"), folder = environment("XDG_RUNTIME_DIR");
    if (name.empty()) name = "wayland-0";
    if (folder.empty()) folder = "/run/user/" + std::to_string(::getuid());
    auto to = connect_unix(name.starts_with('/') ? name : folder + "/" + name, deadline);
    if (!to) return std::unexpected(std::move(to.error()));
    return Wire(std::move(*to));
}

Object Wire::make(Heard heard) {
    ++last;
    if (heard) hear(last, std::move(heard));
    return last;
}

void Wire::put(std::string &body, std::string_view text) {
    put(body, static_cast<std::uint32_t>(text.size() + 1));
    body += text;
    body.resize((body.size() / 4 + 1) * 4);             // at least the one zero that ends it
}
void Wire::put(std::string &, const Fd &file) {
    Fd copy(::fcntl(file.get(), F_DUPFD_CLOEXEC, 3));
    if (!copy) broken = "no descriptor is left for a file";
    going.push_back(std::move(copy));
}
void Wire::send(Object of, unsigned what, std::string_view body) {
    if (body.size() + head > longest) { broken = "a request is longer than it may be"; return; }
    put(out, of);
    put(out, static_cast<std::uint32_t>((body.size() + head) << 16U | what));
    out += body;
}

// sendmsg() and recvmsg() with their raw structures, in one place each. The descriptors go with the first byte that is sent: they may be
// early, only never late.
Result<> Wire::flush(const Deadline &deadline) {
    if (!broken.empty()) return fail(broken);
    while (!out.empty()) {
        iovec piece{out.data(), out.size()};
        msghdr message{};
        message.msg_iov = &piece;
        message.msg_iovlen = 1;
        alignas(cmsghdr) std::array<char, control_size> control{};
        const std::size_t files = std::min(going.size(), most_files);
        if (files) {
            cmsghdr what{};
            what.cmsg_len = control_head + files * sizeof(int);
            what.cmsg_level = SOL_SOCKET;
            what.cmsg_type = SCM_RIGHTS;
            std::string all = bytes_of(what);
            all.resize(control_head);
            for (std::size_t i = 0; i < files; ++i) all += bytes_of(going.at(i).get());
            all.resize(padded(all.size()));
            std::ranges::copy(all, control.begin());
            message.msg_control = control.data();
            message.msg_controllen = all.size();
        }
        const ssize_t n = ::sendmsg(socket.get(), &message, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) {
            if (!ready(socket, POLLOUT, deadline)) return fail("the compositor does not listen");
            continue;
        }
        if (n < 0) {
            const int code = errno;
            // It says why before it hangs up.
            while (receive().value_or(false)) {}
            if (auto last_words = hand_out(); !last_words) return last_words;
            return failed(code, "cannot speak to the compositor");
        }
        going.erase(going.begin(), going.begin() + static_cast<std::ptrdiff_t>(files));
        out.erase(0, static_cast<std::size_t>(n));
    }
    return {};
}

std::vector<int> files_in(std::string_view control) {
    std::vector<int> out;
    while (control.size() >= control_head) {
        const auto what = value_of<cmsghdr>(control);
        const std::size_t size = what.cmsg_len;
        if (size < control_head || size > control.size()) break;
        if (what.cmsg_level == SOL_SOCKET && what.cmsg_type == SCM_RIGHTS)
            for (auto rest = control.substr(control_head, size - control_head); rest.size() >= sizeof(int); rest.remove_prefix(sizeof(int))) out.push_back(value_of<int>(rest));
        control.remove_prefix(std::min(control.size(), padded(size)));
    }
    return out;
}

Result<bool> Wire::receive() {
    std::array<char, 1U << 14U> buffer;
    alignas(cmsghdr) std::array<char, control_size> control{};
    iovec piece{buffer.data(), buffer.size()};
    msghdr message{};
    message.msg_iov = &piece;
    message.msg_iovlen = 1;
    message.msg_control = control.data();
    message.msg_controllen = control.size();
    ssize_t n;
    do n = ::recvmsg(socket.get(), &message, MSG_DONTWAIT | MSG_CMSG_CLOEXEC); while (n < 0 && errno == EINTR);
    if (n < 0 && errno == EAGAIN) return false;
    if (n < 0) return failed(errno, "cannot hear the compositor");
    for (int number : files_in(std::string_view(control.data(), std::min<std::size_t>(message.msg_controllen, control.size())))) came.emplace_back(number);
    if (n == 0) return fail("the compositor hung up");
    in.append(buffer.data(), static_cast<std::size_t>(n));
    if (in.size() > most_waiting || came.size() > 1024) return fail("the compositor says more than it may");
    return true;
}

Result<> Wire::hand_out() {
    std::string all = std::exchange(in, {});
    std::string_view rest = all;
    while (rest.size() >= head) {
        Words start(rest.substr(0, head));
        const Object from = start.number();
        const std::uint32_t both = start.number();
        const std::size_t size = both >> 16U;
        if (size < head || size % 4) return fail("the compositor sent something that is no message");
        if (rest.size() < size) break;
        Words words(rest.substr(head, size - head), &came);
        rest.remove_prefix(size);
        const unsigned what = both & 0xffffU;
        if (from == 1) {
            if (what != 0) continue;                    // a number that is free again: we take none twice
            const Object about = words.number();
            const std::uint32_t code = words.number();
            return fail("the compositor refused a request of object " + std::to_string(about) + " (" + std::to_string(code) + "): " + std::string(words.text()));
        }
        auto found = objects.find(from);
        if (found == objects.end()) continue;
        const auto heard = found->second;               // it may forget itself while it runs
        if (*heard) (*heard)(what, words);
        if (!words.fine()) return fail("the compositor sent an event that is cut off");
    }
    in.insert(0, rest);
    return broken.empty() ? Result<>() : fail(broken);
}

Result<> Wire::take() {
    for (;;) {
        auto more = receive();
        // What it said before it hung up comes first.
        if (!more) { if (auto done = hand_out(); !done) return done; return std::unexpected(std::move(more.error())); }
        if (!*more) return hand_out();
        if (in.size() > (1U << 20U)) if (auto done = hand_out(); !done) return done;
    }
}
Result<bool> Wire::turn(const Deadline &deadline) {
    if (auto done = flush(deadline); !done) return std::unexpected(std::move(done.error()));
    if (!ready(socket, POLLIN, deadline)) return false;
    if (auto done = take(); !done) return std::unexpected(std::move(done.error()));
    return true;
}
Result<> Wire::round(const Deadline &deadline) {
    auto done = std::make_shared<bool>(false);
    Object back = 0;
    back = make([done](unsigned, Words &words) { (void)words.number(); *done = true; });
    ask(1, 0, back);
    while (!*done) {
        if (deadline.over()) return fail("the compositor does not answer");
        auto more = turn(deadline);
        if (!more) return std::unexpected(std::move(more.error()));
        if (!*more) return fail("the compositor does not answer");
    }
    forget(back);
    return {};
}

}
