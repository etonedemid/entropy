// Author: etonedemid
// entropy-dns, and entropy-network-captive-dns, which NetworkManager's dispatcher starts when a network blocks the chosen servers.
#include "shared.hpp"
#include "tool.hpp"
#include <entropy/lock.hpp>
#include <entropy/socket.hpp>
#include <arpa/inet.h>
#include <net/if.h>
#include <netinet/in.h>
#include <thread>
#include <sys/file.h>

namespace entropy::net {
namespace {

// The paths that sudoers, the dispatcher and the other scripts know.
const std::string nm_conf = "/etc/NetworkManager/conf.d/20-entropy-dns.conf";
const std::string resolved_conf = "/etc/systemd/resolved.conf";
const std::string packaged = "/usr/bin/entropy-dns";

struct Provider {
    std::string_view name, small, v4, v6, resolved;     // the servers, and what resolved.conf gets after "[Resolve]\n"
};
#define QUAD9 "FallbackDNS=9.9.9.9#dns.quad9.net 149.112.112.112#dns.quad9.net 2620:fe::fe#dns.quad9.net 2620:fe::9#dns.quad9.net\n"
constexpr std::array<Provider, 5> providers{{
    {"Cloudflare", "cloudflare", "1.1.1.1 1.0.0.1", "2606:4700:4700::1111 2606:4700:4700::1001",
     "DNS=1.1.1.1#cloudflare-dns.com 1.0.0.1#cloudflare-dns.com 2606:4700:4700::1111#cloudflare-dns.com 2606:4700:4700::1001#cloudflare-dns.com\n" QUAD9 "DNSOverTLS=opportunistic\n"},
    {"Google", "google", "8.8.8.8 8.8.4.4", "2001:4860:4860::8888 2001:4860:4860::8844",
     "DNS=8.8.8.8#dns.google 8.8.4.4#dns.google 2001:4860:4860::8888#dns.google 2001:4860:4860::8844#dns.google\n" QUAD9 "DNSOverTLS=opportunistic\n"},
    {"AliDNS", "alidns", "223.5.5.5 223.6.6.6", "2400:3200::1 2400:3200:baba::1",
     "DNS=223.5.5.5#dns.alidns.com 223.6.6.6#dns.alidns.com 2400:3200::1#dns.alidns.com 2400:3200:baba::1#dns.alidns.com\nFallbackDNS=119.29.29.29#dot.pub 1.12.12.12#dot.pub\nDNSOverTLS=opportunistic\n"},
    {"DHCP", "dhcp", "", "", "DNSOverTLS=no\n"},
    {"Custom", "custom", "", "", ""},
}};

constexpr std::string_view blank = " \t\r\f\v";
std::string_view unindented(std::string_view line) {
    line.remove_prefix(std::min(line.find_first_not_of(blank), line.size()));
    return line;
}
// What follows "KEY =" in LINE; nothing: the line sets something else.
std::optional<std::string_view> value_of(std::string_view line, std::string_view key) {
    line = unindented(line);
    if (!line.starts_with(key)) return std::nullopt;
    line = unindented(line.substr(key.size()));
    if (!line.starts_with('=')) return std::nullopt;
    return line.substr(1);
}
std::string global_servers(std::string_view conf) {
    bool in_default = false;
    for (const std::string &line : lines_of(conf)) {
        std::string_view text = unindented(line);
        if (text.starts_with('#')) continue;
        if (text.starts_with('[')) {
            text = text.substr(0, text.find_last_not_of(blank) + 1);
            in_default = text == "[global-dns-domain-*]";
        } else if (in_default)
            if (const auto value = value_of(text, "servers")) return std::string(*value);
    }
    return {};
}
std::string resolved_servers(std::string_view conf) {
    for (const std::string &line : lines_of(conf))
        if (const auto value = value_of(line, "DNS")) return std::string(*value);
    return {};
}
std::string current_provider() {
    const auto empty = [](const std::string &list) { return list.find_first_not_of(" \t\r\n\f\v,") == std::string::npos; };
    std::string dns = global_servers(text_of(nm_conf, 1U << 16U));
    if (empty(dns)) dns = resolved_servers(text_of(resolved_conf, 1U << 16U));
    if (empty(dns)) return "DHCP";
    const auto has = [&](std::string_view part) { return dns.contains(part); };
    if (has("cloudflare-dns.com") || has("1.1.1.1") || has("2606:4700:4700::1111")) return "Cloudflare";
    if (has("dns.google") || has("8.8.8.8") || has("2001:4860:4860::8888")) return "Google";
    if (has("dns.alidns.com") || has("223.5.5.5") || has("2400:3200::1")) return "AliDNS";
    return "Custom";
}

// -- addresses

// Connects SOCKET to SERVER's port for names. SERVER may end in "%DEVICE", as a link-local address does.
bool port_53(const Fd &socket, int family, const std::string &given) {
    const std::size_t zone = given.find('%');
    const std::string server = given.substr(0, zone);
    const auto to = [&](const auto &where) { return !::connect(socket.get(), reinterpret_cast<const sockaddr *>(&where), sizeof where); };
    if (family == AF_INET) {
        sockaddr_in four{};
        four.sin_family = AF_INET, four.sin_port = htons(53);
        return ::inet_pton(AF_INET, server.c_str(), &four.sin_addr) == 1 && to(four);
    }
    sockaddr_in6 six{};
    six.sin6_family = AF_INET6, six.sin6_port = htons(53);
    if (zone != std::string::npos) {
        const std::string link = given.substr(zone + 1);
        six.sin6_scope_id = ::if_nametoindex(link.c_str());
        if (!six.sin6_scope_id) six.sin6_scope_id = number<unsigned>(link).value_or(0);
    }
    return ::inet_pton(AF_INET6, server.c_str(), &six.sin6_addr) == 1 && to(six);
}

// The address in its usual spelling; nothing: TEXT is none. FAMILY gets AF_INET or AF_INET6.
std::optional<std::string> address_of(const std::string &text, int *family = nullptr) {
    std::array<unsigned char, sizeof(in6_addr)> raw{};
    std::array<char, INET6_ADDRSTRLEN> spelled{};
    for (int kind : {AF_INET, AF_INET6})
        if (!text.contains('\0') && ::inet_pton(kind, text.c_str(), raw.data()) == 1 && ::inet_ntop(kind, raw.data(), spelled.data(), spelled.size())) {
            if (family) *family = kind;
            return std::string(spelled.data());
        }
    return std::nullopt;
}
// "dns+tls://[2620:fe::fe]#dns.quad9.net" and the like, down to the address.
std::string_view bare_address(std::string_view token) {
    for (std::string_view scheme : {"dns+tls://", "dns+udp://"})
        if (token.starts_with(scheme)) token.remove_prefix(scheme.size());
    token = token.substr(0, token.find('#'));
    if (token.starts_with('[')) token.remove_prefix(1);
    if (token.ends_with(']')) token.remove_suffix(1);
    return token;
}
bool name_letters(std::string_view text) {
    return std::ranges::all_of(text, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'; });
}
// A server that may be written into the two files: an address, with what the two programs allow around it.
bool usable_server(std::string_view token) {
    const std::size_t hash = token.find('#');
    if (hash != std::string_view::npos && (token.size() - hash > 254 || !name_letters(token.substr(hash + 1)))) return false;
    std::string_view host = token.substr(0, hash);
    for (std::string_view scheme : {"dns+tls://", "dns+udp://"})
        if (host.starts_with(scheme)) host.remove_prefix(scheme.size());
    if (host.starts_with('[') != host.ends_with(']')) return false;
    std::string_view bare = bare_address(token);
    const std::size_t zone = bare.find('%');
    int family = 0;
    if (zone != std::string_view::npos && !name_letters(bare.substr(zone + 1))) return false;
    return address_of(std::string(bare.substr(0, zone)), &family) && (zone == std::string_view::npos || family == AF_INET6);
}

struct Change {
    std::string nm_servers, v4, v6, resolved;       // nm_servers "": DHCP
};
std::string nm_text(const std::string &servers) {
    return "# Managed by entropy-dns. Remove this file or run entropy dns DHCP to use DHCP DNS again.\n[global-dns]\n\n[global-dns-domain-*]\nservers=" + servers + "\n";
}
// The new file, whole and not yet in place. It keeps the mode of the one it is to replace.
Result<Beside> prepared(const std::string &path, std::string_view text) {
    const std::string target = is_link(path) ? real_path(path) : path;
    const auto old = entropy::status(target);
    const mode_t mode = old ? old->st_mode & 07777U : 0644U;
    auto beside = Beside::of(target, mode);
    if (!beside) return beside;
    if (::fchmod(beside->file().get(), mode)) return failed(errno, "cannot set the mode of", path);
    if (auto done = write_all(beside->file(), text, path); !done) return std::unexpected(std::move(done.error()));
    if (::fsync(beside->file().get())) return failed(errno, "cannot write", path);
    return beside;
}

const std::vector<std::string> english{"LC_ALL=C"};      // nmcli translates its answers

// A connection that cannot be changed does not stop the others. False: one could not.
bool set_connections(const Change &change) {
    const bool pin = !change.nm_servers.empty();
    bool all = true;
    // Its complaint is said aloud: with NetworkManager stopped, nothing else tells that no connection was changed.
    const auto list = run({.words = {"nmcli", "-t", "-f", "UUID,TYPE", "connection", "show"}, .time = 30s, .environment = english, .answer = true, .complain = true});
    for (const std::string &row : lines_of(list ? std::string_view(list->text) : std::string_view())) {
        const std::size_t colon = row.find(':');
        const std::string uuid = row.substr(0, colon), type = colon == std::string::npos ? "" : row.substr(colon + 1);
        if (uuid.empty() || (type != "802-11-wireless" && type != "802-3-ethernet")) continue;
        const auto done = run({.words = {"nmcli", "connection", "modify", uuid, "ipv4.ignore-auto-dns", pin ? "yes" : "no", "ipv4.dns", change.v4,
                                         "ipv6.ignore-auto-dns", pin ? "yes" : "no", "ipv6.dns", change.v6},
                               .time = 30s, .complain = true});
        all = all && done && done->code == 0;
    }
    return all;
}

int reload() {
    const auto active = [] { return code_of({"systemctl", "is-active", "--quiet", "NetworkManager.service"}) == 0; };
    if (active()) {
        if (code_of({"nmcli", "general", "reload", "conf"}) != 0) (void)code_of({"systemctl", "reload", "NetworkManager.service"}, 90s);
        for (const std::string &row : lines_of(said({"nmcli", "-t", "-f", "DEVICE,TYPE,STATE", "device", "status"}, 30s, nullptr, english))) {
            const std::size_t one = row.find(':'), two = row.find(':', one + 1);
            if (one == 0 || two == std::string::npos) continue;
            const std::string type = row.substr(one + 1, two - one - 1);
            if (row.substr(two + 1) == "connected" && (type == "wifi" || type == "ethernet")) (void)code_of({"nmcli", "device", "reapply", row.substr(0, one)});
        }
    }
    if (code_of({"systemctl", "reload", "systemd-resolved.service"}, 90s) != 0) {
        const auto again = run({.words = {"systemctl", "restart", "systemd-resolved.service"}, .time = 90s, .complain = true});
        if (!again) return complain("Error: " + again.error().text);
        if (again->code) return again->code;
    }
    if (active()) (void)code_of({"nmcli", "general", "reload", "dns-full"});
    return 0;
}

// Every file is whole, old or new, and both are written before either takes its place: a full disk changes nothing, and a
// computer that is stopped on the way still has servers to ask.
int apply(const Change &change) {
    ::umask(077);       // the lock is root's alone: whoever can open it can hold it
    // One change at a time: two at once could leave NetworkManager with one provider and resolved with the other.
    const auto held = Lock::take("/run/entropy-dns.lock", Deadline(120s));
    if (!held) return complain("Error: " + held.error().text);
    ::umask(022);
    // The caller's limits come along through sudo. Too big a file is an error to clean up after, not an end on the spot, and
    // what a run left that was killed goes now.
    std::signal(SIGXFSZ, SIG_IGN);
    for (const std::string &path : {nm_conf, is_link(resolved_conf) ? real_path(resolved_conf) : resolved_conf}) {
        const std::string folder(folder_of(path)), left = "." + std::string(base_name(path)) + ".new-";
        for (const Entry &e : entries(folder, 1000))
            if (e.type == DT_REG && e.name.starts_with(left)) ::unlink((folder + "/" + e.name).c_str());
    }
    const bool pin = !change.nm_servers.empty();
    if (auto made = make_folders(std::string(folder_of(nm_conf))); !made) return complain("Error: " + made.error().text);
    std::optional<Beside> nm;
    if (pin) {
        auto file = prepared(nm_conf, nm_text(change.nm_servers));
        if (!file) return complain("Error: " + file.error().text);
        nm.emplace(std::move(*file));
    }
    auto resolved = prepared(resolved_conf, "[Resolve]\n" + change.resolved);
    if (!resolved) return complain("Error: " + resolved.error().text);
    // From here on it goes to the end: a closed window does not leave half of it.
    for (int number : {SIGINT, SIGTERM, SIGHUP}) std::signal(number, SIG_IGN);
    if (nm) {
        if (auto kept = nm->keep(); !kept) return complain("Error: " + kept.error().text);
    } else if (::unlink(nm_conf.c_str()) && errno != ENOENT) return complain("Error: cannot delete " + nm_conf);
    const bool all = set_connections(change);
    if (auto kept = resolved->keep(); !kept) return complain("Error: " + kept.error().text);
    const int code = reload();
    return code || all ? code : 1;
}

// Whether sudo would run exactly this without a password: the matched entry's tags say !authenticate.
bool passwordless(const std::string &word) {
    return said({"sudo", "-n", "-l", "-l", packaged, word}).contains("!authenticate");
}

int custom() {
    line("Enter your DNS servers (space-separated, e.g. '192.168.1.1 1.1.1.1'):");
    std::string typed;
    for (char c = 0; typed.size() <= 4096;) {
        const ssize_t got = ::read(0, &c, 1);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0 || c == '\n') break;
        typed += c;
    }
    if (typed.size() > 4096) return complain("Error: The list of DNS servers is too long.");
    std::ranges::replace(typed, ',', ' ');
    Change change;
    std::size_t count = 0;
    std::string spaced;
    for (std::size_t at = typed.find_first_not_of(blank); at != std::string::npos; at = typed.find_first_not_of(blank, at)) {
        const std::size_t end = std::min(typed.find_first_of(blank, at), typed.size());
        const std::string token = typed.substr(at, end - at);
        at = end;
        if (!usable_server(token) || ++count > 16) return complain("Error: \"" + plain(token.substr(0, 80)) + "\" is no address of a DNS server.");
        const std::string_view bare = bare_address(token);
        std::string &family = bare.contains(':') ? change.v6 : change.v4;
        family += (family.empty() ? "" : " ") + std::string(bare);
        change.nm_servers += (change.nm_servers.empty() ? "" : ",") + token;
        spaced += (spaced.empty() ? "" : " ") + token;
    }
    if (!count) return complain("Error: No DNS servers provided.");
    change.resolved = "DNS=" + spaced + "\n" QUAD9;
    return apply(change);
}

// Root's PATH is the system's alone: a developer's checkout in it could have a "nmcli" of its own.
void pin_path() {
    if (::geteuid() == 0) ::setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/bin:/usr/sbin:/bin:/sbin", 1);
}

}

int dns(const Words &args) {
    pin_path();
    if (args.empty()) return line(current_provider()), 0;
    const auto found = std::ranges::find_if(providers, [&](const Provider &p) { return args.front() == p.name || args.front() == p.small; });
    if (args.size() > 1 || found == providers.end()) return complain("Usage: entropy-dns [Cloudflare|Google|AliDNS|DHCP|Custom]");
    const Provider &p = *found;
    if (::geteuid() != 0) {
        if (p.name == "Custom") out("Configuring custom DNS servers...\n\n");
        const std::string word(p.name);
        // sudo where it can ask here or need not ask, else polkit, which can put a question on the screen.
        std::vector<std::string> words{::isatty(0) || passwordless(word) ? "sudo" : "pkexec", packaged, word};
        auto argv = detail::pointers(words);
        std::signal(SIGPIPE, pipe_before);
        ::execvp(words.front().c_str(), argv.data());
        return complain("entropy-dns: cannot start " + words.front(), 127);
    }
    if (p.name == "Custom") return custom();
    Change change{{}, std::string(p.v4), std::string(p.v6), std::string(p.resolved)};
    if (!change.v4.empty()) {
        change.nm_servers = change.v4 + " " + change.v6;
        std::ranges::replace(change.nm_servers, ' ', ',');
    }
    return apply(change);
}

// ================================================================== captive-dns

namespace {

const std::string probe_host = "detectportal.firefox.com";

struct Fallback {
    std::string conf = nm_conf, state = "/run/entropy-captive-dns";
    std::string self;

