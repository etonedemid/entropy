// Author: etonedemid
#include "film.hpp"
#include <cmath>
#include <format>

using namespace entropy;

namespace capture {

// -- processes
namespace {
std::string processes() { return or_else("ENTROPY_PROC_ROOT", "/proc"); }

// The kernel cuts a name to 15 letters, and a process may call itself anything: the name only sorts out most of them quickly.
bool named_so(pid_t process) {
    const std::string text = text_of(processes() + "/" + std::to_string(process) + "/comm", 256);
    const auto name = first_line(text);
    return name == "gpu-screen-reco" || name == "gpu-screen-recorder" || name == "wf-recorder";
}
bool ours(pid_t process) {
    const auto about = status(processes() + "/" + std::to_string(process));
    return about && about->st_uid == ::geteuid();
}
}

bool is_recorder(pid_t process) {
    std::string program = link_text(processes() + "/" + std::to_string(process) + "/exe");
    // An update took the file away while it runs.
    constexpr std::string_view gone = " (deleted)";
    if (program.ends_with(gone)) program.resize(program.size() - gone.size());
    const auto name = base_name(program);
    return name == "gpu-screen-recorder" || name == "wf-recorder";
}

std::vector<pid_t> recorders(std::span<const pid_t> wanted) {
    std::vector<pid_t> all(wanted.begin(), wanted.end()), out;
    if (wanted.empty())
        for (const auto &entry : entries(processes(), 1U << 22U))
            if (const auto process = number<pid_t>(entry.name)) all.push_back(*process);
    std::ranges::copy_if(all, std::back_inserter(out), [](pid_t p) { return named_so(p) && ours(p) && is_recorder(p); });
    return out;
}

Fd handle_of(pid_t process) { return Fd(static_cast<int>(::syscall(SYS_pidfd_open, process, 0U))); }

bool signal_recorder(pid_t process, int signal) {
    const Fd handle = handle_of(process);
    // Looked at again with the handle in hand: from here on the number cannot become another process'.
    return handle && is_recorder(process) && !::pidfd_send_signal(handle.get(), signal, nullptr, 0);
}

bool hears(pid_t process, int signal) {
    const std::string text = text_of(processes() + "/" + std::to_string(process) + "/status", 1U << 14U);
    for (const auto line : lines(text))
        if (line.starts_with("SigCgt:")) return number<std::uint64_t>(trim(line.substr(7)), 16).value_or(0) >> static_cast<unsigned>(signal - 1) & 1U;
    return false;
}

bool all_ended(const std::vector<Fd> &handles, const Deadline &deadline) {
    return std::ranges::all_of(handles, [&](const Fd &one) { return !one || ready(one, POLLIN, deadline); });
}

// -- files
Result<Films> Films::here() {
    Films f;
    const std::string session = environment("XDG_RUNTIME_DIR");
    f.folder = session.empty() ? or_else("XDG_STATE_HOME", home() + "/.local/state") + "/entropy" : session;
    if (auto done = make_folders(f.folder); !done) return std::unexpected(std::move(done.error()));
    // What lies here is read back and used as a path: nobody else may put it there.
    if (session.empty() && ::chmod(f.folder.c_str(), 0700)) return failed(errno, "cannot close to others", f.folder);
    const std::string front = f.folder + "/entropy-screenrecord";
    f.name = front + "-filename", f.region = front + "-region", f.recorder = front + "-pid", f.modules = front + "-pa-modules", f.starting = front + "-starting", f.cancel = front + "-cancel";
    f.lock = front + ".lock", f.log = front + ".log", f.state = f.folder + "/entropy-recording", f.state_lock = f.state + ".lock", f.camera = f.state + "-camera";
    return f;
}

State read_state(const Films &films) {
    State out;
    const std::string text = text_of(films.state, 4096);
    for (const auto line : lines(text)) {
        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) continue;
        const auto name = line.substr(0, equals), value = line.substr(equals + 1);
        if (name == "keeper") out.keeper = number<pid_t>(value).value_or(0);
        else if (name == "unit") out.unit = value;
        else if (name == "paused") out.paused = value == "1";
    }
    return out;
}
Result<> write_state(const Films &films, const State &state) {
    return write_file(films.state, "keeper=" + std::to_string(state.keeper) + "\nunit=" + state.unit + "\npaused=" + (state.paused ? "1" : "0") + "\n");
}
bool held(const std::string &lock) {
    const Fd fd(open_raw(AT_FDCWD, lock, O_RDONLY | O_NOFOLLOW));
    return fd && ::flock(fd.get(), LOCK_SH | LOCK_NB) && errno == EWOULDBLOCK;
}

