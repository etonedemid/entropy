// Author: etonedemid
// Drives that are plugged in: mounted where UDisks says a drive is to be mounted by itself, and an encrypted one asks for its password
// (entropy-drive-unlock). What was dealt with is noted with the kernel's count of its disk: a new start of the service neither mounts again
// what the owner has unmounted nor asks a second time.
#include "drives_read.hpp"
#include "helper.hpp"
#include <deque>
#include <thread>

namespace entropy::session {
namespace {

const Where disks{"org.freedesktop.UDisks2", "/org/freedesktop/UDisks2", "org.freedesktop.DBus.ObjectManager"};

struct Drive {
    bool by_itself = false, ignore = false, file_system = false, mounted = false, encrypted = false, locked = false;
    std::string inside;     // the encrypted one that it is the open side of
};

Result<std::map<std::string, Drive>> all_drives(const Bus &bus) {
    auto answer = bus.ask(bus.call(disks, "GetManagedObjects"), ms(30000));
    if (!answer) return std::unexpected(std::move(answer.error()));
    std::map<std::string, Drive> out;
    Reader r = answer->read();
    if (!r.into('a', "{oa{sa{sv}}}")) return fail("UDisks said something else");
    while (r.into('e', "oa{sa{sv}}")) {
        std::string path = r.text('o');
        Drive drive;
        if (!r.into('a', "{sa{sv}}")) break;
        while (r.into('e', "sa{sv}")) {
            std::string part = r.text();
            if (part == "org.freedesktop.UDisks2.Filesystem") drive.file_system = true;
            if (part == "org.freedesktop.UDisks2.Encrypted") drive.encrypted = true;
            r.entries([&](const std::string &key, const std::string &type, Reader &v) {
                if (key == "HintAuto" && type == "b") drive.by_itself = v.flag();
                else if (key == "HintIgnore" && type == "b") drive.ignore = v.flag();
                else if (key == "CryptoBackingDevice" && type == "o") drive.inside = v.text('o');
                else if (key == "CleartextDevice" && type == "o") drive.locked = v.text('o') == "/";
                else if (key == "MountPoints" && type == "aay" && v.into('a', "ay")) { drive.mounted = v.more(); while (v.more()) v.skip("ay"); v.out(); }
            });
            r.out();
        }
        r.out();
        r.out();
        if (path.starts_with(block_devices)) out.emplace(std::move(path), std::move(drive));
    }
    if (!r.fine()) return fail("UDisks said something else");
    return out;
}

// Nothing: a drive that is not ours to mount. True: there is something to do for it. False: that is done already.
std::optional<bool> wanted(const std::map<std::string, Drive> &all, const std::string &path) {
    auto found = all.find(path);
    if (found == all.end()) return std::nullopt;
    const Drive &drive = found->second;
    std::string name = device_name(path);
    auto device = name.empty() ? std::nullopt : status("/dev/" + name);
    if (!device || !S_ISBLK(device->st_mode)) return std::nullopt;
    // The open side of an encrypted drive has no hints of its own.
    auto outer = drive.inside.size() > 1 ? all.find(drive.inside) : found;
    if (outer == all.end() || !outer->second.by_itself || outer->second.ignore || !(drive.file_system || drive.encrypted)) return std::nullopt;
    return drive.file_system ? !drive.mounted : drive.locked;
}

// UDisks tells of an opened drive before it has noted who opened it, and refuses him until then. Nothing says when that is done.
int mount(const Bus &bus, const std::string &path) {
    for (int tries = 25; tries > 0; --tries) {
        if (tries < 25) std::this_thread::sleep_for(ms(200));
        auto done = bus.ask(bus.call({disks.name, path, "org.freedesktop.UDisks2.Filesystem"}, "Mount").option("auth.no_user_interaction", true), ms(600000));
        if (done) return 0;
        if (!done.error().text.ends_with(".NotAuthorizedCanObtain")) return 1;
    }
    return 1;
}

// The kernel counts every medium that comes: the same name with the same number is the same one.
std::string count_of(const std::string &name) {
    std::string at = "/sys/class/block/" + name;
    std::string out = text_of(at + "/diskseq", 64);
    if (out.empty()) out = text_of(at + "/../diskseq", 64);
    return std::string(trim(out));
}

}

// `do drives`: "new PATH" for each drive there is something to do for, "had PATH" where it was done before. `do drives PATH`: do it.
int do_drives(std::span<const std::string> what) {
    auto bus = Bus::open(true);
    if (!bus) return log(bus.error().text), 1;
    auto all = all_drives(*bus);
    if (!all) return log(all.error().text), 1;
    if (what.empty()) {
        std::string out;
        for (const auto &[path, drive] : *all) if (auto is_new = wanted(*all, path)) ((out += *is_new ? "new " : "had ") += path) += '\n';
        return write_all(STDOUT_FILENO, out, "the service") ? 0 : 1;
    }
    const std::string &path = what.front();
    if (!wanted(*all, path).value_or(false)) return 0;
    if (all->at(path).file_system) return mount(*bus, path);
    // It asks in the shell, and may wait there for its owner.
    auto asked = run({.words = {"entropy-drive-unlock", "/dev/" + device_name(path)}, .time = std::chrono::hours(24)});
    return asked ? asked->code : 1;
}

namespace {

class Drives : public Helper {
    Slot added, owner;
    Source first;
    Job listing;
    std::map<std::string, std::unique_ptr<Job>> at_work;
    std::deque<std::string> waiting;
    std::map<std::string, std::string> seen;        // the name, and the count of its disk
    std::string file = state_folder() + "/drives";
    static constexpr std::size_t at_once = 4, most = 256;