    static bool iface(std::string_view name) {
        return !name.empty() && name.size() <= 64 && name_letters(name) && name.front() != '.' && name.front() != '_' && name.front() != '-';
    }
    static bool domain(std::string_view name) {
        if (name.starts_with('~')) name.remove_prefix(1);
        const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); };
        return !name.empty() && name.size() <= 254 && name_letters(name) && letter(name.front()) && letter(name.back()) && !name.contains("..");
    }
    static std::vector<std::string> words_of(std::string_view text) {
        std::vector<std::string> all;
        std::string word;
        for (const char c : text)
            if (!blank.contains(c) && c != ',' && c != '\n') word += c;
            else if (!word.empty()) all.push_back(std::exchange(word, {}));
        if (!word.empty()) all.push_back(word);
        return all;
    }
    static std::vector<std::string> addresses(const std::vector<std::string> &tokens) {
        std::vector<std::string> all;
        for (const std::string &token : tokens) {
            if (token.starts_with('-') || all.size() >= 32) continue;
            const std::string_view bare = bare_address(token);
            const std::size_t zone = bare.find('%');
            int family = 0;
            auto address = address_of(std::string(bare.substr(0, zone)), &family);
            if (address && zone != std::string_view::npos) {
                if (family != AF_INET6 || !name_letters(bare.substr(zone + 1)) || zone + 1 == bare.size() || bare.size() - zone > 65) continue;
                *address += bare.substr(zone);
            }
            if (address && std::ranges::find(all, *address) == all.end()) all.push_back(*address);
        }
        return all;
    }
    std::vector<std::string> pinned() const { return addresses(words_of(global_servers(text_of(conf, 1U << 16U)))); }

