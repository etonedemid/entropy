// Author: etonedemid
#include "selection.hpp"
#include <algorithm>
#include <cstring>
#include <entropy/files.hpp>
#include <entropy/socket.hpp>
#include <ranges>

using namespace entropy;

namespace feed {
namespace {

// The numbers of the two protocols are the same, but for who may ask for what.
namespace ask {
    enum : std::uint16_t { sync = 0, registry = 1, bind = 0, make_source = 0, device = 1, select = 0, name = 0, forget_source = 1, receive = 0, forget_offer = 1, forget_device = 1 };
}
namespace say_ {
    enum : std::uint16_t { error = 0, gone = 1, global = 0, global_gone = 1, offer = 0, selection = 1, finished = 2, primary = 3, kind = 0, send = 0, cancelled = 1 };
}
constexpr std::string_view modern_name = "ext_data_control_manager_v1", old_name = "zwlr_data_control_manager_v1";
constexpr std::uint32_t first_of_theirs = 0xff000000;      // numbers the compositor gives out
constexpr std::size_t most_offers = 64, most_kinds = 256, longest_kind = 512, most_writers = 32, most_fds = 28;

void also(std::vector<std::string> &all, std::string_view one) { if (!std::ranges::contains(all, one)) all.emplace_back(one); }

}

bool is_text_kind(std::string_view kind) {
    // wl-copy's own rule.
    if (kind.starts_with("text/") || kind == "TEXT" || kind == "STRING" || kind == "UTF8_STRING" || kind.contains("json")) return true;
    return std::ranges::any_of(std::to_array<std::string_view>({"script", "xml", "yaml", "csv", "ini", "pgp-keys"}), [&](auto end) { return kind.ends_with(end); }) || kind.contains("application/vnd.ms-publisher");
}

std::vector<std::string> names_for(const std::string &kind) {
    std::vector<std::string> out{kind};
    if (is_text_kind(kind)) for (std::string_view more : {"text/plain", "text/plain;charset=utf-8", "TEXT", "STRING", "UTF8_STRING"}) also(out, more);
    return out;
}

std::vector<std::string> Goods::kinds() const {
    std::vector<std::string> out;
    for (const Piece &p : pieces) for (const auto &k : p.kinds) also(out, k);
    if (secret) also(out, secret_hint);
    return out;
}

const Piece *Goods::of(std::string_view kind) const {
    for (const Piece &p : pieces) if (std::ranges::contains(p.kinds, kind)) return &p;
    return pieces.empty() ? nullptr : &pieces.front();      // as wl-copy, whatever was asked for
}

bool Offer::has(std::string_view kind) const { return std::ranges::contains(kinds, kind); }

Result<std::unique_ptr<Selection>> Selection::open(Loop &loop, Part part, News news) {
    std::string display = environment("WAYLAND_DISPLAY");
    if (display.empty()) display = "wayland-0";
    if (!display.starts_with('/')) {
        const std::string folder = environment("XDG_RUNTIME_DIR");
        if (folder.empty()) return entropy::fail("there is no XDG_RUNTIME_DIR");
        display = folder + "/" + display;
    }
    const Deadline deadline(ms(2000));
    auto fd = connect_unix(display, deadline);
    if (!fd) return std::unexpected(std::move(fd.error()));
    // The one wait of its own: before there is anything to serve. All later ones are the loop's.
    std::string why;
    auto broke = std::exchange(news.broke, [&why](const std::string &what) { why = what; });
    std::unique_ptr<Selection> me(new Selection(loop, part, std::move(news), std::move(*fd)));
    me->registry = me->make(Is::registry);
    me->send(Request(1, ask::registry).number(me->registry).bytes());
    bool listed = false;
    me->settled([&listed] { listed = true; });
    while (!listed && why.empty()) {
        if (!me->out.empty() && entropy::ready(me->fd, POLLOUT, deadline)) me->flush();
        if (deadline.over() || !entropy::ready(me->fd, POLLIN, deadline)) return entropy::fail("the compositor does not answer");
        me->read();
    }
    if (!why.empty()) return entropy::fail(why);
    if (!me->seat.name) return entropy::fail("the compositor has no seat");
    if (!me->modern.name && !me->old.name) return entropy::fail("the compositor lets nobody watch the clipboard");
    me->bind();
    me->heard = loop.when(part, me->fd.get(), POLLIN, [s = me.get()](short) { s->hear(); });
    me->ready = true;
    me->flush();
    if (!why.empty()) return entropy::fail(why);
    me->news.broke = std::move(broke);
    return me;
}

std::uint32_t Selection::make(Is what) {
    std::uint32_t id;
    if (free.empty()) id = next++;
    else id = free.back(), free.pop_back();
    things[id] = what;
    return id;
}

void Selection::bind() {
    const auto one = [&](const Known &known, std::string_view name, Is what) {
        const auto id = make(what);
        send(Request(registry, ask::bind).number(known.name).text(name).number(1).number(id).bytes());
        return id;
    };
    const auto the_seat = one(seat, "wl_seat", Is::seat);
    manager = modern.name ? one(modern, modern_name, Is::manager) : one(old, old_name, Is::manager);
    seat_name = the_seat;
    device = make(Is::device);
    send(Request(manager, ask::device).number(device).number(seat_name).bytes());
}

void Selection::fail(const std::string &why) {
    if (std::exchange(broken, true)) return;
    heard.reset(), room.reset();
    if (news.broke) news.broke(why);
}

void Selection::send(std::string bytes, Fd with) {
    if (broken) return;
    out.push_back({std::move(bytes), std::move(with)});
    flush();
}

void Selection::flush() {
    while (!broken && !out.empty()) {
        Parcel &first = out.front();
        const std::string_view rest = std::string_view(first.bytes).substr(sent);
        // sendmsg() only reads what it is given.
        std::string text(rest);
        iovec piece{text.data(), text.size()};
        msghdr m{};
        m.msg_iov = &piece;
        m.msg_iovlen = 1;
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int))> room_for_fd{};
        if (first.fd && sent == 0) {
            m.msg_control = room_for_fd.data();
            m.msg_controllen = room_for_fd.size();
            cmsghdr *head = CMSG_FIRSTHDR(&m);
            head->cmsg_level = SOL_SOCKET;
            head->cmsg_type = SCM_RIGHTS;
            head->cmsg_len = CMSG_LEN(sizeof(int));
            const int number = first.fd.get();
            std::memcpy(CMSG_DATA(head), &number, sizeof number);
        }
        const ssize_t n = ::sendmsg(fd.get(), &m, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) {
            if (out.size() > 10000) return fail("the compositor does not listen");
            if (!room && ready) room = loop.when(part, fd.get(), POLLOUT, [this](short) { room.reset(); flush(); });
            return;
        }
        if (n < 0) return fail("the compositor hung up");
        if ((sent += static_cast<std::size_t>(n)) < first.bytes.size()) continue;
        out.pop_front();        // the descriptor went over, ours closes
        sent = 0;
    }
}

