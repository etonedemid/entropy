// Author: etonedemid
// What a desktop entry says about starting its terminal.
#pragma once
#include <optional>
#include <string>
#include <string_view>

namespace keys {

struct Terminal {
    std::string program, try_program, folder, name, command;     // Exec, TryExec, and the options for a folder, an app id and a command
};
// Nothing for an entry with more to it than this: xdg-terminal-exec knows all of the specification.
std::optional<Terminal> terminal_in(std::string_view entry);

// The fields session and tty_nr of /proc/PID/stat, behind the name, which may hold anything.
struct Leads {
    long session = 0, terminal = 0;
};
Leads leads(std::string_view stat);

}