    static std::string ask(std::vector<std::string> words) { return said(std::move(words), 10s, nullptr, english); }
    static int do_it(std::vector<std::string> words) {
        const auto got = run({.words = std::move(words), .time = 30s, .environment = english});
        return got ? got->code : 127;
    }
    static void apart(std::vector<std::string> words) { (void)launch({.words = std::move(words), .quiet = true, .own_session = true}); }

    static std::string query() {
        std::string q{'\x51', '\xa7', 1, 0, 0, 1, 0, 0, 0, 0, 0, 0};
        for (std::string_view rest = probe_host; !rest.empty();) {
            const std::string_view part = rest.substr(0, rest.find('.'));
            (q += static_cast<char>(part.size())) += part;
            rest.remove_prefix(std::min(rest.size(), part.size() + 1));
        }
        return q + std::string{0, 0, 1, 0, 1};
    }
    static bool good_answer(std::string_view asked, std::string_view got) {
        const auto byte = [&](std::size_t at) { return static_cast<unsigned char>(got.at(at)); };
        return got.size() >= 12 && got.substr(0, 2) == asked.substr(0, 2) && (byte(2) & 0x80U) && !(byte(3) & 0x0fU) && (byte(6) || byte(7));
    }
    // One question straight to each server, through DEVICE when that is allowed.
    static bool answers(const std::vector<std::string> &servers, const std::string &device) {
        const std::string asked = query();
        for (const std::string &server : servers) {
            int family = 0;
            if (!address_of(server.substr(0, server.find('%')), &family)) continue;
            const Fd socket(::socket(family, SOCK_DGRAM | SOCK_CLOEXEC, 0));
            if (!socket) continue;
            // Without the right to tie it to the device the question goes by the usual way; a device that is gone answers nothing.
            if (iface(device) && ::setsockopt(socket.get(), SOL_SOCKET, SO_BINDTODEVICE, device.c_str(), static_cast<socklen_t>(device.size() + 1)) && errno != EPERM) continue;
            if (!port_53(socket, family, server) || ::send(socket.get(), asked.data(), asked.size(), MSG_NOSIGNAL) < 0) continue;
            if (!ready(socket, POLLIN, Deadline(2s))) continue;
            std::array<char, 512> got{};
            const ssize_t n = ::recv(socket.get(), got.data(), got.size(), MSG_DONTWAIT);
            if (n > 0 && good_answer(asked, {got.data(), static_cast<std::size_t>(n)})) return true;
        }
        return false;
    }