void Selection::read() {
    std::array<char, 1U << 14U> buffer;
    alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int) * most_fds)> control{};
    iovec piece{buffer.data(), buffer.size()};
    msghdr m{};
    m.msg_iov = &piece;
    m.msg_iovlen = 1;
    m.msg_control = control.data();
    m.msg_controllen = control.size();
    ssize_t n;
    do n = ::recvmsg(fd.get(), &m, MSG_CMSG_CLOEXEC | MSG_DONTWAIT); while (n < 0 && errno == EINTR);
    if (n < 0 && errno == EAGAIN) return;
    for (cmsghdr *head = n > 0 ? CMSG_FIRSTHDR(&m) : nullptr; head; head = CMSG_NXTHDR(&m, head)) {
        if (head->cmsg_level != SOL_SOCKET || head->cmsg_type != SCM_RIGHTS) continue;
        std::array<int, most_fds> numbers{};
        const std::size_t bytes = std::min(static_cast<std::size_t>(head->cmsg_len) - CMSG_LEN(0), sizeof numbers);
        std::memcpy(numbers.data(), CMSG_DATA(head), bytes);
        for (std::size_t i = 0; i < bytes / sizeof(int); ++i) fds.emplace_back(numbers.at(i));
    }
    if (n <= 0) return fail("the compositor hung up");
    if (m.msg_flags & MSG_CTRUNC || fds.size() > 256) return fail("the compositor sends more descriptors than it may");
    in.append(buffer.data(), static_cast<std::size_t>(n));
    std::size_t done = 0;
    while (!broken) {
        Message one;
        const Cut how = cut(std::string_view(in).substr(done), one);
        if (how == Cut::broken) return fail("the compositor sends something else");
        if (how == Cut::more) break;
        done += one.size;
        take(one);
    }
    in.erase(0, done);
}

void Selection::hear() { read(); }

void Selection::settled(std::function<void()> then) {
    const auto id = make(Is::sync);
    waiting.emplace(id, std::move(then));
    send(Request(1, ask::sync).number(id).bytes());
}

void Selection::global(Body body) {
    const auto name = body.number();
    const auto what = body.text();
    const auto version = body.number();
    if (!name || !what || !version) return fail("the compositor sends something else");
    // The first of each. More seats than one are nobody's desktop here.
    if (*what == "wl_seat" && !seat.name) seat = {*name, *version};
    else if (*what == modern_name) modern = {*name, *version};
    else if (*what == old_name) old = {*name, *version};
}

