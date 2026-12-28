// Author: etonedemid
// Codex' rollouts: one file for each session, ~/.codex/sessions, for the last thirty days. As the transcripts of Claude Code, what
// counts of a file is kept and only what was added is read.
#include "usage.hpp"
#include <algorithm>
#include <zstd.h>

using namespace entropy;

namespace usage {
namespace {

struct Use {
    Day day = no_day;
    std::uint32_t model = 0;
    Tokens tokens{};
    std::int64_t prompts = 0;
};
struct Rollout {
    Found file;
    std::string provider;
    std::uint64_t session = 0;                              // 0: a helper's, whose starter nobody knows
    std::vector<Use> uses;
    // Where the next read goes on
    bool resumable = true, meta = false, typed = true, records = false;
    std::uint64_t ends = 0, total = 0;                      // TOTAL: the sum of the last count, which is sometimes said twice
    std::int64_t offset = 0;
    std::uint32_t model = 0;
    std::vector<Day> waiting;                               // prompts whose model is not known yet
    std::vector<std::uint64_t> answers;
};

constexpr std::array nothing = std::to_array<Want>({{""}});
constexpr std::array count_keys = std::to_array<Want>({{"input_tokens"}, {"cached_input_tokens"}, {"cache_write_input_tokens"}, {"output_tokens"}, {"reasoning_output_tokens"}, {"total_tokens"}});
constexpr std::array info_keys = std::to_array<Want>({{"last_token_usage", count_keys}, {"total_token_usage"}});
constexpr std::array type_key = std::to_array<Want>({{"type"}});
constexpr std::array inner_keys = std::to_array<Want>({{"type"}, {"info", info_keys}});
constexpr std::array source_keys = std::to_array<Want>({{"subagent", nothing}, {"internal", nothing}});
constexpr std::array model_key = std::to_array<Want>({{"model"}});
constexpr std::array mode_keys = std::to_array<Want>({{"settings", model_key}});
constexpr std::array settings_keys = std::to_array<Want>({{"model"}, {"collaboration_mode", mode_keys}});
constexpr std::array payload_keys = std::to_array<Want>({{"type"}, {"kind"}, {"item", type_key}, {"thread_settings", settings_keys}, {"model"}, {"model_slug"}, {"model_provider"}, {"source", source_keys}, {"id"}, {"session_id"},
    {"parent_thread_id"}, {"response_id"}, {"thread_token_usage", count_keys}, {"usage", count_keys}, {"info", info_keys}, {"payload", inner_keys}});
constexpr std::array entry_keys = std::to_array<Want>({{"type"}, {"timestamp"}, {"payload", payload_keys}, {"info", info_keys}});

bool is(const Json &value, std::string_view text) { return value.is_string() && value.text == text; }

class Reader {
    Rollout &r;
    Names &names;
    std::unordered_set<std::uint64_t> answers;
    static const Marks &marks() {
        static const Marks all({"\"token_count\"", "\"token_usage_record\"", "\"turn_context\"", "\"thread_settings_applied\"", "\"session_meta\"", "\"user_message\"", "\"UserMessage\""});
        return all;
    }
    Day day_of(const Json &entry) {
        const Json &when = entry["timestamp"];
        if (when.type != Json::Null) return local_day(&when);
        r.resumable = false;                                // its day is the file's, which changes with the next line
        return day_at(r.file.mtime / 1'000'000'000);
    }
    void begin(const Json &meta) {
        r.meta = true;
        r.provider = given(meta["model_provider"]) ? lower(strip(str(meta["model_provider"]))) : "";
        if (r.provider.empty() || r.provider == "openai") r.model = names.of("codex");
        const Json &source = meta["source"];
        r.typed = !(source.is_object() && (source.find("subagent") || source.find("internal")));
        const Json &thread = meta["id"];
        r.session = 0;
        if (r.typed) r.session = name_sum(given(thread) ? str(thread) : r.file.path);
        else for (const char *key : {"session_id", "parent_thread_id"})
            if (given(meta[key]) && !(meta[key] == thread)) { r.session = name_sum(str(meta[key])); break; }
    }
    void line(std::string_view text, bool whole) {
        const auto entry = pick(text, entry_keys);
        if (!entry || !entry->is_object()) return;
        if (!whole) r.resumable = false;
        const Json &type = (*entry)["type"], &payload = (*entry)["payload"];
        if (is(type, "session_meta")) { if (!r.meta) begin(payload); return; }
        if (!r.meta) r.meta = true, r.model = names.of("codex");
        const bool event = is(type, "event_msg");
        if (event && ((is(payload["type"], "user_message") && (payload["kind"].type == Json::Null || is(payload["kind"], "plain"))) || (is(payload["type"], "item_completed") && is(payload["item"]["type"], "UserMessage")))) {
            const Day day = day_of(*entry);
            if (r.typed && day != no_day) r.waiting.push_back(day);
            return;
        }
        if (is(type, "turn_context")) {
            const Json &name = either(payload["model"], payload["model_slug"]);
            if (given(name)) r.model = names.of(str(name));
            return;
        }
        if (event && is(payload["type"], "thread_settings_applied")) {
            const Json &settings = payload["thread_settings"], &name = either(settings["model"], settings["collaboration_mode"]["settings"]["model"]);
            if (given(name)) { r.model = names.of(str(name)); return; }
        }
        const Json *used = nullptr, *total = nullptr;
        if (is(type, "token_usage_record")) {
            r.records = true;
            std::string key = given(payload["response_id"]) ? str(payload["response_id"]) : "";
            for (const Want &field : count_keys) key += "\n" + std::to_string(token_count(payload["thread_token_usage"][field.key]));
            if (!answers.insert(quick(key)).second) return;
            used = &payload["usage"];
        } else {
            const Json *inner = given(payload) ? &payload : &*entry;
            if (is(type, "response_item") && inner->is_object() && given((*inner)["payload"])) inner = &(*inner)["payload"];
            if (!is((*inner)["type"], "token_count") || r.records) return;
            used = &(*inner)["info"]["last_token_usage"];
            total = &(*inner)["info"]["total_token_usage"];
        }
        Tokens tokens{};
        tokens[2] = token_count((*used)["cached_input_tokens"]);
        tokens[3] = token_count((*used)["cache_write_input_tokens"]);
        tokens[0] = std::max<std::int64_t>(0, token_count((*used)["input_tokens"]) - tokens[2] - tokens[3]);
        tokens[1] = token_count((*used)["output_tokens"]);
        if (tokens == Tokens{}) return;
        if (total && total->is_object() && !total->items.empty()) {
            const std::uint64_t sum = name_sum(sorted_dump(normal(*total)));
            if (sum == r.total) return;
            r.total = sum;
        }
        const Day day = day_of(*entry);
        if (day == no_day) return;
        Use &use = place(day);
        add(use.tokens, tokens);
        for (const Day asked : r.waiting) ++place(asked).prompts;
        r.waiting.clear();
    }
    Use &place(Day day) {
        const auto at = std::ranges::find_if(r.uses, [&](const Use &u) { return u.day == day && u.model == r.model; });
        if (at != r.uses.end()) return *at;
        return r.uses.emplace_back(Use{day, r.model, {}, 0});
    }
public:
    Reader(Rollout &into, Names &all) : r(into), names(all), answers(into.answers.begin(), into.answers.end()) {}
    int read(Feed &feed) {
        for (Line next; feed.next(next);) {
            if (next.whole) r.offset += next.size;
            if (!marks().in(next.text)) continue;
            for (std::string_view rest = next.text; !rest.empty();) {       // a lone \r ends a line too, for them
                const std::string_view one = rest.substr(0, rest.find_first_of("\r\n"));
                rest.remove_prefix(std::min(rest.size(), one.size() + 1));
                if (marks().in(one)) line(one, next.whole);
            }
        }
        r.answers.assign(answers.begin(), answers.end());
        std::ranges::sort(r.answers);
        return feed.error();
    }
};

class Unpacked {                                            // of a .zst, as it is read
    struct Free { void operator()(ZSTD_DStream *s) const { ZSTD_freeDStream(s); } };
    const Fd &fd;
    std::unique_ptr<ZSTD_DStream, Free> stream{ZSTD_createDStream()};
    std::string in = std::string(1U << 17U, '\0');
    std::size_t size = 0, at = 0;
    std::int64_t offset = 0;
    bool inside = false;                                    // a frame that is not over
public:
    explicit Unpacked(const Fd &from) : fd(from) {}
    ssize_t operator()(std::span<char> room) {
        ZSTD_outBuffer out{room.data(), room.size(), 0};
        while (out.pos == 0) {
            if (at == size) {
                ssize_t n;
                do n = ::pread(fd.get(), in.data(), in.size(), offset); while (n < 0 && errno == EINTR);
                if (n < 0) return -1;
                if (n == 0) { errno = EIO; return inside ? -1 : 0; }
                offset += n, size = static_cast<std::size_t>(n), at = 0;
            }
            ZSTD_inBuffer from{in.data(), size, at};
            const std::size_t left = stream ? ZSTD_decompressStream(stream.get(), &out, &from) : static_cast<std::size_t>(-1);
            if (!stream || ZSTD_isError(left)) { errno = EIO; return -1; }
            at = from.pos;
            inside = left != 0;
        }
        return static_cast<ssize_t>(out.pos);
    }
};

// Reads what is new into R. After an error R holds what was read before it.
int read_rollout(Rollout &r, const Found &now, Names &names) {
    if (r.file.inode && r.file.mtime == now.mtime && r.file.size == now.size) return 0;
    auto fd = open_file(now.path);
    if (!fd) { r = {}; r.file = now, r.session = name_sum(now.path); return fd.error().code ? fd.error().code : EISDIR; }
    const bool packed_ = now.path.ends_with(".zst");
    if (!(r.resumable && r.offset && !packed_ && now.size > r.file.size && r.file.device == now.device && r.file.inode == now.inode && r.ends == ends_of(*fd, r.offset))) {
        r = {};
        r.session = name_sum(now.path);
        r.model = names.of("local");
    }
    r.file = now;
    Feed feed = packed_ ? Feed([unpack = std::make_shared<Unpacked>(*fd)](std::span<char> room) { return (*unpack)(room); }) : Feed(*fd, r.offset);
    const int code = Reader(r, names).read(feed);
    if (packed_) r.resumable = false;
    r.ends = ends_of(*fd, r.offset);
    return code;
}

constexpr std::string_view kind = "codex 1";

std::string packed(const std::vector<Rollout> &files, const Names &names) {
    Out out;
    out.count(names.size());
    for (std::uint32_t i = 0; i < names.size(); ++i) out.text(names[i]);
    out.count(files.size());
    for (const Rollout &r : files) {
        out.text(r.file.path);
        out.number(r.file.size), out.number(r.file.mtime), out.count(r.file.device), out.count(r.file.inode);
        out.text(r.provider);
        out.whole(r.session);
        out.count((r.resumable ? 1U : 0U) | (r.meta ? 2U : 0U) | (r.typed ? 4U : 0U) | (r.records ? 8U : 0U));
        out.whole(r.ends), out.whole(r.total), out.number(r.offset), out.count(r.model);
        out.count(r.uses.size());
        for (const Use &u : r.uses) {
            out.number(u.day), out.count(u.model), out.number(u.prompts);
            for (std::int64_t n : u.tokens) out.number(n);
        }
        out.count(r.waiting.size());
        for (Day d : r.waiting) out.number(d);
        out.count(r.answers.size());
        for (std::uint64_t a : r.answers) out.whole(a);
    }
    return out.all();
}
bool unpacked(std::string_view bytes, std::vector<Rollout> &files, Names &names) {
    In in(bytes);
    const std::size_t several = in.several(1);
    for (std::size_t i = 0; i < several; ++i) if (names.of(in.text()) != i) return false;
    bool good = true;
    const auto model = [&] { const std::uint64_t n = in.count(); good = good && n < names.size(); return static_cast<std::uint32_t>(n); };
    files.resize(in.several(30));
    for (Rollout &r : files) {
        r.file.path = in.text();
        r.file.size = in.number(), r.file.mtime = in.number(), r.file.device = in.count(), r.file.inode = in.count();
        r.provider = in.text();
        r.session = in.whole();
        const std::uint64_t how = in.count();
        r.resumable = how & 1U, r.meta = how & 2U, r.typed = how & 4U, r.records = how & 8U;
        r.ends = in.whole(), r.total = in.whole(), r.offset = in.number(), r.model = model();
        r.uses.resize(in.several(7));
        for (Use &u : r.uses) {
            u.day = static_cast<Day>(in.number()), u.model = model(), u.prompts = in.number();
            for (auto &n : u.tokens) n = in.number();
        }
        r.waiting.resize(in.several(1));
        for (Day &d : r.waiting) d = static_cast<Day>(in.number());
        r.answers.resize(in.several(8));
        for (auto &a : r.answers) a = in.whole();
        if (!in.good() || !good) return false;
    }
    return in.done();
}

}

struct Rollouts {
    Names names;
    std::vector<Rollout> files;
};

bool rollout_holds(const std::string &path, std::string_view more);
bool rollout_holds(const std::string &path, std::string_view more) {
    Rollouts all, whole, back;
    Rollout grown, once;
    (void)read_rollout(grown, look_at(path), all.names);
    if (!grown.resumable) all.names = {};                   // read anew: a name from half a line would stay in the list, unused
    if (!write_all(Fd(open_raw(AT_FDCWD, path, O_WRONLY | O_APPEND)), more, path)) return true;
    if (read_rollout(grown, look_at(path), all.names) || read_rollout(once, look_at(path), whole.names)) return true;
    all.files.push_back(std::move(grown)), whole.files.push_back(std::move(once));
    const std::string bytes = packed(all.files, all.names);
    return bytes == packed(whole.files, whole.names) && unpacked(bytes, back.files, back.names) && packed(back.files, back.names) == bytes;
}
bool rollouts_from(std::string_view bytes);
bool rollouts_from(std::string_view bytes) {
    Rollouts all;
    return unpacked(bytes, all.files, all.names);
}

CodexStore::CodexStore(bool from_scratch) : home_(codex_home()), zone_(zone()), again(from_scratch) {
    const std::int64_t since = (now_ms() / 1000 - 30LL * 24 * 60 * 60) * 1'000'000'000;
    for (const char *name : {"sessions", "archived_sessions"}) {
        const std::string root = under(home_, name);
        if (!is_folder(root)) continue;
        auto all = files_under(root, [](const Entry &e) { return e.name.ends_with(".jsonl") || e.name.ends_with(".jsonl.zst"); });
        const std::unordered_set<std::string> there(all.begin(), all.end());
        for (auto &path : all) {
            // A session that is packed away stands beside itself for a moment.
            if (path.ends_with(".zst") && there.contains(path.substr(0, path.size() - 4))) continue;
            Found file = look_at(std::move(path));
            if (file.there && file.mtime >= since) files.push_back(std::move(file));
        }
    }
}
CodexStore::~CodexStore() = default;
std::uint64_t CodexStore::sum() { return quick(zone_, sum_of(files)); }

void CodexStore::rows(const std::function<void(std::string_view, const Row &)> &take) {
    if (!read) {
        read = std::make_unique<Rollouts>();
        const std::string cache = own_cache(), path = cache.empty() ? "" : under(cache, "codex-" + sha1(home_).substr(0, 16));
        std::unordered_map<std::string, Rollout> kept;
        if (!path.empty() && !again && !files.empty())
            if (const auto bytes = kept_in(path, kind, zone_)) {
                std::vector<Rollout> had;
                if (unpacked(*bytes, had, read->names)) for (auto &r : had) { std::string name = r.file.path; kept.emplace(std::move(name), std::move(r)); }
                else read->names = {};
            }
        bool changed = kept.size() != files.size();
        std::vector<Rollout> broken;
        for (const Found &file : files) {
            Rollout r;
            if (const auto had = kept.find(file.path); had != kept.end()) r = std::move(had->second);
            changed = changed || r.file.size != file.size || r.file.mtime != file.mtime;
            if (read_rollout(r, file, read->names)) { whole = false; broken.push_back(std::move(r)); }
            else read->files.push_back(std::move(r));
        }
        if (changed && !path.empty() && !read->files.empty())
            if (auto done = keep_in(path, kind, zone_, packed(read->files, read->names)); !done) warn("codex", "could not write the index: " + done.error().text);
        std::ranges::move(broken, std::back_inserter(read->files));         // they count now and are read anew the next time
    }
    for (const Rollout &r : read->files) {
        std::vector<Use> uses = r.uses;
        for (const Day asked : r.waiting) uses.push_back({asked, r.model, {}, 1});
        for (const Use &u : uses) take(r.provider, {u.day, r.session, read->names[u.model], u.tokens, u.prompts});
    }
}

}
