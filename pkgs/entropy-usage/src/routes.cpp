// Author: etonedemid
// Whose model is it? A program can be pointed at somebody else's server, and then the use counts there. The rules of collectors.py.
#include "usage.hpp"
#include <algorithm>
#include <arpa/inet.h>

using namespace entropy;

namespace usage {
namespace {

constexpr auto hosts = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"api.z.ai", "zai"}, {"open.bigmodel.cn", "zai"}, {"ollama.com", "ollama"}, {"api.minimax.io", "minimax"}, {"api.minimaxi.com", "minimax"}, {"api.deepseek.com", "deepseek"}, {"api.moonshot.ai", "kimi"},
    {"api.moonshot.cn", "kimi"}, {"api.kimi.com", "kimi"}, {"api.kimi.ai", "kimi"}, {"aliyuncs.com", "qwen"}, {"alibabacloud.com", "qwen"}, {"qwen.ai", "qwen"}, {"openrouter.ai", "openrouter"},
    {"api.synthetic.new", "synthetic"}, {"kimchi.dev", "kimchi"}});
constexpr auto claude_models = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"glm-", "zai"}, {"minimax-", "minimax"}, {"deepseek-", "deepseek"}, {"kimi-", "kimi"}, {"moonshot", "kimi"}, {"hf:", "synthetic"}, {"syn:", "synthetic"}});
constexpr std::string_view native = "openai";

bool of_domain(std::string_view host, std::string_view name) { return host == name || (host.ends_with(name) && host.size() > name.size() && host[host.size() - name.size() - 1] == '.'); }

// What may stand between [ and ]: an address of version 6, with a zone or not, or one of a version to come.
bool address_in_brackets(std::string_view text) {
    if (text.starts_with('v')) {
        const std::size_t dot = text.find('.');
        return dot != std::string_view::npos && dot > 1 && dot + 1 < text.size() && text.substr(1, dot - 1).find_first_not_of("0123456789abcdefABCDEF") == std::string_view::npos;
    }
    in6_addr six{};
    const std::size_t zone = text.find('%');
    return ::inet_pton(AF_INET6, std::string(text.substr(0, zone)).c_str(), &six) == 1 && (zone == std::string_view::npos || (zone + 1 < text.size() && !text.substr(zone + 1).contains('%')));
}

// urllib.parse.urlsplit(url).hostname
std::string host_of(std::string_view given) {
    std::string url;
    for (char c : strip(given)) if (c != '\t' && c != '\r' && c != '\n') url += c;
    std::string_view rest = url;
    while (!rest.empty() && static_cast<unsigned char>(rest.front()) <= 0x20) rest.remove_prefix(1);
    const std::size_t colon = rest.find(':');
    if (colon != std::string_view::npos && colon > 0 && (is_upper(rest[0]) || is_lower(rest[0]))
        && std::ranges::all_of(rest.substr(0, colon), [](char c) { return is_digit(c) || is_upper(c) || is_lower(c) || c == '+' || c == '-' || c == '.'; })) rest.remove_prefix(colon + 1);
    if (!rest.starts_with("//")) return {};
    rest.remove_prefix(2);
    rest = rest.substr(0, rest.find_first_of("/?#"));
    const bool opens = rest.contains('['), closes = rest.contains(']');
    if (opens != closes) return {};
    rest = rest.substr(rest.rfind('@') + 1);
    if (opens) {
        const std::size_t from = rest.find('['), to = rest.find(']');
        if (from != 0 || to == std::string_view::npos || (to + 1 < rest.size() && rest[to + 1] != ':')) return {};
        rest = rest.substr(1, to - 1);
        if (!address_in_brackets(rest)) return {};
    } else rest = rest.substr(0, rest.find(':'));
    std::string host = lower(rest);
    while (host.ends_with('.')) host.pop_back();
    return host;
}

