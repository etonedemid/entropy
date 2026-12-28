// Author: etonedemid
// The tools that are not here. A script that finds no sign of its tool prints an empty record; for the tools below the same signs are
// looked at here, a few files and names of variables, and only where there is one does the script start. In doubt it starts: a folder
// that is there, a file that cannot be read, a variable with only a space in it count as signs, though the script may find nothing.
#include "usage.hpp"
#include <algorithm>
#include <cstring>

using namespace entropy;

namespace usage {
namespace {

class Signs {
    Refresh &refresh;
    std::string_view agent;
    bool found = false;

    // Is one of NAMES in that file, or is the file something only the script can judge?
    static bool in_file(const std::string &path, std::span<const std::string_view> names) {
        if (!exists(path)) return false;
        const auto text = read_file(path);
        const auto all = text ? Json::parse(*text) : std::nullopt;
        if (!all) return true;
        return all->is_object() && std::ranges::any_of(names, [&](std::string_view name) { return all->find(name) != nullptr; });
    }
    // As the scripts of the sources differ: some take a "~" in it, some do not.
    static List pi_folders() {
        List out{under(home(), ".pi/agent"), pi_agent_dir()};
        if (const std::string given_ = environment("PI_CODING_AGENT_DIR"); !given_.empty()) out.push_back(slashes(given_));
        return out;
    }
public:
    Signs(Refresh &of, std::string_view name) : refresh(of), agent(name) {}
    [[nodiscard]] bool any() const { return found; }

