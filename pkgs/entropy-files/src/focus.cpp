// Author: etonedemid
// The window a process runs in, for the agents' panel. It belongs to the process or to one of its parents; under tmux, to the terminal
// attached to its session. Ends with 3 when the process is gone, 4 when no window shows it, 5 when Hyprland does not answer.
#include "desk.hpp"
#include "g.hpp"
#include <algorithm>
#include <entropy/hypr.hpp>
#include <entropy/run.hpp>

using namespace entropy;
using std::chrono::milliseconds;

namespace desk {

namespace {

constexpr milliseconds patience(5000);

std::vector<long> lineage(long process) {
    std::vector<long> chain;
    while (process > 1 && chain.size() < 4096 && !std::ranges::contains(chain, process)) {
        const std::string text = text_of("/proc/" + std::to_string(process) + "/stat", 4096);
        // "PID (any name, also one with a bracket) STATE PARENT ..."
        const std::size_t close = text.rfind(')');
        const std::string rest = close == std::string::npos ? std::string() : text.substr(close + 1);
        const auto fields = words(rest);
        const auto parent = fields.size() > 1 ? number<long>(fields[1]) : std::nullopt;
        if (!parent) break;
        chain.push_back(process);
        process = *parent;
    }
    return chain;
}

std::string small(const std::string &text) { return said(own(g_utf8_strdown(shown(text).c_str(), -1))); }

// The nearest parent's window. One process can own several, so a title that names the project wins, then the one focused last.
const Json *window_of(const std::vector<long> &chain, const Json &windows, const std::string &project) {
    const std::string wanted = small(project);
    for (const long process : chain) {
        const Json *best = nullptr;
        std::pair<bool, double> rank;
        for (const Json &window : windows.items) {
            if (!window["pid"].is_number() || window["pid"].integer() != process) continue;
            const std::pair<bool, double> now(wanted.empty() || !small(window["title"].str()).contains(wanted), window["focusHistoryID"].num());
            if (!best || now < rank) best = &window, rank = now;
        }
        if (best) return best;
    }
    return nullptr;
}

std::string tmux(std::vector<std::string> words) {
    words.insert(words.begin(), "tmux");
    auto answer = run({.words = std::move(words), .time = patience, .answer = true});
    return answer ? std::move(answer->text) : std::string();
}

// Brings the session's pane forward; the lineage of its terminal.
std::vector<long> behind_tmux(const std::vector<long> &chain) {
    const std::string panes = tmux({"list-panes", "-a", "-F", "#{pane_pid} #{session_id} #{window_id} #{pane_id}"});
    for (const auto line : lines(panes)) {
        const auto fields = words(line);
        const auto process = fields.size() == 4 ? number<long>(fields[0]) : std::nullopt;
        if (!process || !std::ranges::contains(chain, *process)) continue;
        const std::string clients = tmux({"list-clients", "-t", std::string(fields[1]), "-F", "#{client_pid}"});
        const auto first = words(clients);
        const auto terminal = first.empty() ? std::nullopt : number<long>(first.front());
        if (!terminal) break;
        (void)tmux({"select-window", "-t", std::string(fields[2])});
        (void)tmux({"select-pane", "-t", std::string(fields[3])});
        return lineage(*terminal);
    }
    return {};
}

bool dispatch(const std::string &call) {
    const auto answer = hyprland_ask("/dispatch " + call, patience);
    return answer && trim(*answer) == "ok";
}

}

int focus(Words words) {
    const auto process = number<long>(words.front());
    if (!process) return tell(Error{"focus needs the number of a process"});
    const std::string project = words.size() > 1 ? words[1] : "";
    const auto chain = lineage(*process);
    if (chain.empty()) return 3;
    const auto answer = hyprland_ask("j/clients", patience);
    const auto windows = answer ? Json::parse(*answer) : std::nullopt;
    if (!windows || windows->type != Json::Array) return 5;
    const Json *window = window_of(chain, *windows, project);
    if (!window) window = window_of(behind_tmux(chain), *windows, project);
    const std::string address = window && (*window)["address"].is_string() ? (*window)["address"].text : "";
    const auto low = [](char c) { return is_digit(c) || (c >= 'a' && c <= 'f'); };
    if (!address.starts_with("0x") || address.size() < 3 || !std::ranges::all_of(std::string_view(address).substr(2), low)) return 4;
    // The second is for a Hyprland without Lua.
    return dispatch("hl.dsp.focus({ window = \"address:" + address + "\" })") || dispatch("focuswindow address:" + address) ? 0 : 5;
}

}
