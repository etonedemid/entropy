// Author: etonedemid
// What the helpers share: their names, where things are kept, the switch to the scripts that can stand in for them, and work that is done by a
// short-lived copy of this program, so that nothing in the service ever waits for an answer.
#pragma once
#include "loop.hpp"
#include <entropy/run.hpp>
#include <array>
#include <span>

namespace entropy::session {

struct Name {
    std::string_view word;      // of ours, and of the switch
    std::string_view script;    // the script it stands for
};
inline constexpr std::array<Name, 9> names{{
    {"screens", "entropy-hyprland-monitor-watch"},
    {"clamshell", "entropy-hyprland-monitor-clamshell"},
    {"modeless", "entropy-hyprland-monitor-modeless"},
    {"lid", "entropy-system-lid-inhibit"},
    {"drives", "entropy-drive-automount"},
    {"crashes", "entropy-crash-watch"},
    {"sleep", "entropy-system-sleep-monitor"},
    {"saver", "screensaver.py"},
    {"input", "indicator.py"},
}};
inline constexpr std::string_view scripts = "/usr/lib/entropy/session/";

std::string home();
std::string runtime();              // $XDG_RUNTIME_DIR
std::string state_folder();         // $XDG_RUNTIME_DIR/entropy/session, made when it is not there
std::string state_home();           // ~/.local/state/entropy
bool old_wanted(std::string_view word);     // the switch: NAME in ~/.config/entropy/session/old or /etc/entropy/session/old
std::string old_switch(std::string_view word);
std::vector<std::string> old_command(const Name &name);
void log(const std::string &text);          // to the journal, where standard error goes
int seconds_from(const char *variable, int usual, int least);

// WORK in a copy of this program; the words after `do`.
Command chore(std::vector<std::string> words, ms time);

// A program the loop waits for, by what it prints: the end of that is the end of it.
class Job {
    std::optional<Child> child;
    std::string said;
    Source out, late;
    std::function<void(int, std::string)> then;
    void over(bool too_late);
public:
    // THEN gets the code and what was printed; -1 when it could not be started or was over its time. TIME 0: as long as it takes.
    void start(Loop &loop, Place &place, Command command, std::function<void(int, std::string)> then);
    [[nodiscard]] bool busy() const { return child.has_value(); }
    void stop() { out.reset(); late.reset(); child.reset(); }
};

// What the service lends its helpers.
class Service;

class Helper : public Place {
public:
    Helper(Service &in, const Name &name, char mark) : service(in), called(name), letter(mark) {}
    virtual Result<> start() = 0;
    [[nodiscard]] const Name &name() const { return called; }
    [[nodiscard]] char mark() const { return letter; }
    // The two that the shell reads: what it is to be told first, and what it says.
    [[nodiscard]] virtual std::string now() { return {}; }
    virtual void heard(const std::string &) {}
    virtual void readers(std::size_t) {}
    // Hyprland goes on under another name, and notes from before it still count.
    virtual void renamed() {}
protected:
    Service &service;
private:
    Name called;
    char letter;
    void enter() noexcept final;
    void leave() noexcept final;
    void broke(const char *why) noexcept final;
};

class Service {
public:
    Loop loop;
    Bus system, session;
    bool alone = false;         // one helper in front, for whoever started it, instead of the service
    bool unheard = false;       // who read what we say has gone, and we are about to
    std::function<void(Helper &, const std::string &)> tell;       // a line for those who read this helper

    // The bus, opened when the first asks for it.
    Result<> need(bool system_bus);
    virtual void enter(const Helper &) noexcept = 0;
    virtual void leave() noexcept = 0;
    virtual void hyprland_ended() = 0;
    virtual void broke(Helper &, const std::string &why) noexcept = 0;
    virtual void keep(const std::string &name, const Fd *fd) = 0;      // a descriptor that systemd holds over a restart; none: let go of it
    virtual Fd kept(const std::string &name) = 0;
    Service() = default;
    Service(const Service &) = delete;
    Service &operator=(const Service &) = delete;
    virtual ~Service() = default;
};

std::unique_ptr<Helper> screens(Service &);
std::unique_ptr<Helper> drives(Service &);
std::unique_ptr<Helper> crashes(Service &);
std::unique_ptr<Helper> saver(Service &);
std::unique_ptr<Helper> input(Service &);

// The work of a moment, each with its exit code.
int do_clamshell();
int do_modeless();
int do_shell();
int do_lid();
int do_screens(std::span<const std::string> words);
int do_drives(std::span<const std::string> words);
int do_crash(std::span<const std::string> words);
int sleep_monitor();
int sleep_by_script();
int serve();
int in_front(std::string_view word);

}