std::optional<std::string> claim(const Films &films, const std::string &unit, const Deadline &deadline) {
    auto lock = Lock::take(films.state_lock, deadline);
    if (!lock || (!unit.empty() && read_state(films).unit != unit)) return std::nullopt;
    std::string name = text_of(films.name, 4096);
    while (name.ends_with('\n')) name.pop_back();
    for (const auto *path : {&films.recorder, &films.state, &films.name}) ::unlink(path->c_str());
    return name.empty() ? std::nullopt : std::optional(std::move(name));
}

std::optional<pid_t> starter(const Films &films) {
    const std::string text = text_of(films.starting, 64);
    const auto process = number<pid_t>(trim(text));
    return process && *process > 0 && !::kill(*process, 0) ? process : std::nullopt;
}

void refresh_sign() {
    if (auto done = run({.words = {"entropy-shell", "-q", "entropy.indicators", "refresh"}}); !done) note(done.error().text);
}

// -- the finished film
std::string size_text(std::uint64_t bytes) {
    constexpr std::array<std::string_view, 4> keys{"recordingSizeB", "recordingSizeKB", "recordingSizeMB", "recordingSizeGB"};
    auto value = static_cast<double>(bytes);
    std::size_t unit = 0;
    while (value >= 1000 && unit + 1 < keys.size()) value /= 1000, ++unit;
    return word(keys.at(unit), {unit ? std::format("{:.1f}", value) : std::to_string(bytes)});
}
std::string length_text(double seconds) {
    if (!(seconds >= 0 && seconds < 1e9)) return {};
    const long all = std::lrint(seconds);
    if (all >= 3600) return word("recordingLengthHours", {std::to_string(all / 3600), std::format("{:02}", all % 3600 / 60), std::format("{:02}", all % 60)});
    return word("recordingLength", {std::to_string(all / 60), std::format("{:02}", all % 60)});
}

