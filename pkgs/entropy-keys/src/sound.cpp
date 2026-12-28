// Author: etonedemid
// The keys for louder, softer and silence. A sink that is a program (a speaker tuning, EasyEffects) is not where the loudness is:
// which one it feeds is a long search, and the script's. So is a server that we do not reach.
#include "keys.hpp"
#include "once.hpp"
#include "pass.hpp"
#include "pulse.hpp"
#include <entropy/lock.hpp>

using namespace entropy;

namespace keys {
namespace {

// Changes to one server, one after the other: who reads a volume and writes another must not be read in between.
std::string lock_file() { return lock_folder() + "/entropy-audio-" + std::to_string(::getuid()) + ".lock"; }
Deadline patience() { return Deadline(std::chrono::seconds(5)); }

bool physical(std::string_view sink) { return sink.starts_with("alsa_output.") || sink.starts_with("bluez_output."); }

struct Output {
    Sound server;
    Device sink;
};
// The default output, where it is a real one.
std::optional<Output> output() {
    auto server = Sound::open(patience());
    if (!server) return std::nullopt;
    auto sink = server->usual(Sound::Kind::output);
    if (!sink || !physical(sink->name)) return std::nullopt;
    return Output{std::move(*server), std::move(*sink)};
}

void show_volume(const Device &sink) {
    long percent = sink.percent();
    show({.icon = sink.muted || !percent ? "volume-muted" : "volume-high", .progress = std::to_string(percent), .audio_sink = sink.name});
}

int switch_sound(const Words &words) {
    auto lock = Lock::take(lock_file(), Deadline(std::chrono::seconds(1)));
    auto out = output();
    if (!out) {
        if (lock) lock->release();
        return become_script("audio-output-volume", words);
    }
    // Some keyboards send this key twice, or go on while it is held.
    const std::string file = lock_folder() + "/entropy-audio-output-volume-mute-toggle.last", text = text_of(file, 64);
    const long now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (long last = number<long>(trim(first_line(text))).value_or(0); now - last < 250) return 0;
    if (auto kept = write_file(file, std::to_string(now) + "\n"); !kept) note(kept.error().text);
    out->sink.muted = !out->sink.muted;
    if (auto done = out->server.mute(Sound::Kind::output, out->sink.name, out->sink.muted); !done) { note(done.error().text); return 1; }
    if (lock) lock->release();
    show_volume(out->sink);
    return 0;
}

}

int output_sink(Words words) {
    if (!words.empty() && physical(words.front())) { print_line(words.front()); return 0; }
    auto out = words.empty() || words.front().empty() ? output() : std::nullopt;
    if (!out) return become_script("audio-output-sink", words);
    print_line(out->sink.name);
    return 0;
}

int output_volume(Words words) {
    const std::string wish = words.empty() ? "" : words.front();
    if (wish.empty()) { print_line("Usage: entropy-audio-output-volume <raise|lower|mute-toggle|+N|-N>"); return 1; }
    if (wish == "mute-toggle") return switch_sound(words);
    const std::string step = wish == "raise" ? "+5" : wish == "lower" ? "-5" : wish;
    const std::string_view digits = std::string_view(step).substr(1);
    if ((step.front() != '+' && step.front() != '-') || !all_digits(digits) || digits.size() > 4 || (digits.size() > 1 && digits.front() == '0')) return become_script("audio-output-volume", words);
    // A held key comes again before we are done: that one is dropped, so nothing goes on after the key is up.
    auto lock = only_one(lock_file());
    if (!lock) return 0;
    auto out = output();
    if (!out) { lock->reset(); return become_script("audio-output-volume", words); }
    // Louder ends at 100, also for one that a mixer has set above that. Softer comes down from there step by step.
    const long by = number<long>(digits).value_or(0), now = out->sink.percent(), percent = step.front() == '+' ? std::min(now + by, 100L) : std::max(now - by, 0L);
    out->sink.volumes = volumes_for(percent, out->sink.volumes);
    if (auto done = out->server.set_volume(out->sink.name, out->sink.volumes, true); !done) { note(done.error().text); return 1; }
    show({.icon = percent ? "volume-high" : "volume-muted", .progress = std::to_string(percent), .audio_sink = out->sink.name}, &*lock);
    return 0;
}

int input_mute(Words words) {
    auto lock = Lock::take(lock_file(), Deadline(std::chrono::seconds(1)));
    auto script = [&] {
        if (lock) lock->release();
        return become_script("audio-input-mute", words);
    };
    auto server = Sound::open(patience());
    if (!server) return script();
    auto source = server->usual(Sound::Kind::input);
    // Without a microphone the server offers what the speakers play.
    if (!source || source->name.ends_with(".monitor")) return script();
    bool muted = !source->muted;
    if (auto done = server->mute(Sound::Kind::input, source->name, muted); !done) { note(done.error().text); return 1; }
    if (lock) lock->release();
    (void)microphone_light(std::vector<std::string>{muted ? "on" : "off"});
    show({.icon = muted ? "microphone-muted" : "microphone", .message = phrase(muted ? "audio.micMuted" : "audio.micOn")});
    return 0;
}

}