void Selection::take(const Message &m) {
    if (m.object >= first_of_theirs) return announced(m);
    const auto found = things.find(m.object);
    Body body(m.body);
    switch (found == things.end() ? Is::nothing : found->second) {
    case Is::display:
        if (m.what == say_::error) {
            (void)body.number(), (void)body.number();
            return fail("the compositor refuses: " + std::string(body.text().value_or("it does not say why")));
        }
        if (const auto id = body.number(); m.what == say_::gone && id && *id > 1 && *id < next && !std::ranges::contains(free, *id)) things.erase(*id), free.push_back(*id);
        return;
    case Is::registry: if (m.what == say_::global) global(body); return;
    case Is::sync:
        if (auto at = waiting.extract(m.object)) at.mapped()();
        return;
    case Is::device:
        if (m.what == say_::offer) {
            const auto id = body.number();
            if (!id || *id < first_of_theirs) return fail("the compositor sends something else");
            if (offers.size() >= most_offers) return fail("the compositor announces more than it may");
            offers[*id] = {*id, {}};
        } else if (m.what == say_::selection) selected(body.number().value_or(0));
        else if (m.what == say_::primary) { if (const auto id = body.number(); id && *id) drop(*id); }
        else if (m.what == say_::finished) return fail("the compositor ends it");
        return;
    case Is::source: {
        const bool now_ours = source && source->id == m.object;
        if (m.what == say_::send) {
            if (fds.empty()) return fail("the compositor forgot a descriptor");
            Fd to = std::move(fds.front());
            fds.pop_front();
            if (const auto kind = body.text(); kind && now_ours) asked_for(std::string(*kind), std::move(to));
        } else if (m.what == say_::cancelled) {
            send(Request(m.object, ask::forget_source).bytes());
            if (!now_ours) return;
            source.reset();
            if (news.lost) news.lost();
        }
        return;
    }
    default: return;
    }
}

void Selection::announced(const Message &m) {
    const auto at = offers.find(m.object);
    if (at == offers.end() || m.what != say_::kind) return;
    const auto kind = Body(m.body).text();
    if (kind && !kind->empty() && kind->size() <= longest_kind && at->second.kinds.size() < most_kinds) at->second.kinds.emplace_back(*kind);
}

void Selection::drop(std::uint32_t id) {
    offers.erase(id);
    send(Request(id, ask::forget_offer).bytes());
}

void Selection::selected(std::uint32_t id) {
    if (now) { send(Request(now->id, ask::forget_offer).bytes()); now.reset(); }
    if (id) {
        const auto at = offers.find(id);
        if (at == offers.end()) return fail("the compositor sends something else");
        now = std::move(at->second);
        offers.erase(at);
    }
    // What we offer comes back to us as an offer. Nobody has to be told of that.
    if (now && source) {
        auto theirs = now->kinds, mine = source->goods->kinds();
        std::ranges::sort(theirs), std::ranges::sort(mine);
        if (theirs == mine) return;
    }
    if (news.changed) news.changed(now ? &*now : nullptr);
}

void Selection::offer(std::shared_ptr<const Goods> goods) {
    const auto id = make(Is::source);
    send(Request(manager, ask::make_source).number(id).bytes());
    for (const auto &kind : goods->kinds()) send(Request(id, ask::name).text(kind).bytes());
    source = Source{id, std::move(goods)};
    send(Request(device, ask::select).number(id).bytes());
}

void Selection::clear() { send(Request(device, ask::select).number(0).bytes()); }

void Selection::receive(std::uint32_t id, const std::string &kind, Fd to) { send(Request(id, ask::receive).text(kind).bytes(), std::move(to)); }

void Selection::asked_for(const std::string &kind, Fd to) {
    const Piece *piece = source->goods->of(kind);
    if (!piece) return;
    // Whoever pastes may take his time: he holds a descriptor and nothing else. Too many of them, and the first one goes.
    const int flags = ::fcntl(to.get(), F_GETFL);
    if (flags < 0 || ::fcntl(to.get(), F_SETFL, flags | O_NONBLOCK) < 0) return;
    if (writers.size() >= most_writers) writers.erase(writers.begin());
    auto w = std::make_shared<Writer>();
    w->to = std::move(to), w->piece = *piece;
    writers.push_back(w);
    write(std::move(w));
}

void Selection::write(std::shared_ptr<Writer> w) {
    std::string part_of_file;
    for (std::size_t round = 0; w->at < w->piece.size && round < 16; ++round) {     // the others want their turn
        std::string_view rest;
        if (w->piece.text) rest = std::string_view(*w->piece.text).substr(static_cast<std::size_t>(w->at), 1U << 16U);
        else if (w->piece.file) {
            part_of_file.resize(1U << 16U);
            const ssize_t got = ::pread(w->piece.file->get(), part_of_file.data(), part_of_file.size(), static_cast<off_t>(w->at));
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) { w->at = w->piece.size; break; }      // somebody cut it short
            rest = std::string_view(part_of_file).substr(0, static_cast<std::size_t>(got));
        }
        const ssize_t n = ::write(w->to.get(), rest.data(), rest.size());
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) break;
        if (n <= 0) { w->at = w->piece.size; break; }        // he has closed it
        w->at += static_cast<std::uint64_t>(n);
    }
    if (w->at >= w->piece.size) std::erase(writers, w);
    else if (!w->room) w->room = loop.when(part, w->to.get(), POLLOUT, [this, weak = std::weak_ptr(w)](short) { if (auto same = weak.lock()) write(std::move(same)); });
}

}