namespace {
constexpr auto quick = std::chrono::seconds(20);            // to look into a film
constexpr auto longest = std::chrono::hours(3);             // to write one again
constexpr std::string_view unfinished = "-processed.mp4";   // it lies beside the film until it is whole

std::string probe(const std::string &file, std::vector<std::string> what) {
    what.insert(what.begin(), {"ffprobe", "-v", "error"});
    what.insert(what.end(), {"-of", "csv=p=0", file});
    return said_by(std::move(what), quick).value_or(std::string());
}
double seconds_of(const std::string &file) {
    const std::string said = probe(file, {"-show_entries", "format=duration"});
    return number<double>(first_line(said)).value_or(-1);
}
// ffprobe looked and saw no pictures. No answer is no judgment, and a film without a length is still one.
bool no_film(const std::string &file) {
    const auto said = run({.words = {"ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "stream=codec_type", "-of", "csv=p=0", file}, .time = quick, .answer = true});
    return said && !said->text.contains("video");
}

}

bool in_pieces(const std::string &file) {
    const Fd fd(open_raw(AT_FDCWD, file, O_RDONLY | O_NONBLOCK));
    const auto about = status(file);
    if (!fd || !about || about->st_size < 0) return false;
    const auto size = static_cast<std::uint64_t>(about->st_size);
    std::uint64_t at = 0;
    for (int i = 0; i < 1000 && at < size; ++i) {
        std::array<char, 16> head{};
        const ssize_t n = ::pread(fd.get(), head.data(), head.size(), static_cast<off_t>(at));
        auto value = [&](std::size_t from, std::size_t bytes) {
            return std::ranges::fold_left(std::span(head).subspan(from, bytes), std::uint64_t(0), [](std::uint64_t all, char c) { return all << 8U | static_cast<unsigned char>(c); });
        };
        const std::string_view name = std::string_view(head.data(), head.size()).substr(4, 4);
        if (!i && (n < 8 || name != "ftyp")) return false;
        if (n < 8 || name == "moof") return true;
        std::uint64_t length = value(0, 4);
        if (!length) return false;                              // it goes to the end
        if (length == 1) length = n < 16 ? 0 : value(8, 8);     // too long for four bytes
        if (length < 8 || length > size - at) return true;
        at += length;
    }
    return false;
}

namespace {
void finalize(const std::string &file, double length) {
    std::vector<std::string> words{"ffmpeg", "-y", "-ss", "0.1", "-i", file};
    // Pictures that are only there to be thrown away: a copy cannot leave them out, it goes back to the last whole one.
    const bool again = probe(file, {"-select_streams", "v:0", "-read_intervals", "%+0.2", "-show_entries", "packet=flags"}).contains('D');
    if (again) words.insert(words.end(), {"-c:v", "libx264", "-preset", "veryfast", "-crf", "20"});
    else words.insert(words.end(), {"-c:v", "copy"});
    words.insert(words.end(), {"-movflags", "+faststart"});
    if (probe(file, {"-select_streams", "a", "-show_entries", "stream=codec_type"}).contains("audio"))
        // The first 0.4 s are silent, because PipeWire opens with a pop, and then comes in without a click. loudnorm gives out 192 kHz.
        words.insert(words.end(), {"-ar", "48000", "-af", "volume=enable='lt(t,0.4)':volume=0,afade=t=in:st=0.4:d=0.05,loudnorm=I=-14:TP=-1.5:LRA=11"});
    // Hidden until it is whole, and measured before it takes the place of the only film there is.
    const std::string beside = std::string(folder_of(file)) + "/." + std::string(base_name(file)) + std::string(unfinished);
    words.insert(words.end(), {beside, "-loglevel", "quiet"});
    const auto done = run({.words = std::move(words), .time = longest});
    const double now = done && !done->code ? seconds_of(beside) : -1;
    if (now >= 0 && now + 2 >= length && !::rename(beside.c_str(), file.c_str())) return;
    ::unlink(beside.c_str());
}

// Earlier previews, which the shell has loaded long ago, and what is left of a film whose finishing was ended in the middle.
void sweep(const Films &films, const std::string &folder) {
    for (const auto &entry : entries(folder))
        if (entry.name.starts_with(".screenrecording-") && entry.name.ends_with(unfinished)) ::unlink((folder + "/" + entry.name).c_str());
    for (const auto &entry : entries(films.folder)) {
        const std::string path = films.folder + "/" + entry.name;
        const auto about = entry.name.starts_with("entropy-screenrecord-preview-") ? status(path, false) : std::nullopt;
        if (about && ::time(nullptr) - about->st_mtim.tv_sec > 30) ::unlink(path.c_str());
    }
}
}

void finish(const Films &films, const std::string &file) {
    if (!is_file(file)) return;
    sweep(films, std::string(folder_of(file)));
    const double length = seconds_of(file);
    // A recorder that met an error, or was stopped before its first picture.
    if (length < 0 && no_film(file)) {
        notice({"-u", "critical", "-t", "10000", word("recordingError"), file});
        return;
    }
    const std::string preview = films.folder + "/entropy-screenrecord-preview-" + std::to_string(::getpid()) + ".png";
    {
        // Out of the raw film, while the other is made: that one takes its name, but not its descriptor.
        const Fd raw(open_raw(AT_FDCWD, file, O_RDONLY));
        auto small = start({.words = {"ffmpeg", "-y", "-ss", "00:00:00.2", "-i", "/proc/" + std::to_string(::getpid()) + "/fd/" + std::to_string(raw.get()), "-vframes", "1", "-vf", "scale='min(320,iw)':-2", preview, "-loglevel", "quiet"}});
        const Deadline deadline(quick);
        if (!in_pieces(file)) finalize(file, length);
        if (small) (void)small->wait(deadline);
    }
    const auto about = status(file);
    const double now = seconds_of(file);
    const std::string size = size_text(about ? static_cast<std::uint64_t>(about->st_size) : 0), lasted = length_text(now);
    std::vector<std::string> words{word("recordingSaved"), lasted.empty() ? size : word("recordingDetails", {lasted, size}), "-t", "10000"};
    if (const auto picture = status(preview); picture && picture->st_size > 0) words.insert(words.end(), {"--image", preview});
    words.insert(words.end(), {"--action", word("recordingOpen"), "xdg-open"});
    words.insert(words.end(), {"--with", file});
    notice(std::move(words));
}
void say_killed() { notice({"-u", "critical", "-t", "5000", word("recordingError"), word("recordingKilled")}); }

}