    struct Linked {
        std::string kind, state, ip4, ip6;
        bool full() const { return ip4 == "full" || ip6 == "full"; }
        bool blocked() const { return !full() && (ip4 == "limited" || ip4 == "portal" || ip6 == "limited" || ip6 == "portal"); }
    };
    static std::vector<std::pair<std::string, Linked>> links() {
        std::vector<std::pair<std::string, Linked>> all;
        int code = 0;
        const std::string status = said({"nmcli", "-t", "-f", "DEVICE,TYPE,STATE,IP4-CONNECTIVITY,IP6-CONNECTIVITY", "device", "status"}, 10s, &code, english);
        if (code) return all;
        for (const std::string &row : lines_of(status)) {
            std::vector<std::string> part{""};
            for (const char c : row)
                if (c == ':') part.emplace_back();
                else part.back() += c;
            if (part.size() < 5 || (part.at(1) != "wifi" && part.at(1) != "ethernet") || !iface(part.at(0))) continue;
            all.push_back({part.at(0), {part.at(1), part.at(2), lower_all(trim(part.at(3))), lower_all(trim(part.at(4)))}});
        }
        return all;
    }

    // What the network's own DHCP offers for DEVICE; nothing without a gateway or a server.
    static std::optional<std::pair<std::vector<std::string>, std::vector<std::string>>> offered(const std::string &device) {
        bool gateway = false;
        std::vector<std::string> servers, domains;
        const auto names = [&](const std::string &text) {
            for (std::string token : words_of(text)) {
                while (token.ends_with('.')) token.pop_back();
                if (domain(token) && domains.size() < 32 && std::ranges::find(domains, token) == domains.end()) domains.push_back(token);
            }
        };
        const std::string info = ask({"nmcli", "-e", "no", "-t", "-f", "IP4.GATEWAY,IP6.GATEWAY,IP4.DOMAIN,IP6.DOMAIN,DHCP4.OPTION,DHCP6.OPTION", "device", "show", device});
        for (const std::string &row : lines_of(info)) {
            const std::size_t colon = row.find(':');
            if (colon == std::string::npos) continue;
            const std::string field = row.substr(0, colon), value(trim(std::string_view(row).substr(colon + 1)));
            if (field.starts_with("IP4.GATEWAY") || field.starts_with("IP6.GATEWAY")) gateway = gateway || (!value.empty() && value != "--" && value != "0.0.0.0" && value != "::");
            else if (field.starts_with("IP4.DOMAIN") || field.starts_with("IP6.DOMAIN")) {
                if (value != "--") names(value);
            } else if (const std::size_t equals = value.find(" = "); equals != std::string::npos && (field.starts_with("DHCP4.OPTION") || field.starts_with("DHCP6.OPTION"))) {
                const std::string key(trim(std::string_view(value).substr(0, equals))), right = value.substr(equals + 3);
                if (key == "domain_name_servers" || key == "dhcp6_name_servers")
                    for (const std::string &word : words_of(right)) servers.push_back(word);
                else if (key == "domain_name" || key == "domain_search" || key == "dhcp6_domain_search") names(right);
            }
        }
        auto checked = addresses(servers);
        if (!gateway || checked.empty()) return std::nullopt;
        return std::pair{std::move(checked), std::move(domains)};
    }

