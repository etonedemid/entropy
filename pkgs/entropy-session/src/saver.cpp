// Author: etonedemid
// org.freedesktop.ScreenSaver, by which browsers and players hold the screen on. The shell reads who holds it, as one line of JSON for
// every change. In the service a new start keeps every hold whose program is still there, and so does a new start of the shell.
// org.freedesktop.PowerManagement stays free on purpose: Chromium sends it downloads and music, which are no reason for a lit screen.
#include "helper.hpp"
#include <entropy/json.hpp>
#include <random>
#include <systemd/sd-bus-vtable.h>

namespace entropy::session {
namespace {

const std::string bus_name = "org.freedesktop.ScreenSaver";
constexpr std::size_t most_holds = 256, most_text = 4096;

// The first characters of a text, whole ones.
std::string cut(const std::string &text) {
    std::size_t at = 0;
    for (std::size_t n = 0; at < text.size() && n < most_text; ++n) (void)utf8_next(text, at);
    return text.substr(0, at);
}

class Saver;
struct Keep {
    std::uint32_t cookie = 0;
    std::string app, reason, owner;
    bool agent = false;
};

class Saver : public Helper {
    std::vector<Keep> keeps;            // in the order they came
    // When a program leaves the bus, all it holds is gone.
    std::map<std::string, Hold<sd_bus_track, sd_bus_track_unref>> owners;
    std::vector<Slot> objects;
    Slot named;
    std::uint32_t next = 0;
    std::string file = state_folder() + "/saver", line;

    // Claude Code marks everything it runs, also what outlives its shell. A test run of a game or a player would keep the computer from ever locking.
    bool from_agent(const std::string &owner) const {
        pid_t pid = service.session.process(owner);
        std::string around = pid > 0 ? text_of("/proc/" + std::to_string(pid) + "/environ", 4U << 20U) : "";
        for (std::string_view rest = around; !rest.empty(); rest.remove_prefix(std::min(rest.size(), rest.find('\0') == std::string_view::npos ? rest.size() : rest.find('\0') + 1)))
            if (rest.starts_with("CLAUDECODE=")) return true;
        return false;
    }
    bool follow(const std::string &owner) {
        if (owners.contains(owner)) return true;
        auto held = std::make_shared<Held<>>(*this, [this, owner] {
            owners.erase(owner);
            std::erase_if(keeps, [&](const Keep &k) { return k.owner == owner; });
            publish();
        });
        auto called = [](sd_bus_track *, void *to) { Held<>::call(to); return 0; };
        sd_bus_track *made = nullptr;
        if (sd_bus_track_new(service.session.get(), &made, called, held.get()) < 0) return false;
        Hold<sd_bus_track, sd_bus_track_unref> track(made, std::move(held));
        if (sd_bus_track_add_name(made, owner.c_str()) < 0) return false;      // it is gone already
        owners.emplace(owner, std::move(track));
        return true;
    }
    void publish() {
        Json list = Json::array();
        for (const Keep &k : keeps) if (!k.agent) { Json one = Json::object(); one.set("app", k.app); one.set("reason", k.reason); list.push(std::move(one)); }
        Json all = Json::object();
        all.set("inhibitors", std::move(list));
        if (std::string text = all.dump(true, false); text != line) { line = std::move(text); service.tell(*this, line); }
        if (service.alone) return;
        Json kept = Json::object(), each = Json::array();
        for (const Keep &k : keeps) {
            Json one = Json::object();
            one.set("cookie", static_cast<long long>(k.cookie)); one.set("app", k.app); one.set("reason", k.reason); one.set("owner", k.owner); one.set("agent", k.agent);
            each.push(std::move(one));
        }
        kept.set("bus", service.session.id()); kept.set("next", static_cast<long long>(next)); kept.set("keeps", std::move(each));
        if (auto done = write_file(file, kept.dump(false, true)); !done) log(done.error().text);
    }
    void take_back() {
        auto kept = Json::parse(text_of(file, 32U << 20U));
        if (!kept || (*kept)["bus"].text != service.session.id()) return;       // names of another bus say nothing here
        next = static_cast<std::uint32_t>((*kept)["next"].integer());
        for (const Json &one : (*kept)["keeps"].items) {
            Keep k{static_cast<std::uint32_t>(one["cookie"].integer()), one["app"].text, one["reason"].text, one["owner"].text, one["agent"].flag};
            if (k.cookie && keeps.size() < most_holds && k.owner.starts_with(':') && follow(k.owner)) keeps.push_back(std::move(k));
        }
    }

