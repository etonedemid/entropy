// Author: etonedemid
// Taildrop: entropy-tailscale-send, and entropy-tailscale-receive, which a user service keeps running.
#include "shared.hpp"
#include "tool.hpp"
#include <sys/mman.h>
#include <thread>

namespace entropy::net {
namespace {

const std::string glyph = "\U000f048a";

struct Said {
    int code;
    std::string text;
};
// Output and errors together, as 2>&1 has them. A transfer may take hours.
Said everything(std::vector<std::string> words) {
    const Fd memory(::memfd_create("answer", MFD_CLOEXEC));
    if (!memory) return {127, {}};
    const auto pid = launch({.words = std::move(words), .both = &memory});
    if (!pid) return {127, pid.error().text};
    const int code = wait_for(*pid);
    std::string text(1U << 16U, '\0');
    const ssize_t n = ::pread(memory.get(), text.data(), text.size(), 0);
    text.resize(n > 0 ? static_cast<std::size_t>(n) : 0);
    while (text.ends_with('\n')) text.pop_back();
    return {code, text};
}

// As basename has it: "folder/" is "folder".
std::string last_name(std::string_view path) {
    while (path.size() > 1 && path.ends_with('/')) path.remove_suffix(1);
    return std::string(path == "/" ? path : base_name(path));
}

void failure(const std::string &name, const std::string &why) {
    notify({"-g", glyph, "-u", "critical", i18n({"tailscale.sendFailed", name}), why});
}

// The downloads directory may have the name already. link() never writes over one, so nothing lands on it in between.
std::optional<std::string> claim(const std::string &dir, const std::string &staged) {
    const std::string name(base_name(staged));
    const std::size_t dot = name.rfind('.');
    std::string base = dot == std::string::npos ? name : name.substr(0, dot);
    std::string extension = name.substr(base.size());
    if (base.empty()) base = name, extension.clear();
    for (int index = 0; index < 1000; ++index) {
        const std::string candidate = dir + "/" + (index ? base + "-" + std::to_string(index) + extension : name);
        if (!::link(staged.c_str(), candidate.c_str())) {
            ::unlink(staged.c_str());
            return candidate;
        }
        if (!exists(candidate) && !is_link(candidate)) return std::nullopt;     // the file stays staged for the next run
    }
    return std::nullopt;
}

void announce(const std::string &dir, const std::string &path) {
    const std::string name(base_name(path)), home = environment("HOME");
    const std::string shown = !home.empty() && dir.starts_with(home) ? "~" + dir.substr(home.size()) : dir;
    std::vector<std::string> words{i18n({"tailscale.received", name}), i18n({"tailscale.savedTo", shown}), "--app-name", "Taildrop", "-u", "critical", "-g", glyph};
    const std::string small = lower_all(name);
    for (std::string_view end : {".png", ".jpg", ".jpeg", ".gif", ".webp", ".avif", ".bmp", ".tif", ".tiff"})
        if (small.ends_with(end)) {
            words.insert(words.end(), {"--image", path});
            break;
        }
    words.insert(words.end(), {"--exec", "xdg-open", path});
    notify(std::move(words));
}

void deliver(const std::string &dir, const std::string &staging) {
    auto found = entries(staging, 100000);
    std::ranges::sort(found, {}, &Entry::name);
    for (const Entry &e : found)
        if (const auto target = claim(dir, staging + "/" + e.name)) announce(dir, *target);
}

}

int tailscale_send(const Words &args) {
    if (!args.empty() && (args.front() == "-h" || args.front() == "--help")) return line("Usage: entropy-tailscale-send <machine> [file...]"), 0;
    if (args.empty()) return complain("Usage: entropy-tailscale-send <machine> [file...]");
    const std::string machine = args.front(), name = machine.substr(0, machine.find('.'));
    if (program("tailscale").empty()) return failure(name, i18n({"tailscale.notInstalled"})), 1;
    std::vector<std::string> picked(args.begin() + 1, args.end());
    if (picked.empty()) {
        int code = 0;
        const std::string answer = said({"entropy-file-select", "--title", i18n({"tailscale.sendToTitle", name}), "--multiple"}, std::chrono::hours(12), &code);
        if (code > 1) return failure(name, i18n({"share.chooserClosed"})), 1;
        if (answer.empty()) return 0;
        picked = lines_of(answer);
    }
    const std::string count = std::to_string(picked.size());
    const std::string what = picked.size() == 1 ? last_name(picked.front()) : i18n({"--count", count, "tailscale.fileCount", count});
    std::vector<std::string> words{"tailscale", "file", "cp", "--update-interval=0", "--"};
    words.insert(words.end(), picked.begin(), picked.end());
    words.push_back(machine + ":");
    const Said sent = everything(std::move(words));
    if (sent.code) return failure(name, sent.text.empty() ? i18n({"tailscale.transferFailed"}) : sent.text), 1;
    notify({"-g", glyph, i18n({"tailscale.sent", name}), what});
    return 0;
}

int tailscale_receive(const Words &args) {
    const bool once = !args.empty() && args.front() == "--once";
    std::string dir = args.size() > (once ? 1U : 0U) ? args.at(once ? 1 : 0) : "";
    if (dir.empty()) dir = environment("XDG_DOWNLOAD_DIR");
    if (dir.empty()) dir = environment("HOME") + "/Downloads";
    // The script's mkdir took such a word for an option and ended there.
    if (dir.starts_with('-') && dir != "-") return complain("Usage: entropy-tailscale-receive [--once] [directory]");
    // Staged next door: a delivery can take hours, and whatever else appears meanwhile is somebody else's file.
    const std::string staging = dir + "/.entropy-taildrop";
    if (auto made = make_folders(staging); !made) return complain(made.error().text);
    deliver(dir, staging);
    for (;;) {
        const auto pid = launch({{"tailscale", "file", "get", "--wait", "--conflict=rename", staging}});
        if (!pid || wait_for(*pid) != 0) {
            if (once) return 1;
            std::this_thread::sleep_for(10s);
            continue;
        }
        deliver(dir, staging);
        if (once) return 0;
    }
}

}