    static bool use_dhcp(const std::string &device, const std::vector<std::string> &servers, std::vector<std::string> domains) {
        domains.emplace_back("~.");
        const auto step = [&](const std::string &verb, const std::vector<std::string> &values) {
            std::vector<std::string> words{"resolvectl", verb, "--", device};
            words.insert(words.end(), values.begin(), values.end());
            return do_it(std::move(words)) == 0;
        };
        if (step("dns", servers) && step("domain", domains) && step("dnsovertls", {"no"}) && step("default-route", {"yes"}) && do_it({"resolvectl", "flush-caches"}) == 0) return true;
        (void)do_it({"resolvectl", "revert", "--", device});
        return false;
    }

    std::vector<std::string> markers() const {
        std::vector<std::string> all;
        for (const Entry &e : entries(state, 1000))
            if (e.type == DT_REG && iface(e.name)) all.push_back(e.name);
        std::ranges::sort(all);
        return all;
    }
    void give_back(const std::vector<std::string> &devices) const {
        for (const std::string &device : devices) {
            if (!iface(device)) continue;
            (void)do_it({"resolvectl", "revert", "--", device});
            ::unlink((state + "/" + device).c_str());
        }
        if (devices.empty()) return;
        (void)do_it({"resolvectl", "flush-caches"});
        apart({"nmcli", "general", "reload", "dns-full"});
    }
    void fall_back(const std::vector<std::string> &servers) const {
        bool changed = false;
        for (const auto &[device, link] : links()) {
            if (link.state != "connected" || !link.blocked()) continue;
            const auto dhcp = offered(device);
            if (!dhcp || answers(servers, device) || !use_dhcp(device, dhcp->first, dhcp->second)) continue;
            std::string payload;
            for (const std::string &server : dhcp->first) payload += (payload.empty() ? "" : " ") + server;
            payload += "\n";
            ::umask(022);
            if (!make_folders(state)) continue;
            const auto written = write_if_new(state + "/" + device, payload);
            changed = changed || (written && *written);
        }
        if (changed) apart({"nmcli", "networking", "connectivity", "check"});
    }
    static std::string connectivity() {
        const std::string answer = ask({"nmcli", "networking", "connectivity"});
        return lower_all(trim(answer));
    }

