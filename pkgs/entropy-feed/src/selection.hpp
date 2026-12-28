// Author: etonedemid
// The clipboard as the compositor has it: ext-data-control, or wlroots' older protocol of the same shape. Spoken here without
// libwayland, so that a paste starts in a millisecond and every byte from outside goes through wire.hpp.
#pragma once
#include "loop.hpp"
#include "wire.hpp"
#include <cstdint>
#include <deque>
#include <entropy/owned.hpp>
#include <map>
#include <memory>

namespace feed {

inline constexpr std::string_view secret_hint = "x-kde-passwordManagerHint";

// One thing under several names. Either text or a file, which is read when somebody pastes it.
struct Piece {
    std::vector<std::string> kinds{};
    std::shared_ptr<const std::string> text{};
    std::shared_ptr<const entropy::Fd> file{};
    std::uint64_t size = 0;
};
struct Goods {
    std::vector<Piece> pieces{};
    bool secret = false;
    [[nodiscard]] std::vector<std::string> kinds() const;
    [[nodiscard]] const Piece *of(std::string_view kind) const;
};
// The names wl-copy offers for a kind: a text has all the usual ones.
bool is_text_kind(std::string_view kind);
std::vector<std::string> names_for(const std::string &kind);

struct Offer {
    std::uint32_t id = 0;
    std::vector<std::string> kinds{};
    [[nodiscard]] bool has(std::string_view kind) const;
};

class Selection {
public:
    struct News {
        std::function<void(const Offer *)> changed;     // somebody copied; nullptr: the clipboard is empty
        std::function<void()> lost;                     // what we offered is no longer the clipboard
        std::function<void(const std::string &)> broke;
    };
    // Connects, and waits until the compositor has said whether it can do this.
    static entropy::Result<std::unique_ptr<Selection>> open(Loop &loop, Part part, News news);
    ~Selection() = default;
    Selection(const Selection &) = delete;
    Selection &operator=(const Selection &) = delete;

    // From now on GOODS are the clipboard, until somebody else copies.
    void offer(std::shared_ptr<const Goods> goods);
    void clear();
    // The owner of the clipboard writes it into TO.
    void receive(std::uint32_t offer, const std::string &kind, entropy::Fd to);
    // THEN once the compositor has dealt with all that was asked so far.
    void settled(std::function<void()> then);
    [[nodiscard]] const Goods *ours() const { return source ? source->goods.get() : nullptr; }
    [[nodiscard]] bool empty() const { return !now; }

private:
    enum class Is : unsigned char { nothing, display, registry, sync, seat, manager, device, source };
    struct Source {
        std::uint32_t id;
        std::shared_ptr<const Goods> goods;
    };
    // A paste under way.
    struct Writer {
        entropy::Fd to;
        Piece piece;
        std::uint64_t at = 0;
        Loop::Watch room{};
    };
    struct Parcel {
        std::string bytes;
        entropy::Fd fd{};
    };

    Loop &loop;
    Part part;
    News news;
    entropy::Fd fd;
    std::string in;
    std::deque<entropy::Fd> fds;        // came along with IN, in order
    std::deque<Parcel> out;
    std::size_t sent = 0;               // of the first one
    std::map<std::uint32_t, Is> things;
    std::vector<std::uint32_t> free;
    std::uint32_t next = 2;
    std::uint32_t registry = 0, manager = 0, device = 0, seat_name = 0;
    struct Known { std::uint32_t name = 0, version = 0; };
    Known seat, modern, old;
    bool ready = false, broken = false;
    std::map<std::uint32_t, Offer> offers;      // announced, and not yet the clipboard
    std::optional<Offer> now;
    std::optional<Source> source;
    std::map<std::uint32_t, std::function<void()>> waiting;
    std::vector<std::shared_ptr<Writer>> writers;
    Loop::Watch heard, room;

    Selection(Loop &l, Part p, News n, entropy::Fd from) : loop(l), part(p), news(std::move(n)), fd(std::move(from)) { things.emplace(1, Is::display); }
    std::uint32_t make(Is what);
    void send(std::string bytes, entropy::Fd with = {});
    void flush();
    void hear();
    void read();
    void take(const Message &m);
    void global(Body body);
    void announced(const Message &m);
    void selected(std::uint32_t id);
    void drop(std::uint32_t offer_id);
    void asked_for(const std::string &kind, entropy::Fd to);
    void write(std::shared_ptr<Writer> w);
    void bind();
    void fail(const std::string &why);
};

}
