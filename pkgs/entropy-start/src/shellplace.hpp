// Author: etonedemid
// Which shell runs, and how others find it. The plain shell, the one without our look, searches its plugins
// in $ENTROPY_PATH/shell, where the restyled ones lie: those do not fit its other files, and the panels stay shut. So it gets an
// ENTROPY_PATH of its own, a folder of links in which only "shell" leads elsewhere.
#pragma once
#include "places.hpp"
#include <entropy/lock.hpp>
#include <entropy/md5.hpp>
#include <entropy/socket.hpp>

namespace start {

inline constexpr std::string_view plain_shell = "/var/lib/entropy/stock/shell";
inline std::string plain_root() { return session_folder() + "/entropy-plain"; }

// ENTROPY_PATH, and in what the plain shell has started, the one that its folder of links was made from.
inline std::string usual_root() {
    const std::string root = desktop_folder();
    if (root != plain_root()) return root;
    const std::string bin = entropy::link_text(root + "/bin");
    return bin.ends_with("/bin") ? bin.substr(0, bin.size() - 4) : "/usr/share/entropy/desktop";
}

// Held by entropy-restart-shell. Two shells that start in the same hundredth of a second do not see each other, and both stay.
inline std::string restart_lock() { return session_folder() + "/entropy-restart-shell.lock"; }
inline bool somebody_restarts() { return !entropy::Lock::take(restart_lock(), entropy::Deadline(std::chrono::milliseconds(0))) && entropy::is_file(restart_lock()); }

inline std::string shell_socket(const std::string &root) {
    return session_folder() + "/entropy-shell-" + entropy::md5(root + "/shell\n" + entropy::environment("WAYLAND_DISPLAY")).substr(0, 16) + ".sock";
}

// The folder of links, new each time: ROOT may have changed since.
inline entropy::Result<std::string> make_plain_root(const std::string &root) {
    const std::string folder = plain_root();
    if (auto gone = entropy::remove_tree(folder); !gone) return std::unexpected(std::move(gone.error()));
    if (auto made = entropy::make_folders(folder); !made) return std::unexpected(std::move(made.error()));
    for (const auto &entry : entropy::entries(root))
        if (entry.name != "shell")
            if (auto linked = entropy::point(folder + "/" + entry.name, root + "/" + entry.name); !linked) return std::unexpected(std::move(linked.error()));
    if (auto linked = entropy::point(folder + "/shell", std::string(plain_shell)); !linked) return std::unexpected(std::move(linked.error()));
    return folder;
}

// Who asks for the shell by the usual path finds the plain one all the same; and the other way round, what the plain one has started
// finds the restyled one later. One of the two is a link at any time, never both.
inline void unlink_link(const std::string &path) { if (entropy::is_link(path)) ::unlink(path.c_str()); }
inline void lead_to_plain(const std::string &root) {
    unlink_link(shell_socket(plain_root()));
    (void)entropy::point(shell_socket(root), shell_socket(plain_root()));
}
inline void lead_back(const std::string &root) {
    unlink_link(shell_socket(root));
    if (entropy::is_folder(plain_root())) (void)entropy::point(shell_socket(plain_root()), shell_socket(root));
}

// What the shell that has this socket says to WORDS; nothing when it does not answer in time. No other way to it is tried.
inline std::optional<std::string> ask_shell(const std::string &socket, const std::vector<std::string> &words, std::chrono::milliseconds time = std::chrono::milliseconds(500)) {
    std::string request;
    for (const auto &word : words) (request += request.empty() ? "" : "\x1f") += word;
    const entropy::Deadline deadline(time);
    auto line = entropy::connect_unix(socket, deadline);
    if (!line || !entropy::say(*line, request += '\x1e', deadline)) return std::nullopt;
    auto said = entropy::listen_to(*line, deadline, '\x1e');
    if (!said || !said->starts_with("OK\x1f") || !said->ends_with('\x1e')) return std::nullopt;
    return said->substr(3, said->size() - 4);
}

}