    // True while a link that has the fallback is online and its chosen servers still do not answer.
    bool reconcile(const std::vector<std::string> &servers, bool assume_full = false) const {
        const auto marked = markers();
        if (marked.empty()) return false;
        if (servers.empty()) return give_back(marked), false;
        std::vector<std::string> gone, full;
        const auto known = links();
        if (known.empty()) {
            if (assume_full || connectivity() == "full") full = marked;
        } else
            for (const std::string &device : marked) {
                const auto found = std::ranges::find(known, device, [](const auto &l) { return l.first; });
                if (found == known.end() || found->second.state != "connected") gone.push_back(device);
                else if (found->second.full()) full.push_back(device);
            }
        bool still = false;
        for (const std::string &device : full)
            if (answers(servers, device)) gone.push_back(device);
            else still = true;
        if (!gone.empty()) give_back(gone);
        return still;
    }

    static bool resolved_runs() { return do_it({"systemctl", "is-active", "--quiet", "systemd-resolved.service"}) == 0; }
    void recover() const {
        if (markers().empty()) return;
        const Fd lock(open_raw(AT_FDCWD, state + "/.recover.lock", O_WRONLY | O_CREAT | O_APPEND, 0600));
        if (!lock || ::flock(lock.get(), LOCK_EX | LOCK_NB)) return;
        for (int step = 0;; ++step) {
            const std::array<std::chrono::seconds, 3> backoff{5s, 15s, 30s};
            std::this_thread::sleep_for(step < 3 ? backoff.at(static_cast<std::size_t>(step)) : 60s);
            if (!resolved_runs() || markers().empty() || !reconcile(pinned())) return;
        }
    }

