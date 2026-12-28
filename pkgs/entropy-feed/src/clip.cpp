// Author: etonedemid
// The clipboard for the shell's history: reads what somebody copied, once, and tells the shell. What the shell wants there itself is held
// by a program of its own (`hold`, commands.cpp): it outlives this one and the shell, however those end, and is read like any other copy.
#include "clipboard.hpp"
#include "decode.hpp"
#include "feed.hpp"
#include "selection.hpp"
#include <entropy/run.hpp>
#include <fcntl.h>

using namespace entropy;

namespace feed {
namespace {

constexpr ms stall(2000), longest_read(10000);
constexpr std::size_t most_readings = 8;

class Clip final : public Place {
    // One copy of somebody's. What it brings may come in two pieces.
    struct Copy {
        std::uint64_t number = 0;
        std::size_t left = 0;
        bool any = false;
    };
    struct Reading {
        Fd from{};
        std::shared_ptr<Copy> copy{};
        std::string text{};
        std::optional<Picture> picture{};
        Loop::Watch more{};
        Loop::Timer quiet{}, end{};
    };
    Loop &loop;
    Shell &shell;
    std::string history, pictures;
    std::unique_ptr<Selection> selection;
    std::shared_ptr<Copy> latest;
    std::vector<std::shared_ptr<Reading>> readings;
    bool gone = false;      // the clipboard is empty, and the shell has not heard of it yet
    std::uint64_t copies = 0, newest = 0;       // how many there were, and which of them the newest entry came from

    void tell(std::string_view json) { shell.say("clip", json); }

    void changed(const Offer *offer) {
        latest = std::make_shared<Copy>(Copy{.number = ++copies});
        gone = !offer;
        if (!offer) { if (readings.empty()) tell(R"({"type":"empty"})"); return; }
        if (offer->has(secret_hint)) return tell(R"({"type":"sensitive"})");
        const Wanted what = wanted(offer->kinds);
        for (const auto &kind : {what.text, what.picture}) if (!kind.empty()) read(offer->id, kind, kind == what.picture);
        // Nothing could be begun: no room, or no folder for a picture.
        if (!latest->left && !(what.text.empty() && what.picture.empty())) tell(R"({"type":"failed"})");
    }

    void read(std::uint32_t offer, const std::string &kind, bool picture) {
        std::array<int, 2> ends{};
        if (::pipe2(ends.data(), O_CLOEXEC)) return;
        auto one = std::make_shared<Reading>();
        one->from = Fd(ends[0]);
        Fd to(ends[1]);
        // Only our end does not wait: the other one belongs to a program that may not know what to do then.
        if (::fcntl(one->from.get(), F_SETFL, O_NONBLOCK)) return;
        if (picture) {
            auto file = Picture::begin(pictures, kind);
            if (!file) return;
            one->picture.emplace(*std::move(file));
            (void)::fcntl(one->from.get(), F_SETPIPE_SZ, 1 << 20);
        }
        if (readings.size() >= most_readings) finish(readings.front(), false);
        one->copy = latest;
        ++latest->left;
        const std::weak_ptr weak(one);
        one->more = loop.when(Part::clip, one->from.get(), POLLIN, [this, weak](short) { if (auto same = weak.lock()) take(same); });
        one->end = loop.after(Part::clip, longest_read, [this, weak] { if (auto same = weak.lock()) finish(same, false); });
        listen(one);
        readings.push_back(std::move(one));
        selection->receive(offer, kind, std::move(to));
    }
    void listen(const std::shared_ptr<Reading> &one) {
        one->quiet = loop.after(Part::clip, stall, [this, weak = std::weak_ptr(one)] { if (auto same = weak.lock()) finish(same, false); });
    }

    void take(const std::shared_ptr<Reading> &one) {
        std::string buffer(1U << 18U, '\0');
        for (int round = 0; round < 4; ++round) {
            const ssize_t n = ::read(one->from.get(), buffer.data(), buffer.size());
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && errno == EAGAIN) break;
            if (n <= 0) return finish(one, n == 0);
            const auto part = std::string_view(buffer).substr(0, static_cast<std::size_t>(n));
            if (one->picture) { if (!one->picture->add(part)) return finish(one, false); }
            else if (one->text.size() + part.size() > most_text) return finish(one, false);
            else one->text += part;
        }
        listen(one);
    }

    // WHOLE: it came to its end. Half a copy is none.
    void finish(std::shared_ptr<Reading> one, bool whole) {
        std::erase(readings, one);
        one->more.reset(), one->quiet.reset(), one->end.reset();
        const bool late = one->copy != latest;
        std::string entry;
        if (whole && one->picture && !one->picture->empty()) entry = one->picture->keep().value_or("");
        else if (whole && !one->picture && !one->text.empty()) Json::quote(entry = R"({"type":"text","text":)", text_from(one->text), false), entry += '}';
        if (!entry.empty()) {
            // Somebody has copied again since. It goes below what came of that, if anything did; and a picture below the text that came with it.
            const bool below = newest > one->copy->number || (one->picture && one->copy->any);
            if (late || below) entry.back() = ',', entry += below ? R"("late":true,"below":true})" : R"("late":true})";
            tell(entry);
            one->copy->any = true, newest = std::max(newest, one->copy->number);
        }
        if (--one->copy->left == 0 && !one->copy->any && !late) tell(R"({"type":"failed"})");
        if (gone && readings.empty()) tell(R"({"type":"empty"})");
    }

public:
    Clip(Loop &l, Shell &s) : loop(l), shell(s) {}
    Result<> begin(const Json &order) {
        history = order["history"].str(), pictures = order["pictures"].str();
        if (!history.starts_with('/') || !pictures.starts_with('/')) return never("the history has no folder");
        if (auto done = prepare(history, pictures); !done) return done;
        auto made = Selection::open(loop, Part::clip, {[this](const Offer *o) { changed(o); }, {}, [this](const std::string &why) { loop.fail(Part::clip, why); }});
        if (!made) return std::unexpected(std::move(made.error()));
        selection = *std::move(made);
        shell.say("up", "clip");
        return {};
    }
    void order(std::string_view word, const Json &json) override {
        if (word == "forget") forget(pictures, json);
        else if (word == "copy" || (word == "offer" && selection->empty())) {
            auto made = start({.words = {"/proc/self/exe", "hold", std::string(word)}, .input = json.dump(false, true)});
            if (made) made->leave();
            else tell(R"({"type":"failed"})");
        }
    }
};

}

Started watch_clipboard(Loop &loop, Shell &shell, const Json &order) {
    auto place = std::make_unique<Clip>(loop, shell);
    if (auto done = place->begin(order); !done) return std::unexpected(std::move(done.error()));
    return place;
}

}
