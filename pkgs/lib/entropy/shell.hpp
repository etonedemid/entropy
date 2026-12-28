// Author: etonedemid
// Calls into the running shell, over its own socket: fields between unit separators, a record separator at the end. It
// answers "OK", a unit separator and what the call returned, or "SKIP" when it has no such call. Then, and where there is no
// socket, entropy-shell is asked, which knows the other ways to it.
#pragma once
#include "md5.hpp"
#include "run.hpp"
#include "socket.hpp"

namespace entropy {

class Shell {
    std::string socket;
    bool nobody = false;    // it was not there a moment ago: what else is asked of it in this run is not worth the wait

    static std::string joined(const std::vector<std::string> &call) {
        std::string out;
        for (const auto &word : call) {
            if (word.find_first_of("\x1e\x1f") != std::string::npos) return {};
            if (!out.empty()) out += '\x1f';
            out += word;
        }
        return out += '\x1e';
    }
public:
    Shell() {
        std::string root = environment("ENTROPY_PATH"), runtime = environment("XDG_RUNTIME_DIR"), display = environment("WAYLAND_DISPLAY");
        if (runtime.empty()) runtime = "/run/user/" + std::to_string(::getuid());
        if (!root.empty() && !display.empty()) socket = runtime + "/entropy-shell-" + md5(root + "/shell\n" + display).substr(0, 16) + ".sock";
    }
    // What the call returned, or why there was none.
    Result<std::string> call(const std::vector<std::string> &words, std::chrono::milliseconds time = std::chrono::milliseconds(2000)) {
        if (nobody) return fail("the shell does not run");
        std::string request = joined(words);
        Deadline deadline(time);
        if (auto fd = connect_unix(socket, deadline); fd && !request.empty()) {
            // A call that went out and got no answer may have run: it is not made twice.
            if (auto said = say(*fd, request, deadline); !said) return std::unexpected(std::move(said.error()));
            auto heard = listen_to(*fd, deadline, '\x1e', usual_limit);
            if (!heard) return heard;
            if (heard->starts_with("OK\x1f") && heard->ends_with('\x1e')) return heard->substr(3, heard->size() - 4);
            if (!heard->starts_with("SKIP")) return fail("the shell broke off");
        }
        std::vector<std::string> all{"entropy-shell"};
        all.insert(all.end(), words.begin(), words.end());
        auto answer = run({.words = std::move(all), .time = time + std::chrono::milliseconds(500), .answer = true});
        if (!answer) return std::unexpected(std::move(answer.error()));
        if (answer->code) {
            // It may only not know this one call: an update leaves the older shell running.
            nobody = !fd_there() && words != ping && !call(ping, time);
            return fail("the shell does not answer");
        }
        while (answer->text.ends_with('\n')) answer->text.pop_back();
        return std::move(answer->text);
    }
    // Sends and does not wait; keep what is returned until the answer matters no more.
    Fd send(const std::vector<std::string> &words) const {
        Deadline deadline(std::chrono::milliseconds(200));
        auto fd = connect_unix(socket, deadline);
        std::string request = joined(words);
        if (!fd || request.empty() || !say(*fd, request, deadline)) return {};
        return std::move(*fd);
    }
private:
    inline static const std::vector<std::string> ping{"shell", "ping"};
    [[nodiscard]] bool fd_there() const { return connect_unix(socket, Deadline(std::chrono::milliseconds(50))).has_value(); }
};

}
