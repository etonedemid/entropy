// Author: etonedemid
// The socket the shell knocks at. It says "saver" or "input" and then reads one line of JSON for every change; what it says after that goes
// to the helper. "old": a script does that work, and the shell starts it itself.
#pragma once
#include "helper.hpp"
#include "orders.hpp"
#include <list>
#include <sys/socket.h>
#include <sys/un.h>

namespace entropy::session {

class Door {
    struct Guest {
        Fd fd, mouth;       // the same socket twice: the loop waits for one thing on each
        std::string word, heard, left;      // LEFT: what did not go out yet
        Source hears, speaks;
    };
    Loop &loop;
    Place &place;
    Fd listening;
    std::string path;
    std::function<Helper *(const std::string &)> find;
    std::list<Guest> guests;
    Source knocks;
    static constexpr std::size_t most = 32, most_left = 32U << 20U;

    void count(const std::string &word) {
        if (Helper *helper = find(word)) helper->run([&] { helper->readers(static_cast<std::size_t>(std::ranges::count(guests, word, &Guest::word))); });
    }
    void gone(std::list<Guest>::iterator guest) {
        std::string word = guest->word;
        guests.erase(guest);
        if (!word.empty()) count(word);
    }
    // False when the guest is gone.
    bool say(std::list<Guest>::iterator guest, std::string_view text) {
        if (guest->left.empty()) {
            ssize_t sent;
            do sent = ::send(guest->fd.get(), text.data(), text.size(), MSG_NOSIGNAL | MSG_DONTWAIT); while (sent < 0 && errno == EINTR);
            if (sent < 0 && errno != EAGAIN) return gone(guest), false;
            text.remove_prefix(static_cast<std::size_t>(std::max<ssize_t>(sent, 0)));
            if (text.empty()) return true;
        }
        guest->left += text;
        if (guest->left.size() > most_left) return gone(guest), false;
        if (!guest->speaks) guest->speaks = loop.when(place, guest->mouth.get(), EPOLLOUT, [this, guest](std::uint32_t) {
            ssize_t sent = ::send(guest->fd.get(), guest->left.data(), guest->left.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
            if (sent < 0 && (errno == EAGAIN || errno == EINTR)) return;
            if (sent < 0) return gone(guest);
            guest->left.erase(0, static_cast<std::size_t>(sent));
            if (guest->left.empty()) guest->speaks.reset();
        });
        return true;
    }
    void order(std::list<Guest>::iterator guest, const std::string &line) {
        if (!guest->word.empty()) {
            if (Helper *helper = find(guest->word)) helper->run([&] { helper->heard(line); });
            return;
        }
        guest->word = line.empty() ? "?" : line;
        Helper *helper = find(line);
        if (!helper) { say(guest, "old\n"); return; }
        std::string now = helper->now();
        if (!now.empty() && !say(guest, now + "\n")) return;
        count(line);
    }
    void hear(std::list<Guest>::iterator guest) {
        std::array<char, 1024> buffer;
        ssize_t got = ::recv(guest->fd.get(), buffer.data(), buffer.size(), MSG_DONTWAIT);
        if (got < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (got <= 0) return gone(guest);
        std::vector<std::string> orders;
        take_lines(guest->heard, std::string_view(buffer.data(), static_cast<std::size_t>(got)), [&](const std::string &line) { orders.push_back(line); });
        int fd = guest->fd.get();
        for (const std::string &line : orders) {
            // An order may have been the last one of this guest.
            auto still = std::ranges::find_if(guests, [&](const Guest &g) { return g.fd.get() == fd; });
            if (still == guests.end()) return;
            order(still, line);
        }
    }
    void open() {
        Fd fd(::accept4(listening.get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK));
        if (!fd) return;
        ucred who{};
        socklen_t size = sizeof who;
        if (::getsockopt(fd.get(), SOL_SOCKET, SO_PEERCRED, &who, &size) || who.uid != ::getuid() || guests.size() >= most) return;
        auto guest = guests.emplace(guests.end());
        guest->fd = std::move(fd);
        guest->mouth = Fd(::fcntl(guest->fd.get(), F_DUPFD_CLOEXEC, 3));
        guest->hears = loop.when(place, guest->fd.get(), EPOLLIN, [this, guest](std::uint32_t) { hear(guest); });
    }

public:
    // LISTEN: the socket systemd has open for us; without one we make it.
    Door(Loop &in, Place &from, Fd listen, std::function<Helper *(const std::string &)> who) : loop(in), place(from), listening(std::move(listen)), find(std::move(who)) {
        if (!listening) {
            path = runtime() + "/entropy/session.sock";
            sockaddr_un address{};
            address.sun_family = AF_UNIX;
            std::span room(address.sun_path);
            if (path.size() >= room.size()) return;
            std::ranges::copy(path, room.begin());
            (void)::unlink(path.c_str());
            Fd made(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
            if (!made || ::bind(made.get(), reinterpret_cast<const sockaddr *>(&address), sizeof address) || ::listen(made.get(), 16)) {
                log("the shell cannot reach us: " + std::generic_category().message(errno));
                return;
            }
            (void)::chmod(path.c_str(), 0600);
            listening = std::move(made);
        }
        (void)::fcntl(listening.get(), F_SETFL, O_NONBLOCK);
        knocks = loop.when(place, listening.get(), EPOLLIN, [this](std::uint32_t) { open(); });
    }
    void tell(const std::string &word, const std::string &line) {
        for (auto guest = guests.begin(); guest != guests.end();) {
            auto now = guest++;
            if (now->word == word) say(now, line + "\n");
        }
    }
    // Its helper is gone: those who read it are told, and help themselves.
    void leave(const std::string &word) { tell(word, "old"); }
};

}