    void remember(const std::string &path) {
        std::string name = device_name(path);
        seen[name] = count_of(name);
        save();
    }
    void save() {
        std::string text = environment("HYPRLAND_INSTANCE_SIGNATURE") + "\n";
        for (const auto &[n, count] : seen) if (exists("/dev/" + n)) text += n + "\t" + count + "\n";
        if (auto kept = write_file(file, text); !kept && !service.alone) log(kept.error().text);
    }
    void take(const std::string &path) {
        if (at_work.contains(path)) { if (waiting.size() < most) waiting.push_back(path); return; }
        if (at_work.size() >= at_once) { if (waiting.size() < most) waiting.push_back(path); return; }
        auto job = std::make_unique<Job>();
        Job &made = *job;
        at_work.emplace(path, std::move(job));
        made.start(service.loop, *this, chore({"drives", path}, ms(0)), [this, path](int, const std::string &) {
            remember(path);
            auto done = at_work.extract(path);      // it lives until this call is over
            for (std::size_t n = waiting.size(); n > 0; --n) {
                std::string next = std::move(waiting.front());
                waiting.pop_front();
                take(next);
            }
        });
    }
    void look() {
        listing.start(service.loop, *this, chore({"drives"}, ms(60000)), [this](int, const std::string &said) {
            for (std::string_view line : lines(said)) {
                if (line.size() < 5) continue;
                std::string path(line.substr(4)), name = device_name(path);
                auto known_one = seen.find(name);
                if (known_one != seen.end() && known_one->second == count_of(name)) continue;
                if (line.starts_with("new ")) take(path);
                else remember(path);        // the owner may take it out, and then it stays out
            }
        });
    }

public:
    using Helper::Helper;
    Result<> start() override {
        if (auto bus = service.need(true); !bus) return bus;
        added = service.system.listen(*this, "type='signal',sender='" + disks.name + "',path='" + disks.path + "',interface='" + disks.interface + "',member='InterfacesAdded',arg0path='" + std::string(block_devices) + "'",
                                      [this](sd_bus_message *m) {
                                          std::string path = Reader(m).text('o');
                                          if (path.starts_with(block_devices)) take(path);
                                      });
        if (!added) return fail("UDisks' news cannot be listened to");
        // UDisks that starts anew says nothing of what was plugged in while it was gone.
        owner = service.system.listen(*this, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" + disks.name + "'", [this](sd_bus_message *m) {
            Reader r(m);
            r.text();
            r.text();
            if (!r.text().empty()) first = service.loop.after(*this, ms(1000), [this] { look(); });
        });
        std::string kept = service.alone ? "" : text_of(file, 1U << 20U);
        bool same = !kept.empty() && first_line(kept) == environment("HYPRLAND_INSTANCE_SIGNATURE");
        if (same) for (std::string_view line : lines(kept)) if (std::size_t tab = line.find('\t'); tab != std::string_view::npos) seen.emplace(line.substr(0, tab), line.substr(tab + 1));
        // The desktop comes first when it has only just begun.
        first = service.loop.after(*this, ms(service.alone || same ? 0 : 2000), [this] { look(); });
        return {};
    }
    void renamed() override { save(); }
};

}
std::unique_ptr<Helper> drives(Service &service) { return std::make_unique<Drives>(service, names[4], 'd'); }

}
