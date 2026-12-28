// Author: etonedemid
// Sound devices, for the sound panel and the key that goes from one output to the next.
#include "audio_read.hpp"
#include "panels.hpp"

using namespace entropy;

namespace panels {
namespace {

constexpr std::chrono::milliseconds patience{2000};

// pactl translates its headers: everything is read in the C locale.
std::string listing(List words, std::chrono::milliseconds time = patience) {
    auto answer = ask(std::move(words), time, {}, {"LC_ALL=C"});
    return answer ? std::move(answer->text) : std::string();
}
std::string fronted_sink() { return said({"entropy-audio-tuning", "fronted-sink"}); }

void default_output(const std::string &node, const std::string &sink) {
    (void)quiet({"wpctl", "set-default", node}, patience);
    (void)quiet({"pactl", "set-default-sink", sink}, patience);
    // Only what programs play moves. A filter's output carries no program's name, and moving it would rewire the processing itself.
    for (const auto &input : program_streams(listing({"pactl", "list", "sink-inputs"}))) (void)quiet({"pactl", "move-sink-input", input, sink}, patience);
}

}

int sink_availability(Words words) {
    const bool sources = !words.empty() && words.front() == "sources";
    const std::string all = listing({"pactl", "list", sources ? "sources" : "sinks"}, std::chrono::seconds(5));
    // The tuning is a sink of this name. Without one there is nothing for its script to find.
    const std::string fronted = !sources && all.contains("entropy_speaker_tuning") ? fronted_sink() : std::string();
    print(availability(all, sources ? "Source #" : "Sink #", fronted));
    return 0;
}

int output_default(Words words) {
    if (words.size() < 2 || words[0].empty() || words[1].empty()) { note("Usage: entropy-audio-output-set-default <node-id> <sink-name>"); return 1; }
    default_output(words[0], words[1]);
    return 0;
}

int input_default(Words words) {
    if (words.size() < 2 || words[0].empty() || words[1].empty()) { note("Usage: entropy-audio-input-set-default <node-id> <source-name>"); return 1; }
    (void)quiet({"wpctl", "set-default", words[0]}, patience);
    (void)quiet({"pactl", "set-default-source", words[1]}, patience);
    // A filter's own capture is the processing, not a program: moving it would feed the filter from its own output.
    for (const auto &output : capture_streams(listing({"pactl", "list", "source-outputs"}))) (void)quiet({"pactl", "move-source-output", output, words[1]}, patience);
    return 0;
}

int output_switch(Words) {
    const std::string listed = listing({"pactl", "-f", "json", "list", "sinks"});
    const std::string fronted = listed.contains("entropy_speaker_tuning") ? fronted_sink() : std::string();
    const std::string current = said({"pactl", "get-default-sink"}, patience);
    const Sink next = next_sink(listed, current, fronted);
    if (next.name.empty()) {
        (void)pass({"entropy-osd", "-m", phrase("audio.noDevices")});
        return 1;
    }
    // A tuning sink stays at 100%: the loudness lives on the sink beneath it, which entropy-audio-output-sink names.
    const std::string effective = said({"entropy-audio-output-sink", next.name});
    const std::string level = listing({"pactl", "get-sink-volume", effective});
    std::string volume = next.volume;
    const std::string_view head = first_line(level);
    if (const std::size_t sign = head.find('%'); sign != head.npos) {
        std::size_t from = sign;
        while (from > 0 && is_digit(head[from - 1])) --from;
        if (from < sign) volume = head.substr(from, sign - from);
    }
    std::string muted = listing({"pactl", "get-sink-mute", effective});
    while (muted.ends_with('\n')) muted.pop_back();
    const long percent = number<long>(volume).value_or(0);
    const char *icon = muted.ends_with("yes") || percent == 0 ? "muted" : percent <= 33 ? "low" : percent <= 66 ? "medium" : "high";
    if (next.name != current) default_output(next.node, next.name);
    return pass({"entropy-osd", "-i", std::string("volume-") + icon, "-m", next.description});
}

}