bool own_address(const std::string &host) {
    in_addr four{};
    in6_addr six{};
    const std::string plain = host.substr(0, host.find('%'));
    if (!host.contains('%') && ::inet_pton(AF_INET, host.c_str(), &four) == 1) {
        const std::uint32_t a = ntohl(four.s_addr);
        const auto in = [&](std::uint32_t net, unsigned bits) { return a >> (32U - bits) == net >> (32U - bits); };
        // ipaddress' is_private: the networks of its list but the two that are for everybody.
        return in(0x7f000000, 8) || in(0xa9fe0000, 16) || in(0x00000000, 8) || in(0x0a000000, 8) || in(0xac100000, 12) || (in(0xc0000000, 24) && !in(0xc0000009, 32) && !in(0xc000000a, 32)) || in(0xc0000200, 24)
            || in(0xc0a80000, 16) || in(0xc6120000, 15) || in(0xc6336400, 24) || in(0xcb007100, 24) || in(0xf0000000, 4);
    }
    if (::inet_pton(AF_INET6, plain.c_str(), &six) != 1) return false;
    const std::span<const std::uint8_t, 16> b(six.s6_addr);
    const auto starts = [&](std::initializer_list<unsigned> bytes, unsigned bits) {
        unsigned n = 0;
        for (unsigned byte : bytes) {
            const unsigned left = bits - n * 8, mask = left >= 8 ? 0xffU : 0xffU << (8 - left) & 0xffU;
            if ((b[n] & mask) != (byte & mask)) return false;
            ++n;
        }
        return true;
    };
    if (std::ranges::all_of(b.first(10), [](unsigned x) { return x == 0; }) && b[10] == 0xff && b[11] == 0xff) {
        std::string four_ = std::to_string(b[12]) + "." + std::to_string(b[13]) + "." + std::to_string(b[14]) + "." + std::to_string(b[15]);
        return own_address(four_);
    }
    if (std::ranges::all_of(b.first(15), [](unsigned x) { return x == 0; }) && b[15] <= 1) return true;
    if (starts({0x20, 0x01, 0x00}, 23))
        return !(starts({0x20, 0x01, 0x00, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}, 128) || starts({0x20, 0x01, 0x00, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2}, 128) || starts({0x20, 0x01, 0x00, 0x03}, 32)
                 || starts({0x20, 0x01, 0x00, 0x04, 0x01, 0x12}, 48) || starts({0x20, 0x01, 0x00, 0x20}, 28) || starts({0x20, 0x01, 0x00, 0x30}, 28));
    return starts({0x01, 0x00, 0, 0, 0, 0, 0, 0}, 64) || starts({0x20, 0x01, 0x0d, 0xb8}, 32) || starts({0x20, 0x02}, 16) || starts({0x3f, 0xff, 0x00}, 20) || starts({0xfc}, 7) || starts({0xfe, 0x80}, 10)
        || starts({0x00, 0x64, 0xff, 0x9b, 0x00, 0x01}, 48);
}

}

bool self_hosted(std::string_view url) {
    const std::string host = host_of(url);
    if (host.empty()) return false;
    if (host == "localhost" || own_address(host)) return true;
    in_addr four{};
    in6_addr six{};
    if (::inet_pton(AF_INET, host.c_str(), &four) == 1 || ::inet_pton(AF_INET6, host.substr(0, host.find('%')).c_str(), &six) == 1) return false;
    if (!host.contains('.')) return true;
    return std::ranges::any_of(std::to_array<std::string_view>({".home", ".lan", ".local", ".internal", ".localdomain", ".home.arpa"}), [&](std::string_view end) { return host.ends_with(end); });
}

std::string endpoint_owner(std::string_view url) {
    const std::string host = host_of(url);
    if (host.empty()) return {};
    for (const auto &[name, owner] : hosts) if (of_domain(host, name)) return std::string(owner);
    return self_hosted(url) ? "local" : "";
}

bool cloud_model(std::string_view model) {
    const std::string name = lower(model);
    const std::size_t colon = name.rfind(':');
    if (colon == std::string::npos) return false;
    const std::string_view tag = std::string_view(name).substr(colon + 1);
    return tag == "cloud" || tag.ends_with("-cloud");
}

std::string claude_base_url(const std::string &folder) {
    const Json settings = read_object(under(folder, "settings.json"));
    const Json &found = settings["env"]["ANTHROPIC_BASE_URL"];
    return std::string(strip(given(found) ? str(found) : environment("ANTHROPIC_BASE_URL")));
}
std::string claude_endpoint(std::string_view base_url) {
    const std::string host = host_of(base_url);
    if (host.empty() || of_domain(host, "anthropic.com")) return {};
    const std::string owner = endpoint_owner(base_url);
    return owner.empty() ? "other" : owner;
}
std::string claude_owner(const std::string *model, std::string_view endpoint) {
    if (!endpoint.empty() && endpoint != "local" && endpoint != "other") return std::string(endpoint);
    const std::string name = model ? lower(*model) : "";
    if (cloud_model(name)) return "ollama";
    if (!model || name.contains("claude")) return "claude";
    if (endpoint == "local") return "local";
    if (endpoint == "other") return {};
    for (const auto &[start, owner] : claude_models) if (name.starts_with(start)) return std::string(owner);
    return {};
}

