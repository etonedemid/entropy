// Author: etonedemid
// entropy-network-wifi. Passwords go to NetworkManager over the bus, inside the call that makes or changes the connection.
#include "shared.hpp"
#include <entropy/text.hpp>
#include <algorithm>
#include <csignal>
#include <set>
#include <sys/random.h>
#include <termios.h>
#include <thread>

namespace entropy::net {
namespace {

constexpr std::string_view usage = R"(Usage: entropy network wifi [--json] <command> [args...]

  status [--json]                       Show Wi-Fi radio, link, signal, band, and IP
  on | off | toggle [--json]            Turn the Wi-Fi radio on, off, or toggle it
  list [--rescan] [--known] [--json]    List nearby networks (or saved profiles with --known)
  scan [--json]                         Rescan and list nearby Wi-Fi networks
  connect <ssid> [options]              Connect to a Wi-Fi network
    --password <secret>                   Passphrase (visible in /proc; prefer --password-stdin)
    --password-stdin                      Read passphrase from stdin (recommended for scripts/agents)
    --identity <user>                     Username for WPA-Enterprise (PEAP/MSCHAPv2)
    --hidden                              Connect to a hidden SSID
    --interface <dev>                     Use a specific Wi-Fi interface
  disconnect [interface] [--json]       Disconnect the active Wi-Fi interface
  forget [--ssid] <ssid|uuid> [--json]  Delete saved Wi-Fi profile(s) matching SSID or UUID
  password [interface]                  Print the active Wi-Fi connection's password
  band [auto|2.4|5|6] [--json]          Show or pin the Wi-Fi frequency band
)";

volatile std::sig_atomic_t told_to_stop = 0;
bool stopping() { return told_to_stop != 0; }
void note_signal(int signal) { told_to_stop = signal; }
// From here on a SIGTERM, a SIGINT or the end of the terminal ends a connection attempt, and what it changed is put back.
void watch_for_stop() {
    struct sigaction act{};
    act.sa_handler = note_signal;       // without SA_RESTART: waits end
    for (int s : {SIGTERM, SIGINT, SIGHUP}) {
        struct sigaction was{};
        if (::sigaction(s, nullptr, &was) == 0 && was.sa_handler != SIG_IGN) ::sigaction(s, &act, nullptr);     // nohup's stays ignored
    }
}

struct Stop {
    int code;
    std::string text;
};
using Done = std::expected<void, Stop>;
std::unexpected<Stop> usage_error(std::string text) { return std::unexpected(Stop{2, std::move(text)}); }
std::unexpected<Stop> broke(std::string text) { return std::unexpected(Stop{1, std::move(text)}); }
// NetworkManager's own words, without the D-Bus name before them.
std::unexpected<Stop> broke(const Error &error) { return broke(error.text.starts_with("org.") ? message_of(error) : error.text); }

Result<std::vector<Device>> wifi_devices(Nm &nm) {
    auto all = nm.devices();
    if (all) std::erase_if(*all, [](const Device &d) { return d.type != wifi_type; });
    return all;
}
std::expected<std::optional<Device>, Stop> pick_device(Nm &nm, const std::optional<std::string> &preferred) {
    auto devices = wifi_devices(nm);
    if (!devices) return broke(devices.error());
    if (preferred && !preferred->empty()) {
        if (const Device *d = device_named(*devices, *preferred)) return *d;
        return broke("Wi-Fi interface '" + *preferred + "' not found");
    }
    for (const Device &d : *devices)
        if (d.state_name() == "connected") return d;
    if (devices->empty()) return std::optional<Device>();
    return devices->front();
}

std::expected<std::vector<Profile>, Stop> wifi_profiles(Nm &nm) {
    auto all = nm.profiles();
    if (!all) return broke(all.error());
    std::erase_if(*all, [](const Profile &p) { return p.type != "802-11-wireless"; });
    for (Profile &p : *all)
        if (p.ssid.empty()) p.ssid = p.id;
    return std::move(*all);
}
// The saved connections for this name that this adapter may use, those bound to it and active first.
std::expected<std::vector<Profile>, Stop> matching(Nm &nm, const std::string &ssid, const std::string &device) {
    auto all = wifi_profiles(nm);
    if (!all) return all;
    std::erase_if(*all, [&](const Profile &p) { return p.ssid != ssid || (!p.interface.empty() && p.interface != device); });
    std::ranges::stable_sort(*all, [&](const Profile &a, const Profile &b) { return std::pair(a.interface != device, !a.active) < std::pair(b.interface != device, !b.active); });
    return all;
}

struct WifiStatus {
    std::string radio = "off", state = "unavailable", device, ssid, connection, uuid, band, selected = "auto", bitrate, ip, gateway, mac;
    bool available = false, connected = false;
    std::optional<int> signal, dbm, mhz;
    std::optional<std::uint32_t> prefix;
    std::vector<std::string> bands, dns;
};

std::expected<WifiStatus, Stop> read_status(Nm &nm, const std::optional<std::string> &preferred) {
    auto on = nm.wifi_on();
    if (!on) return broke(on.error());
    auto device = pick_device(nm, preferred);
    if (!device) return std::unexpected(device.error());
    WifiStatus s;
    s.radio = *on ? "on" : "off";
    if (!*device) return s;
    const Device &d = **device;
    s.available = true;
    s.device = d.name;
    s.connected = *on && d.state_name() == "connected";
    s.state = *on ? d.state_name() : "disabled";
    s.mac = d.mac;
    s.uuid = d.uuid;
    s.connection = d.id;
    const Address address = nm.address(d);
    s.ip = address.ip;
    s.prefix = address.prefix;
    s.gateway = address.gateway;
    s.dns = address.dns;
    std::string heard;
    if (s.connected)
        if (const auto link = wifi_link(d.name); link && link->connected) {
            heard = link->ssid;
            s.mhz = static_cast<int>(link->mhz);
            s.dbm = link->dbm;
            if (link->tx) s.bitrate = bitrate_text(*link->tx);
        }
    s.ssid = heard.empty() ? d.id : heard;
    if (!s.connected) return s;
    const auto points = nm.access_points(d);
    for (const AccessPoint &ap : points)
        if (ap.in_use) {
            s.signal = ap.strength;
            break;
        }
    if (s.mhz) s.band = band_of(static_cast<std::uint32_t>(*s.mhz));
    if (!d.profile.empty())
        if (auto saved = nm.profile(d.profile)) s.selected = band_from_nm(saved->setting("802-11-wireless", "band"));
    std::set<std::string> found;
    if (!s.band.empty()) found.insert(s.band);
    for (const AccessPoint &ap : points)
        if (!s.ssid.empty() && ap.ssid == s.ssid && !band_of(ap.mhz).empty()) found.insert(std::string(band_of(ap.mhz)));
    s.bands.assign(found.begin(), found.end());
    return s;
}

template <class T> Json number_or_null(const std::optional<T> &n) { return n ? Json(static_cast<long long>(*n)) : Json(); }
Json string_list(const std::vector<std::string> &texts) {
    Json list = Json::array();
    for (const std::string &t : texts) list.push(Json(t));
    return list;
}
void json_line(const Json &value) { line(value.dump(true, false)); }

Json status_json(const WifiStatus &s) {
    Json j = Json::object();
    j.set("radio", s.radio);
    j.set("available", s.available);
    j.set("connected", s.connected);
    j.set("state", s.state);
    j.set("device", s.device);
    j.set("ssid", readable(s.ssid));
    j.set("connection", s.connection);
    j.set("uuid", s.uuid);
    j.set("signal", number_or_null(s.signal));
    j.set("signal_dbm", number_or_null(s.dbm));
    j.set("freq_mhz", number_or_null(s.mhz));
    j.set("band", s.band);
    j.set("band_selected", s.selected);
    j.set("band_available", string_list(s.bands));
    j.set("bitrate", s.bitrate);
    j.set("ip", s.ip);
    j.set("prefix", number_or_null(s.prefix));
    j.set("gateway", s.gateway);
    j.set("dns", string_list(s.dns));
    j.set("mac", s.mac);
    return j;
}

std::string joined(const std::vector<std::string> &words, std::string_view between) {
    std::string out_;
    for (const std::string &w : words) {
        if (!out_.empty()) out_ += between;
        out_ += w;
    }
    return out_;
}

void print_status(const WifiStatus &s, bool as_json) {
    if (as_json) return json_line(status_json(s));
    if (!s.available) return say("Wi-Fi:       unavailable (no Wi-Fi interface found)");
    say("Radio:       " + s.radio);
    say("Interface:   " + s.device);
    say("State:       " + s.state);
    if (!s.connected) return;
    say("SSID:        " + readable(s.ssid));
    if (s.signal || s.dbm) {
        std::vector<std::string> parts;
        if (s.signal) parts.push_back(std::to_string(*s.signal) + "%");
        if (s.dbm) parts.push_back(std::to_string(*s.dbm) + " dBm");
        say("Signal:      " + joined(parts, " / "));
    }
    if (!s.band.empty() || s.mhz) {
        std::string shown = s.band.empty() ? "" : s.band + " GHz";
        if (s.mhz) {
            shown += " (" + std::to_string(*s.mhz) + " MHz)";
            shown = trim(std::string_view(shown));
        }
        if (!s.selected.empty() && s.selected != "auto") shown += " [pinned " + s.selected + " GHz]";
        say("Band:        " + shown);
    }
    if (!s.bitrate.empty()) say("Bitrate:     " + s.bitrate);
    if (!s.ip.empty()) say("IPv4:        " + (s.prefix ? s.ip + "/" + std::to_string(*s.prefix) : s.ip));
    if (!s.gateway.empty()) say("Gateway:     " + s.gateway);
    if (!s.dns.empty()) say("DNS:         " + joined(s.dns, ", "));
}

struct Nearby {
    std::string ssid, security;
    int signal = 0;
    std::set<std::string> bands;
    bool connected = false, known = false;
};

std::expected<std::vector<Nearby>, Stop> nearby(Nm &nm, bool rescan, const std::optional<std::string> &preferred) {
    auto on = nm.wifi_on();
    if (!on) return broke(on.error());
    std::vector<Nearby> rows;
    if (!*on) return rows;
    auto device = pick_device(nm, preferred);
    if (!device) return std::unexpected(device.error());
    if (!*device) return rows;
    auto saved = wifi_profiles(nm);
    if (!saved) return std::unexpected(saved.error());
    if (rescan) nm.scan(**device, Ms(15000));      // NetworkManager lets some seconds pass between two
    for (const AccessPoint &ap : nm.access_points(**device)) {
        if (ap.ssid.empty()) continue;
        const std::string security = security_of(ap).empty() ? "open" : security_of(ap);
        auto row = std::ranges::find(rows, ap.ssid, &Nearby::ssid);
        if (row == rows.end()) {
            const bool known = std::ranges::find(*saved, ap.ssid, &Profile::ssid) != saved->end();
            rows.push_back({ap.ssid, security, ap.strength, {}, ap.in_use, known});
            row = std::prev(rows.end());
        } else {
            row->connected |= ap.in_use;
            if (ap.strength > row->signal) row->signal = ap.strength, row->security = security;
        }
        if (!band_of(ap.mhz).empty()) row->bands.insert(std::string(band_of(ap.mhz)));
    }
    std::ranges::stable_sort(rows, [](const Nearby &a, const Nearby &b) {
        return std::tuple(!a.connected, !a.known, -a.signal, lower_all(a.ssid)) < std::tuple(!b.connected, !b.known, -b.signal, lower_all(b.ssid));
    });
    return rows;
}

void print_nearby(const std::vector<Nearby> &rows, bool as_json) {
    if (as_json) {
        Json list = Json::array();
        for (const Nearby &r : rows) {
            Json j = Json::object();
            j.set("ssid", readable(r.ssid));
            j.set("signal", r.signal);
            j.set("security", r.security);
            j.set("bands", string_list({r.bands.begin(), r.bands.end()}));
            j.set("connected", r.connected);
            j.set("known", r.known);
            list.push(std::move(j));
        }
        return json_line(list);
    }
    if (rows.empty()) return say("No Wi-Fi networks found.");
    say(padded("", 2) + " " + padded("SSID", 32) + " SIGNAL  " + padded("BANDS", 11) + "  " + padded("SECURITY", 16) + "  STATUS");
    for (const Nearby &r : rows) {
        const std::string bands = r.bands.empty() ? "-" : joined({r.bands.begin(), r.bands.end()}, ",") + "G";
        std::string strength = std::to_string(r.signal);
        strength.insert(0, strength.size() < 5 ? 5 - strength.size() : 0, ' ');
        say(padded(r.connected ? "*" : " ", 2) + " " + padded(readable(r.ssid), 32, 32) + " " + strength + "%  " + padded(bands, 11) + "  " + padded(r.security, 16, 16) +
             "  " + (r.connected ? "connected" : r.known ? "known" : ""));
    }
}

void print_known(const std::vector<Profile> &profiles, bool as_json) {
    if (as_json) {
        Json list = Json::array();
        for (const Profile &p : profiles) {
            Json j = Json::object();
            j.set("name", p.id);
            j.set("ssid", readable(p.ssid));
            j.set("uuid", p.uuid);
            j.set("device", p.device);
            j.set("interface", p.interface);
            j.set("active", p.active);
            j.set("autoconnect", p.autoconnect);
            list.push(std::move(j));
        }
        return json_line(list);
    }
    if (profiles.empty()) return say("No saved Wi-Fi profiles.");
    say(padded("", 2) + " " + padded("SSID", 32) + " " + padded("AUTO", 5) + "  UUID");
    for (const Profile &p : profiles)
        say(padded(p.active ? "*" : " ", 2) + " " + padded(readable(p.ssid), 32, 32) + " " + padded(p.autoconnect ? "yes" : "no", 5) + "  " + p.uuid);
}

Done check_secret(bool psk, const std::string &secret) {
    if (secret.empty()) return usage_error("passphrase cannot be empty");
    if (secret.find_first_of("\r\n") != std::string::npos) return usage_error("passphrase cannot contain newlines");
    if (trim(std::string_view(secret)).size() != secret.size()) return usage_error("passphrase cannot start or end with whitespace");
    // The bus carries text, and text is UTF-8 without zeros.
    if (!json_read::valid_utf8(secret) || secret.contains('\0')) return usage_error("passphrase is not text");
    if (psk) {
        const bool hex = secret.size() == 64 && std::ranges::all_of(secret, [](char c) { return hex_digit(c) >= 0; });
        const std::size_t length = characters(secret);
        if (!((length >= 8 && secret.size() <= 63) || hex)) return usage_error("Wi-Fi passphrase must be 8-63 characters (or 64 hex characters)");
    }
    return {};
}

std::string new_uuid() {
    std::array<std::uint8_t, 16> bytes{};
    for (std::size_t have = 0; have < bytes.size();) {
        const auto rest = std::span(bytes).subspan(have);
        const ssize_t n = ::getrandom(rest.data(), rest.size(), 0);
        if (n > 0) have += static_cast<std::size_t>(n);
        else if (errno != EINTR) break;
    }
    bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0fU) | 0x40U);
    bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3fU) | 0x80U);
    constexpr std::string_view digits = "0123456789abcdef";
    std::string out_;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out_ += '-';
        (out_ += digits[bytes.at(i) >> 4U]) += digits[bytes.at(i) & 15U];
    }
    return out_;
}

