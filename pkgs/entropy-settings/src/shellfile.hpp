// Author: etonedemid
// shell.json: read, or changed in place under a lock and written whole. The shell reads it by itself.
#pragma once
#include "common.hpp"
#include "rewrite.hpp"
#include <entropy/lock.hpp>
#include <entropy/shell.hpp>
#include <functional>
#include <thread>

namespace settings {

inline std::string shell_config() { return home() + "/.config/entropy/shell.json"; }
inline std::string shell_defaults() { return entropy_path() + "/config/entropy/shell.json"; }
// A file with nothing but space in it is none, to the shell too.
inline std::string shell_source() {
    auto s = status(shell_config());
    if (!s || s->st_size == 0) return shell_defaults();
    if (S_ISREG(s->st_mode) && s->st_size < 100)
        if (auto text = read_file(shell_config(), 100); text && trim(std::string_view(*text)).empty()) return shell_defaults();
    return shell_config();
}
// What jq's // takes for nothing.
inline bool nothing(const Json &v) { return v.type == Json::Null || (v.type == Json::Bool && !v.flag); }
// As jq -r prints it.
inline std::string raw(const Json &v) { return v.is_string() ? v.text : json::pretty(v, "", "  ", false); }

inline Result<Json> shell_read(const std::string &path) {
    auto text = read_file(path, json::size_limit);
    if (!text) return std::unexpected(std::move(text.error()));
    auto value = json::read(*text);
    if (!value) return fail(path + " " + value.error().text);
    return value;
}

inline void refresh_shell() {
    // Named, not written into the call: g++ 16 warns of a free that never happens otherwise.
    static const std::vector<std::string> reload{"shell", "reloadConfig"}, rescan{"shell", "rescanPlugins"};
    Shell shell;
    if (!shell.call(reload)) (void)shell.call(rescan);
}

// The part of DOC called NAME, to write into. Made when it is not there; refused when it is something else.
inline Result<Json *> section(Json &doc, std::string_view name) {
    Json *part = doc.find(name);
    if (!part) return &doc.set(name, Json::object());
    if (part->type == Json::Null) *part = Json::object();
    if (!part->is_object()) return fail(shell_config() + ": \"" + std::string(name) + "\" is not a set of names and values; left as it is");
    return part;
}

// Changes wait for each other. Where the session's folder is not there or not ours, in /tmp, as without a session.
inline Result<Lock> shell_lock() {
    const std::string name = "/entropy-shell-config.lock", usual = runtime_dir() + name;
    auto lock = Lock::take(usual, Deadline(seconds(30)));
    return lock || exists(usual) ? std::move(lock) : Lock::take("/tmp" + name, Deadline(seconds(30)));
}

using Change = std::function<Result<>(Json &)>;
inline Result<> shell_change(const Change &change) {
    auto lock = shell_lock();
    if (!lock) return std::unexpected(std::move(lock.error()));
    const std::string config = shell_config();
    if (auto made = make_folders(std::string(folder_of(config))); !made) return made;
    // The shell writes the file too, and takes no lock: what it wrote meanwhile is read again.
    for (int attempt = 0;; ++attempt) {
        if (attempt == 10) return fail(config + " changes all the time; left as it is");
        if (attempt) std::this_thread::sleep_for(milliseconds(5));
        const std::string source = shell_source(), target = end_of(config);
        auto text = read_file(source, json::size_limit);
        if (!text) return std::unexpected(std::move(text.error()));
        auto doc = json::read(*text);
        if (!doc) return fail(source + " " + doc.error().text + "; left as it is");
        if (auto done = change(*doc); !done) return done;
        if (const Json *version = doc->find("version"); !version || version->num() != 1) doc->set("version", 1);     // the shell reads no other
        const std::string out = json::rewrite(*text, *doc);
        if (out.size() > json::size_limit) return fail(config + " would be larger than it may be");
        if (source == config && out == *text) break;
        const auto had = status(target);
        if (had && !S_ISREG(had->st_mode)) return fail(config + " is not a plain file");
        if (had && ::access(target.c_str(), W_OK)) return fail(config + " may not be written; left as it is");
        const Undisturbed moment;
        auto beside = Beside::of(target, 0600);
        if (!beside) return std::unexpected(std::move(beside.error()));
        if (had && ::fchmod(beside->file().get(), had->st_mode & 07777U)) return failed(errno, "cannot set the mode of", config);
        if (auto done = write_all(beside->file(), out, target); !done) return done;
        // Looked at last, so that nothing but the renaming lies between.
        if (shell_source() != source || read_file(source, json::size_limit).value_or(std::string()) != *text) continue;
        if (auto done = beside->keep(); !done) return done;
        break;
    }
    lock->release();        // a shell that hangs holds up nobody else
    refresh_shell();
    return {};
}
// For a command: 0, or the complaint and 1.
inline int shell_commit(const Change &change) {
    auto done = shell_change(change);
    return done ? 0 : fail_as(done.error().text);
}

// Hyprland blurs behind the bar or the dock only while their toggle is on; it is told when that changes. The shell asks for this
// too when it reads a new shell.json: one at a time, so that Hyprland reloads once and the last word is the file's.
inline bool sync_flag(const std::string &name, const std::function<std::optional<bool>()> &wants, std::vector<std::string> surroundings = {}) {
    const std::string dir = state_home() + "/entropy/toggles/hypr", flag = dir + "/" + name;
    const auto done = [&](bool wanted) { return wanted == is_file(flag); };
    if (const auto wanted = wants(); !wanted || done(*wanted)) return wanted.has_value();
    auto lock = shell_lock();
    const auto still = wants();
    if (!still || done(*still)) return still.has_value();
    const bool wanted = *still;
    if (wanted) {
        auto text = read_file(entropy_path() + "/default/hypr/toggles/" + name, small_file);
        if (!text || !make_folders(dir) || !save(flag, *text)) return false;
    } else if (::unlink(flag.c_str()) && errno != ENOENT) return false;
    if (lock) lock->release();
    return through({"entropy-restart-hyprctl"}, seconds(60), std::move(surroundings)) == 0;
}

}
