// Author: etonedemid
// Hyprland's request socket, which hyprctl uses too: one request, one answer, and it closes.
#pragma once
#include "socket.hpp"

namespace entropy {

inline std::string hyprland_folder() {
    std::string runtime = environment("XDG_RUNTIME_DIR"), session = environment("HYPRLAND_INSTANCE_SIGNATURE");
    if (runtime.empty()) runtime = "/run/user/" + std::to_string(::getuid());
    return session.empty() || session.contains('/') ? std::string() : runtime + "/hypr/" + session;
}
// Sends REQUEST ("/reload", "j/getoption ...") and does not wait. The answer comes out of what is returned; while Hyprland
// has not read the request, closing it could lose it.
inline Result<Fd> hyprland_send(std::string_view request, std::chrono::milliseconds time = std::chrono::milliseconds(1000)) {
    std::string folder = hyprland_folder();
    if (folder.empty()) return fail("not inside a Hyprland session");
    Deadline deadline(time);
    auto fd = connect_unix(folder + "/.socket.sock", deadline);
    if (!fd) return fd;
    if (auto done = say(*fd, request, deadline); !done) return std::unexpected(std::move(done.error()));
    return fd;
}
inline Result<std::string> hyprland_ask(std::string_view request, std::chrono::milliseconds time = std::chrono::milliseconds(1000)) {
    auto fd = hyprland_send(request, time);
    if (!fd) return std::unexpected(std::move(fd.error()));
    return listen_to(*fd, Deadline(time));
}

}