    int hold(sd_bus_message *m, sd_bus_error *wrong) {
        if (keeps.size() >= most_holds) return sd_bus_error_set(wrong, "org.freedesktop.DBus.Error.LimitsExceeded", "too many outstanding inhibits");
        Reader r(m);
        std::string app = cut(r.text()), reason = cut(r.text()), owner = known(sd_bus_message_get_sender(m));
        if (!r.fine() || !follow(owner)) return -EINVAL;
        while (!next || std::ranges::any_of(keeps, [&](const Keep &k) { return k.cookie == next; })) ++next;
        Keep k{next++, std::move(app), std::move(reason), owner, from_agent(owner)};
        std::uint32_t cookie = k.cookie;
        keeps.push_back(std::move(k));
        publish();
        // The shell never heard of it, so the caller must not think that it holds.
        if (service.unheard) { keeps.pop_back(); return sd_bus_error_set(wrong, "org.freedesktop.DBus.Error.Failed", "idle service disconnected"); }
        sd_bus_message *answer = nullptr;
        if (int got = sd_bus_message_new_method_return(m, &answer); got < 0) return got;
        Message back = Message(answer).number(cookie);
        int sent = back ? sd_bus_send(nullptr, back.get(), nullptr) : -ENOMEM;
        return sent < 0 ? sent : 1;
    }
    int let_go(sd_bus_message *m) {
        std::uint32_t cookie = Reader(m).number();
        std::string owner = known(sd_bus_message_get_sender(m));
        int sent = sd_bus_reply_method_return(m, nullptr);
        // Only who took it can let go of it.
        if (std::erase_if(keeps, [&](const Keep &k) { return k.cookie == cookie && k.owner == owner; })) {
            if (std::ranges::none_of(keeps, [&](const Keep &k) { return k.owner == owner; })) owners.erase(owner);
            publish();
        }
        return sent < 0 ? sent : 1;
    }
    template <int (Saver::*Method)(sd_bus_message *, sd_bus_error *)> static int called(sd_bus_message *m, void *to, sd_bus_error *wrong) {
        auto *me = static_cast<Saver *>(to);
        int out = -EIO;
        me->run([&] { out = (me->*Method)(m, wrong); });
        return out;
    }
    int let_go_of(sd_bus_message *m, sd_bus_error *) { return let_go(m); }

    static const std::array<sd_bus_vtable, 4> &methods() {
        static const std::array<sd_bus_vtable, 4> all{{
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD_WITH_NAMES("Inhibit", "ss", SD_BUS_PARAM(application_name) SD_BUS_PARAM(reason_for_inhibit), "u", SD_BUS_PARAM(cookie), &Saver::called<&Saver::hold>, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD_WITH_NAMES("UnInhibit", "u", SD_BUS_PARAM(cookie), "", "", &Saver::called<&Saver::let_go_of>, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_VTABLE_END,
        }};
        return all;
    }

public:
    using Helper::Helper;
    // The service may go on without this helper: whoever does its work then needs the name.
    ~Saver() override {
        if (!named) return;
        Message call = service.session.call(the_bus, "ReleaseName").text(bus_name);
        if (call && sd_bus_message_set_expect_reply(call.get(), 0) >= 0) (void)sd_bus_send(nullptr, call.get(), nullptr);
    }
    Saver(const Saver &) = delete;
    Saver &operator=(const Saver &) = delete;
    Result<> start() override {
        if (auto bus = service.need(false); !bus) return bus;
        // Not 0, which some take for "nothing", and nothing that was given out before.
        next = std::random_device()() % 0x7fffffffU + 1;
        if (!service.alone) take_back();
        // Chromium, Steam and the portal call the first path, Firefox and VLC the second.
        for (const char *path : {"/org/freedesktop/ScreenSaver", "/ScreenSaver"}) {
            sd_bus_slot *made = nullptr;
            if (int got = sd_bus_add_object_vtable(service.session.get(), &made, path, bus_name.c_str(), methods().data(), this); got < 0) return failed(-got, "cannot answer at", path);
            objects.emplace_back(made, nullptr);
        }
        // Where another has the name we are the next in line.
        named = service.session.ask(*this, service.session.call(the_bus, "RequestName").text(bus_name).number(0), ms(10000), [](const Reply &answer) { if (!answer.error.empty()) log("no name on the bus: " + answer.error); });
        publish();
        return {};
    }
    [[nodiscard]] std::string now() override { return line; }
};

}
std::unique_ptr<Helper> saver(Service &service) { return std::make_unique<Saver>(service, names[7], 's'); }

}
