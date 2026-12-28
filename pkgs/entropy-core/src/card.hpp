// Author: etonedemid
// The graphics card: who is on it and how to get it back. The warden and `entropy gpu` share this.
//
// Environment, for tests: ENTROPY_FAKE_GPU=FILE serves FILE instead of the card and only edits that file when
// freeing (ENTROPY_REAL_ACTIONS=1 runs the real service and API calls anyway), ENTROPY_PROC replaces /proc,
// ENTROPY_NVML replaces the NVML library.
#pragma once
#include "sys.hpp"
#include <stdexcept>

// The person's own services, one "KEY = NAME" a line in ~/.config/entropy/models.conf. `qwen`: a unit that serves the model and may be stopped and
// started. `guard`: a unit that already stops it for games. `background`: units whose name begins so make room while a game runs.
struct Mine {
    string server, guard;
    vector<string> background;
};
const Mine &mine();
inline constexpr long MODEL_LOADED_MIB = 1024;      // below this a model server holds its context only, no model

extern const std::set<string> DESKTOP;

// What a call on the system or a server answered, when it was not what was wanted.
struct Failed : std::runtime_error {
    using std::runtime_error::runtime_error;
};
// A file of our own that could not be used, told the way the command has always told it.
struct OsError : Failed {
    int err;
    OsError(int error, const string &path);
};
// A name that is not on the card.
struct Unknown : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Ran {
    int code;
    string text;        // stdout then stderr, without the space around it
};
Ran command(const vector<string> &args, double seconds = 30);
Ran systemctl(vector<string> args);
void launch(const vector<string> &args, bool heard = false);        // without waiting for it; HEARD: what it says goes where ours does
void send_off(const vector<string> &args, bool heard = false);      // the same. With no memory left it may not even begin, and that is only said
void reap();            // collect programs that were not waited for

bool dev_run(const vector<string> &args, const std::map<string, string> &env);
bool wine_part(const string &stem);
bool app_label(const string &label);
std::optional<string> steam_name(const string &appid);

// The first NVIDIA card through NVML. sample() reports no card while there is none that answers.
class Card {
public:
    Card() = default;
    Card(const Card &) = delete;
    Card &operator=(const Card &) = delete;
    ~Card() { close(); }
    void close();
    bool read(Json &state, vector<std::pair<int, long>> &processes);
private:
    void open();
    template <class... A> int call(const char *name, A... with);
    void *lib = nullptr, *dev = nullptr;        // the library stays loaded: NVML does not like to be unloaded and loaded again
    bool running = false;
    double retry_at = 0;
    vector<std::pair<int, long>> list;          // who is on the card, asked again when the memory in use has changed
    unsigned long long list_used = 0;
    double list_at = -1e18;
};

bool warden_runs();

Json holders(const vector<std::pair<int, long>> &processes);
Json no_game();

const char *fake_path();
bool real_actions();
Json shaped(const Json &data);
Json sample(Card &card);                                        // gpu.json without game, parked and updated
Json parked_ids(const Json &state);
Json current(Card &card);                                       // as gpu.json, taken now
Json free_holders(Card &card, const vector<string> &ids, const char *by, bool wait);
Json restore_holders(Card &card, const vector<string> &ids, bool game_running);
void unpark_game();