    void on(const std::string &interface, const std::string &action) const {
        if (!resolved_runs()) return;
        if (action == "recover") return recover();
        if (action == "down") {
            if (iface(interface) && is_file(state + "/" + interface)) give_back({interface});
            return;
        }
        if (action != "dns-change" && action != "connectivity-change") return;
        const auto servers = pinned();
        if (servers.empty()) return give_back(markers());
        const std::string now = environment("CONNECTIVITY_STATE", 64);
        const bool changed = action == "connectivity-change";
        if (reconcile(servers, changed && now == "FULL")) apart({self, "network-captive-dns", "", "recover"});
        if (!changed || now == "LIMITED" || now == "PORTAL") fall_back(servers);
    }
};

}

int captive_dns(const Words &args) {
    pin_path();
    Fallback fallback;
    if (::geteuid() != 0) {      // for tests; root's caller says nothing about where to read and write
        if (const std::string path = environment("ENTROPY_NM_DNS_CONF"); !path.empty()) fallback.conf = path;
        if (const std::string path = environment("ENTROPY_CAPTIVE_DNS_STATE"); !path.empty()) fallback.state = path;
    }
    fallback.self = link_text("/proc/self/exe");
    fallback.on(args.empty() ? "" : args.at(0), args.size() > 1 ? args.at(1) : "");
    return 0;
}

}