Value group(std::initializer_list<std::pair<std::string, Value>> keys) {
    Value g = Value::array("{sv}");
    for (const auto &[key, value] : keys) g.set(key, value);
    return g;
}
Value new_settings(const std::string &ssid, const std::string &uuid, bool hidden, std::optional<Value> security, std::optional<Value> enterprise) {
    Value all = Value::array("{sa{sv}}");
    all.set("connection", group({{"id", Value::string(ssid)}, {"type", Value::string("802-11-wireless")}, {"uuid", Value::string(uuid)}, {"autoconnect", Value::boolean(false)}}));
    Value wireless = group({{"mode", Value::string("infrastructure")}, {"ssid", Value::bytes(ssid)}});
    if (hidden) wireless.set("hidden", Value::boolean(true));
    all.set("802-11-wireless", std::move(wireless));
    if (security) all.set("802-11-wireless-security", std::move(*security));
    if (enterprise) all.set("802-1x", std::move(*enterprise));
    return all;
}

// Brings a saved connection up and lets it connect by itself from now on.
Done up(Nm &nm, const std::string &path, const Device &device) {
    auto saved = nm.profile(path);
    if (!saved) return broke(saved.error());
    if (auto done = nm.activate(*saved, device, std::chrono::seconds(28), stopping); !done) return broke(done.error());
    auto now = nm.profile(path);
    if (!now) return broke(now.error());
    if (Value *connection = now->settings.find("connection")) connection->erase("autoconnect");    // the usual is yes
    if (auto done = nm.update(std::move(*now)); !done) return broke(done.error());
    return {};
}
// Stops the attempt, and removes what was made for it or puts back what it changed. When NetworkManager is just going down, once more
// after it is back.
void take_back(Nm &nm, const std::string &uuid, bool made, const std::optional<Value> &before) {
    for (int turn = 0; turn < 3; ++turn) {
        const auto path = nm.path_of(uuid, Ms(6000));
        if (!path) return;
        (void)nm.deactivate_profile(*path);
        if (!made && !before) return;
        if (made ? nm.remove(*path) : nm.replace(*path, *before)) return;
        std::this_thread::sleep_for(Ms(200));
    }
}

