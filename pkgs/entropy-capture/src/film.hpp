// Author: etonedemid
// What a recording leaves lying around while it runs, and the processes that belong to it. The files have the names that the first
// script gave them: either of the two can stop what the other began.
#pragma once
#include "places.hpp"
#include <entropy/lock.hpp>
#include <entropy/socket.hpp>

namespace capture {

// -- processes that record
bool is_recorder(pid_t process);
// All of this user, or those of WANTED that are one.
std::vector<pid_t> recorders(std::span<const pid_t> wanted = {});
// True when it had it. The process that the number names now gets it, never one that took the number later.
bool signal_recorder(pid_t process, int signal);
// Does it know what to do with it? One that it does not know would end it, and its film with it.
bool hears(pid_t process, int signal);
// A handle to wait for its end. Empty when it is gone already.
entropy::Fd handle_of(pid_t process);
// True when all of them end before the DEADLINE.
bool all_ended(const std::vector<entropy::Fd> &handles, const entropy::Deadline &deadline);

// -- files
struct Films {
    std::string folder;                 // of this session, private
    std::string name, region, recorder, modules, starting, cancel, lock, state, state_lock, camera, log;
    static entropy::Result<Films> here();
};

// Our own notes about the recording that runs.
struct State {
    pid_t keeper = 0;
    std::string unit;                   // systemd's name for it, or "" without systemd
    bool paused = false;
};
State read_state(const Films &films);
entropy::Result<> write_state(const Films &films, const State &state);
bool held(const std::string &lock);
// Is anybody keeping it? He holds a lock for as long as he lives.
inline bool kept(const Films &films) { return held(films.state_lock); }

// Whoever takes a recording's files away has it, and nobody else will finish it. UNIT "": whichever there is. The film, or nothing.
std::optional<std::string> claim(const Films &films, const std::string &unit, const entropy::Deadline &deadline);
// The one who is starting a recording now, and the wish that he had not.
std::optional<pid_t> starter(const Films &films);
// Another film, which somebody only waits to see finished, has nothing to do with that wish.
inline bool unwanted(const Films &films, pid_t by) { return entropy::exists(films.cancel) && starter(films) == by; }

// The sign in the bar looks again.
void refresh_sign();

// -- the finished film
// Cuts the first moment off, makes the sound even, puts the index in front, and says that it is there. The film stays as it was
// recorded when anything goes wrong with that. One at a time: the caller has the lock for it.
void finish(const Films &films, const std::string &file);
void say_killed();
// An MP4 whose recorder never came to its end: pieces ("moof"), or a last one that is cut off. ffmpeg does not see every picture in the
// first of them, so the film we would write is less than the one that is there.
bool in_pieces(const std::string &file);
std::string size_text(std::uint64_t bytes);
std::string length_text(double seconds);

}
