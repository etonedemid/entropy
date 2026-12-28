// Author: etonedemid
// The one that does the work, for as long as there is some: it starts the look, root's part and what follows, or finds them running,
// reads how far they are and writes the window's file.
#pragma once
#include "places.hpp"

namespace updater {

class Service {
    enum class Job { none, looking, asking, root, person };
    Places at;
    Shown shown;
    Job job = Job::none;
    std::optional<Child> child;             // the look, or the dialog. The rest goes on without us
    std::optional<Deadline> until;          // by then a report has to be there
    std::string written, before_person, stops;      // STOPS: root's run that a stop was meant for, "" while there is none yet
    bool by_itself = false, stop_wanted = false, stop_sent = false;
    int passwords = 0;

    void set_job(Job next, std::optional<seconds> time = std::nullopt);
    void write();
    void known_packages();                  // without those that came in meanwhile
    void read_log(const std::string &path);
    void resume();
    void take_up();                         // an update that nobody shows yet
    void take_order();
    void follow_order(std::string_view order);

    void begin_look(bool alone);
    void begin();
    void begin_rest(const std::string &only, bool again);
    void stop();
    void close(std::string state, std::optional<Wrong> why = std::nullopt);
    void close_done(const std::optional<Part> &root, const std::optional<Part> &person, bool lost = false);

    void look_on();
    void ask_on();
    void root_on();
    void person_on();
public:
    int serve();
};

}