// ---- Codex ------------------------------------------------------------------------------------------------------------------------
namespace {

bool openai_model(std::string_view model) {
    const std::string whole = lower(strip(model)), name(base_name(whole));
    if (name.starts_with("gpt-oss")) return false;
    return name.empty() || name.starts_with("gpt-") || name.starts_with("chatgpt-") || name.contains("codex") || (name.size() >= 2 && name[0] == 'o' && name[1] >= '1' && name[1] <= '9' && (name.size() == 2 || (name[2] == '-' && !name.contains('\n'))));
}
std::string native_class(std::string_view base) {
    const std::string host = host_of(base);
    if (host.empty() || of_domain(host, "openai.com") || of_domain(host, "chatgpt.com")) return {};
    const std::string owner = endpoint_owner(base);
    return owner.empty() ? "other" : owner;
}
Json settings_in(const std::string &path) {
    const auto text = read_file(path);
    return text ? toml(*text).value_or(Json::object()) : Json::object();
}
std::map<std::string, std::string> settings_urls() {
    const std::string folder = codex_home();
    std::map<std::string, std::string> urls;
    std::map<std::string, std::optional<std::string>> profiles;
    std::string plain_model;
    List files{"/etc/codex/config.toml", under(folder, "config.toml")}, more;
    for (const auto &entry : entries(folder)) if (entry.name.ends_with(".config.toml")) more.push_back(under(folder, entry.name));
    std::ranges::sort(more);
    files.insert(files.end(), more.begin(), more.end());
    for (const auto &path : files) {
        const Json all = settings_in(path);
        const Json &providers = all["model_providers"], &base = all["openai_base_url"];
        for (std::size_t i = 0; providers.is_object() && i < providers.items.size(); ++i)
            if (providers.items[i].is_object()) { const Json &url = providers.items[i]["base_url"]; urls[lower(providers.keys[i])] = url.truthy() ? str(url) : ""; }
        const std::string model = all["model"].is_string() ? lower(strip(all["model"].text)) : "";
        if (base_name(path) != "config.toml") {
            if (!model.empty() && base.is_string() && !openai_model(model)) {
                const auto [at, fresh] = profiles.try_emplace(model, base.text);
                if (!fresh && at->second != base.text) at->second.reset();
            }
            continue;
        }
        if (base.is_string()) urls[std::string(native)] = base.text;
        if (!model.empty()) plain_model = model;
    }
    for (const auto &[model, base] : profiles) if (base && model != plain_model) urls[std::string(native) + "@" + model] = *base;
    return urls;
}

}

bool codex_native_key(std::string_view provider) { return provider == native || provider.starts_with("openai@"); }
std::string Codex::url(std::string_view name) const {
    const auto at = urls.find(std::string(name));
    return at == urls.end() ? std::string() : at->second;
}

Codex codex_routes() {
    const std::string path = under(agents_state(), "local-codex-providers.json"), key = codex_home();
    Json all = read_object(path);
    Json homes = all["homes"].is_object() ? all["homes"] : Json::object();
    std::map<std::string, std::string> known;
    if (const Json &here = homes[key]; here.is_object())
        for (std::size_t i = 0; i < here.items.size(); ++i)
            if (here.items[i].is_string() && !here.items[i].text.empty() && !codex_native_key(here.keys[i])) known[here.keys[i]] = here.items[i].text;
    Codex out{known};
    for (const auto &[id, url] : settings_urls()) out.urls[id] = url;
    std::map<std::string, std::string> keep;
    for (const auto &[id, url] : out.urls) if (!url.empty() && !codex_native_key(id)) keep[id] = url;
    if (keep != known) {
        Json mine = Json::object();
        for (const auto &[id, url] : keep) mine.set(id, url);
        homes.set(key, std::move(mine));
        Json file = Json::object();
        file.set("homes", std::move(homes));
        if (!make_folders(agents_state()) || !write_json(path, sorted_dump(file) + "\n")) warn("codex", "could not remember Codex providers");
    }
    return out;
}

std::string codex_route_owner(std::string_view provider, std::string_view model, const Codex &routes) {
    const std::string name = lower(strip(provider));
    if (name.empty() || name == native) {
        const std::string profile = std::string(native) + "@" + lower(strip(model));
        const std::string endpoint = native_class(routes.urls.contains(profile) ? routes.url(profile) : routes.url(native));
        if (!endpoint.empty() && endpoint != "local" && endpoint != "other") return endpoint;
        if (!endpoint.empty() && cloud_model(model)) return "ollama";
        if (endpoint.empty() || openai_model(model)) return "codex";
        return endpoint == "local" ? "local" : "";
    }
    const std::string owner = endpoint_owner(routes.url(name));
    if (!owner.empty() && owner != "local") return owner;
    if (name == "ollama-cloud" || (name == "ollama" && cloud_model(model))) return "ollama";
    return owner == "local" && !cloud_model(model) ? "local" : "";
}

Json codex_match(const Codex &routes) {
    Json out = Json::array();
    for (const auto &[id, url] : routes.urls) {
        Json one = Json::array();
        one.push(id);
        one.push(codex_native_key(id) ? native_class(url) : endpoint_owner(url));
        out.push(std::move(one));
    }
    return out;
}

}
