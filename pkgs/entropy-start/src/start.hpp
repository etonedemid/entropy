// Author: etonedemid
// Beginning and leaving the session, and starting programs (docs/start.md). main.cpp says which name runs which of these.
#pragma once
#include <chrono>
#include <entropy/owned.hpp>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace start {

using Words = std::span<const std::string>;
using List = std::vector<std::string>;
using ms = std::chrono::milliseconds;

// The file by whose name we were called, or a way to call us again when it was by a word.
const List &ourselves();

// -- watch.cpp: the shell and what starts it again
int launch_shell(Words);
// -- again.cpp
int restart_shell(Words);
// -- login.cpp
int login(Words);

// -- session.cpp: between uwsm and the compositor
int compositor(Words);
int wait_environment(Words);

// -- leave.cpp: turning off, restarting, logging out
int leave(Words);

// -- lock.cpp
int lock(Words);
int wake(Words);
int sleep_disabled(Words);
int session_locked(Words);

// -- focus.cpp: windows
int launch_or_focus(Words);
int launch_or_focus_tui(Words);
int focus_app(Words);
int close_windows(Words);
// Brings the window of PATTERN to the front: 0, or 1 when there is none.
int focus(const std::string &pattern);
// As `exec setsid`: the program goes on in a session of its own.
int become_apart(List words);

// -- browser.cpp
int browser(Words);
int hand_to_browser(Words);

// -- open.cpp
int editor(Words);
int presentation(Words);
int show_done(Words);
int restart_app(Words);

}