    template <class... N> Signs &variable(N... names) { found = found || (!environment(names, 1U << 16U).empty() || ...); return *this; }
    template <class... P> Signs &path(const P &...paths) { found = found || (exists(paths) || ...); return *this; }
    // A key in the files where pi and omp keep theirs, and opencode did once.
    Signs &key(std::initializer_list<std::string_view> names) {
        const std::vector<std::string_view> all(names);
        for (const auto &folder : pi_folders()) found = found || in_file(under(folder, "auth.json"), all);
        for (const auto &file : {under(omp_agent_dir(), "auth.json"), under(data_home(), "opencode/auth.json")}) found = found || in_file(file, all);
        return *this;
    }
    // Or in a profile of either.
    Signs &profile_key(std::string_view name) {
        for (const char *all : {".pi/profiles", ".omp/profiles"}) {
            const std::string folder = under(home(), all);
            if (found || !exists(folder)) continue;
            const auto fd = open_folder(folder);
            const auto inside = fd ? entries(*fd) : Result<std::vector<Entry>>(std::unexpected(fd.error()));
            found = !inside || std::ranges::any_of(*inside, [&](const Entry &e) { return in_file(under(folder, e.name + "/agent/auth.json"), std::span(&name, 1)); });
        }
        return *this;
    }
    // A key in opencode's database.
    Signs &credential(std::initializer_list<std::string_view> names) {
        if (found) return *this;
        bool readable = true;
        const auto all = opencode_integrations(readable);
        found = !readable || std::ranges::any_of(names, [&](std::string_view name) { return all.contains(std::string(name)); });
        return *this;
    }
    // A session with one of its models, in pi, omp or opencode.
    template <class F> Signs &model(F ours) {
        if (found) return *this;
        const auto in = [&](const std::set<std::string> &all) {
            return std::ranges::any_of(all, [&](const std::string &pair) {
                const std::size_t cut = std::min(pair.find('\n'), pair.size());
                return ours(lower(strip(std::string_view(pair).substr(0, cut))), std::string_view(pair).substr(std::min(cut + 1, pair.size())));
            });
        };
        found = refresh.doubt() || in(refresh.pi()) || in(refresh.opencode());
        return *this;
    }
    Signs &provider(std::initializer_list<std::string_view> names) {
        return model([&](std::string_view name, std::string_view) { return std::ranges::contains(names, name); });
    }
    // Or in Claude Code, Codex or MiniMax Code, which were pointed at it.
    Signs &routed() { found = found || refresh.routed(agent); return *this; }
    // The desktop's keyring. The question is the script's own; the answer goes no further than this.
    Signs &keyring(const List &question) {
        if (found || program(question.front()).empty()) return *this;
        auto said = run({.words = question, .time = seconds(3), .answer = true});
        found = said && !strip(said->text).empty();
        if (said) ::explicit_bzero(said->text.data(), said->text.size());
        return *this;
    }
};

// What only some of the empty records have.
enum : unsigned { sorted = 1, no_prompts = 2, account_wide = 4, no_retry = 8 };

struct Tool {
    std::string_view agent, name;
    unsigned how;
    void (*look)(Signs &);
};

std::string dsh() { const std::string given_ = stripped("DSH_HOME"); return given_.empty() ? under(home(), ".dsh") : slashes(expanded(given_)); }
std::string kimchi_sessions() { return environment("KIMCHI_CODING_AGENT_DIR").empty() ? under(home(), ".config/kimchi/harness/sessions") : under(environment("KIMCHI_CODING_AGENT_DIR"), "sessions"); }

constexpr auto tools = std::to_array<Tool>({
    {"agy", "Gemini", no_retry, [](Signs &s) {
        s.variable("AGY_DIR", "OPENCLAW_STATE_DIR").path(under(home(), ".gemini/antigravity-cli"), under(home(), ".omp/agent/agent.db"), under(home(), ".openclaw/agents"), under(config_home(), "opencode/antigravity-accounts.json"));
        s.key({"google-antigravity"}).model([](std::string_view provider, std::string_view model) { return provider == "google-antigravity" || (provider.starts_with("google") && model.starts_with("antigravity-")); });
        s.keyring({"secret-tool", "lookup", "service", "gemini", "username", "antigravity"});
    }},
    {"copilot", "GitHub Copilot", 0, [](Signs &s) { s.variable("COPILOT_HOME").path(under(home(), ".copilot"), under(config_home(), "entropy/agents/copilot.json")); }},
    {"cursor", "Cursor", no_prompts | account_wide, [](Signs &s) {
        s.variable("CURSOR_AUTH_TOKEN", "CURSOR_API_KEY", "CURSOR_AUTH_PATH").path(under(config_home(), "cursor"), under(config_home(), "Cursor"), under(home(), ".cursor"));
    }},
    {"deepseek", "DeepSeek", 0, [](Signs &s) { s.variable("DEEPSEEK_API_KEY").path(dsh()).key({"deepseek"}).credential({"deepseek"}).provider({"deepseek"}).routed(); }},
    {"devin", "Devin", sorted, [](Signs &s) {
        s.variable("DEVIN_CACHE_DIR", "DEVIN_DATA_DIR").path(under(environment("XDG_CACHE_HOME").empty() ? under(home(), ".cache") : slashes(environment("XDG_CACHE_HOME")), "devin"), under(data_home(), "devin")).provider({"devin"});
    }},
    {"fireworks", "Fireworks", no_prompts | account_wide, [](Signs &s) {
        s.variable("FIREWORKS_API_KEY", "FIREWORKS_AUTH_PATH").path(under(home(), ".fireworks")).key({"fireworks", "fireworks-ai"}).credential({"fireworks-ai"});
    }},
    {"grok", "Grok", 0, [](Signs &s) { s.variable("GROK_HOME").path(under(home(), ".grok"), under(agents_state(), "accounts/grok.json")); }},
    {"grokbot", "Grok Bot", no_prompts, [](Signs &s) {
        s.variable("CURSOR_AUTH_TOKEN", "CURSOR_API_KEY", "CURSOR_AUTH_PATH").path(under(config_home(), "cursor/auth.json"), under(config_home(), "Cursor/User/globalStorage/state.vscdb"));
    }},
    {"hermes", "Hermes", 0, [](Signs &s) { s.variable("HERMES_HOME", "HERMES_DATA_DIR_SUFFIX").path(under(home(), ".hermes")); }},
    {"kimchi", "Kimchi", 0, [](Signs &s) {
        s.variable("KIMCHI_API_KEY", "KIMCHI_CODING_AGENT_DIR").path(under(home(), ".config/kimchi")).model([](std::string_view provider, std::string_view) { return provider.contains("kimchi"); }).routed();
    }},
    {"kimi", "Kimi", 0, [](Signs &s) {
        s.variable("KIMI_API_KEY", "KIMI_CODE_HOME", "KIMI_SHARE_DIR").path(under(home(), ".kimi-code"), under(home(), ".kimi"));
        s.provider({"kimi-coding", "kimi-code", "kimi-code-plan-global", "kimi-code-plan-cn", "moonshotai", "moonshotai-cn", "moonshot"}).routed();
    }},
    {"minimax", "MiniMax", sorted, [](Signs &s) {
        s.variable("MINIMAX_API_KEY", "MMX_CONFIG_DIR").path(under(home(), ".mmx"));
        s.key({"minimax", "minimax-cn", "minimax-coding-plan", "minimax-cn-coding-plan"}).credential({"minimax", "minimax-cn", "minimax-coding-plan", "minimax-cn-coding-plan"});
        s.provider({"minimax", "minimax-cn", "minimax-coding-plan", "minimax-cn-coding-plan"}).routed();
    }},
    {"muse", "Muse", sorted, [](Signs &s) { s.variable("MUSE_DATA_DIR", "MUSE_AUTH_PATH").path(under(data_home(), "muse"), under(config_home(), "muse")).provider({"meta", "muse-code"}); }},
    {"ollama", "Ollama Cloud", sorted, [](Signs &s) {
        s.variable("OLLAMA_API_KEY").path(under(config_home(), "entropy/agents/ollama.json")).key({"ollama-cloud"});
        s.model([](std::string_view provider, std::string_view model) { return provider == "ollama-cloud" || (provider == "ollama" && cloud_model(model)); }).routed();
    }},
    {"openrouter", "OpenRouter", 0, [](Signs &s) {
        s.variable("OPENROUTER_API_KEY", "OPENROUTER_MANAGEMENT_KEY").path(under(config_home(), "entropy/agents/openrouter.json"), dsh(), kimchi_sessions());
        s.key({"openrouter"}).credential({"openrouter"}).provider({"openrouter"}).routed();
    }},
    {"qwen", "Qwen Code", 0, [](Signs &s) {
        s.variable("QWEN_HOME", "QWEN_RUNTIME_DIR").path(under(home(), ".qwen"));
        s.provider({"alibaba-coding-plan", "alibaba-coding-plan-cn", "alibaba-token-plan", "alibaba-token-plan-cn", "qwen-token-plan", "qwen-token-plan-cn", "qwen-token-plan-individual", "qwen-portal"}).routed();
    }},
    {"synthetic", "Synthetic", sorted, [](Signs &s) {
        s.variable("SYNTHETIC_API_KEY").key({"synthetic"}).profile_key("synthetic").credential({"synthetic"}).provider({"synthetic"}).routed();
    }},
    {"vibe", "Mistral Vibe", 0, [](Signs &s) { s.variable("VIBE_HOME").path(under(home(), ".vibe")).provider({"mistral"}); }},
    {"zai", "Z.ai", 0, [](Signs &s) {
        s.variable("ZAI_API_KEY", "ZHIPU_API_KEY", "ZHIPUAI_API_KEY").path(under(config_home(), "entropy/agents/zai.json"), under(omp_agent_dir(), ".env"), under(pi_agent_dir(), ".env"));
        s.key({"zai", "zhipu"}).credential({"zai", "zhipuai"});
        s.provider({"zai", "zhipu", "zai-coding-cn", "zhipu-coding-plan", "zhipuai", "zai-coding-plan", "zhipuai-coding-plan"}).routed();
    }},
});

}

bool harness_there() {
    const auto set = [](std::initializer_list<const char *> names) { return std::ranges::any_of(names, [](const char *name) { return !environment(name, 1U << 16U).empty(); }); };
    return set({"HERMES_HOME", "HERMES_DATA_DIR_SUFFIX", "KIMI_CODE_HOME", "QWEN_HOME", "QWEN_RUNTIME_DIR", "VIBE_HOME"}) || exists(under(home(), ".hermes")) || exists(under(home(), ".kimi-code/sessions"))
        || exists(under(home(), ".qwen")) || exists(under(home(), ".vibe"));
}

std::optional<std::string> absent_record(std::string_view agent, Refresh &refresh) {
    const auto at = std::ranges::find(tools, agent, &Tool::agent);
    if (at == tools.end()) return std::nullopt;
    Signs signs(refresh, agent);
    at->look(signs);
    if (signs.any()) return std::nullopt;
    Json out = base_record(at->agent, at->name);
    if (at->how & no_prompts) out.set("hasPromptStats", false);
    if (at->how & account_wide) out.set("scope", "account");
    if (at->how & no_retry) out.set("retryAdvised", false);
    return at->how & sorted ? sorted_dump(out) : dump(out);
}

std::optional<std::string> record(std::string_view agent, Refresh &refresh) {
    if (agent == "claude") return claude_record(refresh);
    if (agent == "codex") return codex_record(refresh);
    if (agent == "opencode") return opencode_record(refresh);
    if (agent == "local") return local_record(refresh);
    return absent_record(agent, refresh);
}

}