// One attempt for a name at a time: of two, the second would keep the first one's passphrase as the good one. A byte of one file stands
// for each name. Where no file can be, it goes on without.
class Turn {
    Fd fd;
public:
    std::expected<void, Stop> take(const std::string &ssid) {
        std::string folder = environment("XDG_RUNTIME_DIR");
        if (folder.empty()) folder = ::getuid() ? "/run/user/" + std::to_string(::getuid()) : "/run";
        fd = Fd(open_raw(AT_FDCWD, folder + "/entropy-net.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_NOCTTY, 0600));
        if (!fd) return {};
        struct flock one{};
        one.l_type = F_WRLCK;
        one.l_whence = SEEK_SET;
        one.l_start = static_cast<off_t>(std::hash<std::string>{}(ssid) >> 2U);
        one.l_len = 1;
        const Deadline deadline(std::chrono::seconds(60));
        while (::fcntl(fd.get(), F_OFD_SETLK, &one) < 0) {
            if (errno != EAGAIN && errno != EACCES && errno != EINTR) return {};
            if (deadline.over()) return broke("somebody else is still connecting to '" + readable(ssid) + "'");
            std::this_thread::sleep_for(Ms(50));
        }
        return {};
    }
};

Done connect_new(Nm &nm, const Value &settings, const Device &device) {
    watch_for_stop();
    auto path = nm.add(settings);
    if (!path) return broke(path.error());
    auto done = up(nm, *path, device);
    if (!done) take_back(nm, settings["connection"]["uuid"].str(), true, std::nullopt);
    return done;
}

Done connect_enterprise(Nm &nm, const std::string &ssid, const std::string &identity, const std::string &password, bool hidden, const Device &device) {
    if (auto ok = check_secret(false, password); !ok) return ok;
    Value security = group({{"key-mgmt", Value::string("wpa-eap")}});
    Value enterprise = group({{"eap", Value::strings({"peap"})}, {"identity", Value::string(identity)}, {"phase2-auth", Value::string("mschapv2")},
                              {"password", Value::string(password)}, {"auth-timeout", Value::int32(8)}});
    return connect_new(nm, new_settings(ssid, new_uuid(), hidden, std::move(security), std::move(enterprise)), device);
}

// wpa-psk or sae, by what the access points of this name say.
std::optional<std::string> key_management_for(Nm &nm, const std::string &ssid, const Device &device, std::string_view pinned) {
    bool seen = false, wpa = false, sae = false;
    for (const AccessPoint &ap : nm.access_points(device)) {
        if (ap.ssid != ssid || (pinned != "auto" && band_of(ap.mhz) != pinned)) continue;
        seen = true;
        const std::string security = security_of(ap);
        const std::vector<std::string_view> tokens = words(security);
        auto has = [&](std::string_view t) { return std::ranges::find(tokens, t) != tokens.end(); };
        if (has("WPA2") || has("WPA1")) wpa = true;
        else if (has("WPA3")) sae = true;
    }
    if (!seen) return std::nullopt;
    return sae && !wpa ? "sae" : "wpa-psk";
}

Done connect_psk(Nm &nm, const std::string &ssid, const std::string &password, bool hidden, const Device &device) {
    if (auto ok = check_secret(true, password); !ok) return ok;
    Turn turn;
    if (auto ours = turn.take(ssid); !ours) return ours;
    auto saved = matching(nm, ssid, device.name);
    if (!saved) return std::unexpected(saved.error());
    for (Profile &p : *saved) {
        const std::string had = p.setting("802-11-wireless-security", "key-mgmt");
        if (had != "" && had != "wpa-psk" && had != "sae") continue;
        watch_for_stop();
        const auto found = key_management_for(nm, ssid, device, band_from_nm(p.setting("802-11-wireless", "band")));
        const std::string wanted = found ? *found : (had.empty() ? "wpa-psk" : had);
        // What it was, with its secrets: a wrong password must not replace a good one.
        const Value before = nm.with_secrets(p);
        Profile changed = p;
        changed.settings = before;
        Value *security = changed.settings.find("802-11-wireless-security");
        if (!security) security = &changed.settings.set("802-11-wireless-security", Value::array("{sv}"));
        security->set("key-mgmt", Value::string(wanted));
        security->set("psk", Value::string(password));
        security->erase("psk-flags");
        if (auto done = nm.replace(p.path, changed.settings); !done) return broke(done.error());
        auto done = up(nm, p.path, device);
        if (!done) take_back(nm, p.uuid, false, before);
        return done;
    }
    const std::string management = key_management_for(nm, ssid, device, "auto").value_or("wpa-psk");
    return connect_new(nm, new_settings(ssid, new_uuid(), hidden, group({{"key-mgmt", Value::string(management)}, {"psk", Value::string(password)}}), std::nullopt), device);
}

// What getpass does: the question on the terminal, the answer not shown.
std::optional<std::string> ask(const std::string &question) {
    Fd tty(::open("/dev/tty", O_RDWR | O_CLOEXEC | O_NOCTTY));
    const int from = tty ? tty.get() : 0;
    termios before{};
    const bool quiet = !::tcgetattr(from, &before);
    if (quiet) {
        termios hidden = before;
        hidden.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        watch_for_stop();
        ::tcsetattr(from, TCSAFLUSH, &hidden);
    }
    (void)write_all(tty ? tty.get() : 2, question, "the terminal");
    std::string answer;
    char c = 0;
    while (answer.size() < 4096 && !stopping() && ::read(from, &c, 1) == 1 && c != '\n') answer += c;
    if (quiet) ::tcsetattr(from, TCSAFLUSH, &before);
    (void)write_all(tty ? tty.get() : 2, "\n", "the terminal");
    if (stopping()) return std::nullopt;
    return answer;
}

std::string first_input_line() {
    std::string text;
    char c = 0;
    while (text.size() < 4096) {
        const ssize_t n = ::read(0, &c, 1);
        if (n < 0 && errno == EINTR) continue;
        if (n != 1 || c == '\n') break;
        text += c;
    }
    while (text.ends_with('\r')) text.pop_back();
    return text;
}

Done command_connect(Nm &nm, const Words &args, bool as_json) {
    std::optional<std::string> ssid, password, identity, interface;
    bool from_stdin = false, hidden = false, after_dash = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string &word = args.at(i);
        auto value = [&](std::string_view needs) -> std::expected<std::string, Stop> {
            if (i + 1 >= args.size()) return usage_error(word + " requires " + std::string(needs));
            return args.at(++i);
        };
        if (!after_dash && word == "--") after_dash = true;
        else if (!after_dash && word == "--password") {
            auto v = value("a value");
            if (!v) return std::unexpected(v.error());
            password = *v;
        } else if (!after_dash && word == "--password-stdin") from_stdin = true;
        else if (!after_dash && word == "--identity") {
            auto v = value("a username");
            if (!v) return std::unexpected(v.error());
            identity = *v;
        } else if (!after_dash && word == "--hidden") hidden = true;
        else if (!after_dash && word == "--interface") {
            auto v = value("a device name");
            if (!v) return std::unexpected(v.error());
            interface = *v;
        } else if (!after_dash && word.starts_with("-")) return usage_error("unknown option '" + word + "'");
        else if (!ssid) ssid = word;
        else return usage_error("unexpected argument '" + word + "'");
    }
    if (!ssid || ssid->empty()) return usage_error("Usage: entropy network wifi connect <ssid> [options]");
    if (password && from_stdin) return usage_error("use only one of --password or --password-stdin");
    private_memory();
    if (from_stdin) password = first_input_line();
    // A name is at most 32 bytes, and the bus carries it as text in the connection's title.
    if (ssid->size() > 32 || !json_read::valid_utf8(*ssid)) return broke("'" + readable(*ssid) + "' is no network name");
    if (identity && (identity->size() > 512 || !json_read::valid_utf8(*identity))) return usage_error("the username is not text");
    const auto on = nm.wifi_on();
    if (!on) return broke(on.error());
    if (!*on)
        if (auto done = nm.set_wifi(true); !done) return broke(done.error());
    auto picked = pick_device(nm, interface);
    if (!picked) return std::unexpected(picked.error());
    if (!*picked) return broke("no Wi-Fi interface found");
    // A radio that was off can neither connect nor say what is in the air at once.
    if ((*picked)->state == state_unavailable) nm.ready(**picked, Ms(10000));
    if (!*on) nm.scan(**picked, Ms(10000));
    const Device device = **picked;

    Done done;
    if (identity) {
        if (!password) {
            if (!::isatty(0)) return usage_error("--identity requires --password or --password-stdin");
            password = ask("Password for " + *identity + "@" + *ssid + ": ");
        }
        done = connect_enterprise(nm, *ssid, *identity, password.value_or(""), hidden, device);
    } else if (password) done = connect_psk(nm, *ssid, *password, hidden, device);
    else {
        Turn turn;
        if (auto ours = turn.take(*ssid); !ours) return ours;
        auto saved = matching(nm, *ssid, device.name);
        if (!saved) return std::unexpected(saved.error());
        if (!saved->empty()) {
            watch_for_stop();
            done = up(nm, saved->front().path, device);
            if (!done) take_back(nm, saved->front().uuid, false, std::nullopt);
        } else {
            // Does it want a password? Somebody at a terminal is asked for it.
            auto rows = nearby(nm, false, device.name);
            if (!rows) return std::unexpected(rows.error());
            const auto row = std::ranges::find(*rows, *ssid, &Nearby::ssid);
            const std::string security = row == rows->end() ? "OPEN" : row->security;
            // OWE-TM is the open half of a network that encrypts by itself: no password.
            const bool open = security == "open" || security == "OPEN" || security == "OWE" || security == "OWE-TM";
            if (!open && ::isatty(0)) {
                turn = Turn();      // nobody waits for somebody who types
                done = connect_psk(nm, *ssid, ask("Passphrase for " + *ssid + ": ").value_or(""), hidden, device);
            } else if (!open) return usage_error("network '" + *ssid + "' requires credentials (pass --password-stdin or --identity)");
            else {
                std::optional<Value> owe;
                if (security == "OWE") owe = group({{"key-mgmt", Value::string("owe")}});
                done = connect_new(nm, new_settings(*ssid, new_uuid(), hidden, std::move(owe), std::nullopt), device);
            }
        }
    }
    if (stopping()) return std::unexpected(Stop{128 + told_to_stop, ""});
    if (!done) return done;
    auto s = read_status(nm, device.name);
    if (!s) return std::unexpected(s.error());
    if (as_json) json_line(status_json(*s));
    else say("Connected to " + (s->ssid.empty() ? *ssid : readable(s->ssid)) + " on " + device.name);
    return {};
}

Words without_double_dash(Words args) {
    if (!args.empty() && args.front() == "--") args.erase(args.begin());
    return args;
}

Done command_forget(Nm &nm, const Words &args, bool as_json) {
    bool name_only = false, after_dash = false;
    Words plain;
    for (const std::string &word : args) {
        if (!after_dash && word == "--") after_dash = true;
        else if (!after_dash && word == "--ssid") name_only = true;
        else if (!after_dash && word.starts_with("-")) return usage_error("unknown option '" + word + "'");
        else plain.push_back(word);
    }
    if (plain.size() != 1) return usage_error("Usage: entropy network wifi forget [--ssid] <ssid|uuid>");
    const std::string &target = plain.front();
    auto all = wifi_profiles(nm);
    if (!all) return std::unexpected(all.error());
    std::vector<Profile> found;
    std::ranges::copy_if(*all, std::back_inserter(found), [&](const Profile &p) { return p.ssid == target || (!name_only && p.uuid == target); });
    if (found.empty() && !name_only) std::ranges::copy_if(*all, std::back_inserter(found), [&](const Profile &p) { return p.id == target; });
    if (found.empty()) return broke("no saved Wi-Fi profile matching '" + target + "'");
    for (const Profile &p : found)
        if (auto done = nm.remove(p.path); !done) return broke(done.error());
    if (as_json) {
        Json list = Json::array();
        for (const Profile &p : found) {
            Json j = Json::object();
            j.set("name", p.id);
            j.set("ssid", readable(p.ssid));
            j.set("uuid", p.uuid);
            list.push(std::move(j));
        }
        Json all_ = Json::object();
        all_.set("forgotten", std::move(list));
        json_line(all_);
    } else
        for (const Profile &p : found) say("Forgot Wi-Fi profile: " + readable(p.ssid) + " (" + p.uuid + ")");
    return {};
}

Done command_band(const Words &args, bool as_json) {
    const Words plain = without_double_dash(args);
    if (plain.size() > 1) return usage_error("Usage: entropy network wifi band [auto|2.4|5|6]");
    if (!plain.empty()) {
        const std::string &to = plain.front();
        if (to != "auto" && to != "2.4" && to != "5" && to != "6") return usage_error("invalid band '" + to + "' (expected auto, 2.4, 5, or 6)");
        if (auto done = set_band(to); !done) return broke(done.error());
    }
    const Band now = band_status().value_or(std::nullopt).value_or(Band{});
    const std::string selected = now.selected.empty() ? "auto" : now.selected;
    std::vector<std::string> available;
    for (std::string_view band : words(std::string_view(now.available))) available.emplace_back(band);
    if (as_json) {
        Json j = Json::object();
        j.set("current", now.current);
        j.set("selected", selected);
        j.set("available", string_list(available));
        json_line(j);
    } else if (now.current.empty() && available.empty()) say("No active Wi-Fi connection.");
    else {
        say("Band:        " + (now.current.empty() ? std::string("unknown") : now.current) + " GHz");
        say("Selected:    " + selected);
        for (std::string &band : available) band += " GHz";
        if (!available.empty()) say("Available:   " + joined(available, ", "));
    }
    return {};
}

Done dispatch(const std::string &command, const Words &rest, bool as_json) {
    static constexpr std::array<std::string_view, 12> known{"status", "on", "off", "toggle", "list", "scan", "connect", "disconnect", "forget", "password", "band", ""};
    if (command.empty() || std::ranges::find(known, command) == known.end()) return usage_error("unknown command '" + command + "'\n\n" + std::string(usage));
    if (command == "band") return command_band(rest, as_json);
    auto opened = Nm::open();
    if (!opened) return broke(opened.error());
    Nm &nm = *opened;
    auto at_most_one = [&](std::string_view how) -> std::expected<std::optional<std::string>, Stop> {
        const Words plain = without_double_dash(rest);
        if (plain.size() > 1) return usage_error("Usage: entropy network wifi " + std::string(how));
        return plain.empty() || plain.front().empty() ? std::optional<std::string>() : plain.front();
    };
    if (command == "status") {
        auto interface = at_most_one("status [interface]");
        if (!interface) return std::unexpected(interface.error());
        auto s = read_status(nm, *interface);
        if (!s) return std::unexpected(s.error());
        print_status(*s, as_json);
        return {};
    }
    if (command == "on" || command == "off" || command == "toggle") {
        if (!without_double_dash(rest).empty()) return usage_error("Usage: entropy network wifi " + command);
        bool on = command == "on";
        if (command == "toggle") {
            auto now = nm.wifi_on();
            if (!now) return broke(now.error());
            on = !*now;
        }
        if (auto done = nm.set_wifi(on); !done) return broke(done.error());
        if (!as_json) return say(std::string("Wi-Fi radio ") + (on ? "on" : "off")), Done();
        auto s = read_status(nm, std::nullopt);
        if (!s) return std::unexpected(s.error());
        json_line(status_json(*s));
        return {};
    }
    if (command == "list" || command == "scan") {
        bool rescan = command == "scan", known_only = false;
        std::optional<std::string> interface;
        for (std::size_t i = 0; i < rest.size(); ++i) {
            const std::string &word = rest.at(i);
            if (word == "--rescan") rescan = true;
            else if (word == "--known") known_only = true;
            else if (word == "--interface") {
                if (i + 1 >= rest.size()) return usage_error("--interface requires a device name");
                interface = rest.at(++i);
            } else return usage_error("unknown option '" + word + "'");
        }
        if (known_only) {
            auto saved = wifi_profiles(nm);
            if (!saved) return std::unexpected(saved.error());
            print_known(*saved, as_json);
        } else {
            auto rows = nearby(nm, rescan, interface);
            if (!rows) return std::unexpected(rows.error());
            print_nearby(*rows, as_json);
        }
        return {};
    }
    if (command == "connect") return command_connect(nm, rest, as_json);
    if (command == "disconnect") {
        auto interface = at_most_one("disconnect [interface]");
        if (!interface) return std::unexpected(interface.error());
        auto device = pick_device(nm, *interface);
        if (!device) return std::unexpected(device.error());
        if (!*device) return broke("no Wi-Fi interface found");
        const std::string state = (*device)->state_name();
        if (state != "disconnected" && state != "unavailable" && state != "unmanaged")
            if (auto done = nm.disconnect(**device); !done) return broke(done.error());
        auto s = read_status(nm, (*device)->name);
        if (!s) return std::unexpected(s.error());
        if (as_json) json_line(status_json(*s));
        else say("Disconnected " + (*device)->name);
        return {};
    }
    if (command == "forget") return command_forget(nm, rest, as_json);
    // password
    auto interface = at_most_one("password [interface]");
    if (!interface) return std::unexpected(interface.error());
    auto device = pick_device(nm, *interface);
    if (!device) return std::unexpected(device.error());
    if (!*device || (*device)->state_name() != "connected") return broke("no active Wi-Fi connection");
    const auto word = password_of((*device)->name);
    if (!word) return broke(word.error().text);
    if (!as_json) return line(*word), Done();
    Json j = Json::object();
    j.set("interface", (*device)->name);
    j.set("ssid", (*device)->id);
    j.set("password", *word);
    json_line(j);
    return {};
}

}

int wifi(const Words &argv) {
    const auto first_two = std::span(argv).first(std::min<std::size_t>(argv.size(), 2));
    const bool help = std::ranges::any_of(first_two, [](const std::string &a) { return a == "-h" || a == "--help"; });
    if (help && std::ranges::find(first_two, "--") == first_two.end()) return out(usage), 0;
    bool as_json = false, after_dash = false, skip = false;
    Words args;
    for (const std::string &word : argv) {
        if (skip) skip = false;
        else if (!after_dash && word == "--") after_dash = true;
        else if (!after_dash && (word == "--password" || word == "--identity" || word == "--interface")) skip = true;
        else if (!after_dash && word == "--json") {
            as_json = true;
            continue;
        }
        args.push_back(word);
    }
    const std::string command = args.empty() ? "status" : args.front();
    const Words rest(args.begin() + (args.empty() ? 0 : 1), args.end());
    const Done done = dispatch(command, rest, as_json);
    if (done) return 0;
    if (stopping()) return 128 + told_to_stop;
    return complain("entropy-network-wifi: " + done.error().text, done.error().code);
}

}
