// Author: etonedemid
// Entropy's program for what is asked about the computer (docs/facts.md). It answers to its own words and to the names of the
// scripts it took over: each of those is a file that names this program as its interpreter, so the first word is then its path.
#include "facts.hpp"
#include <entropy/text.hpp>

using namespace entropy;

namespace facts {
namespace {

Reply hw_software_rendering(Words);

// A command's name without "entropy-" is ours.
struct Name {
    std::string_view word;
    Reply (*check)(Words);
};
constexpr auto names = std::to_array<Name>({
    {"hw-aarch64", hw_aarch64}, {"hw-aarch64-apple", hw_apple}, {"hw-aarch64-gb10", hw_gb10}, {"hw-aarch64-n1x", hw_n1x}, {"hw-aarch64-qualcomm", hw_qualcomm},
    {"hw-amd-gfx6-8", hw_amd_gfx6_8}, {"hw-apple-silicon", hw_apple_silicon}, {"hw-asus-expertbook-b9406", hw_expertbook}, {"hw-asus-rog", hw_rog},
    {"hw-asus-zenbook-ux5406aa", hw_zenbook}, {"hw-clamshell", hw_clamshell}, {"hw-dell-xps-haptic-touchpad", hw_haptic_touchpad}, {"hw-dell-xps-oled", hw_xps_oled},
    {"hw-elgato-camlink-4k", hw_camlink}, {"hw-external-monitors", hw_external_monitors}, {"hw-facetimehd", hw_facetimehd}, {"hw-fingerprint", hw_fingerprint},
    {"hw-framework16", hw_framework16}, {"hw-hybrid-gpu", hw_hybrid_gpu}, {"hw-intel", hw_intel}, {"hw-intel-ptl", hw_intel_ptl}, {"hw-intel-sof", hw_intel_sof},
    {"hw-intel-vaapi-driver", hw_intel_vaapi}, {"hw-laptop", hw_laptop}, {"hw-match", hw_match}, {"hw-match-device-tree", hw_device_tree}, {"hw-n1x", hw_n1x},
    {"hw-nvidia", hw_nvidia}, {"hw-nvidia-display", hw_nvidia_display}, {"hw-nvidia-gsp", hw_nvidia_gsp}, {"hw-nvidia-without-gsp", hw_nvidia_without_gsp},
    {"hw-pci", hw_pci}, {"hw-platform", hw_platform}, {"hw-razer", hw_razer}, {"hw-recover-internal-monitor", hw_recover_monitor}, {"hw-surface", hw_surface},
    {"hw-touchpad", hw_touchpad}, {"hw-touchscreen", hw_touchscreen}, {"hw-vm", hw_vm}, {"hw-vulkan", hw_vulkan}, {"hw-wait-camera-access", hw_wait_camera},
    {"hw-wait-soundwire", hw_wait_soundwire}, {"hw-webcam", hw_webcam}, {"hw-x86", hw_x86}, {"hw-software-rendering", hw_software_rendering},
    {"apply-bluetooth-privacy", bluetooth_privacy}, {"apply-high-memory", high_memory}, {"battery-present", battery_present},
    {"branding-about-cpu", about_cpu}, {"hibernation-available", hibernation_available},
    {"hibernation-encrypted", hibernation_encrypted}, {"icons-extras", icons_extras}, {"network-wifi-connected", wifi_connected}, {"region", region},
    {"region-cn", region_cn}, {"region-global", region_global}, {"runs-browser", runs_browser}, {"runs-dropbox", runs_dropbox}, {"runs-tailscale", runs_tailscale},
    {"sudo-docker", sudo_docker}, {"theme-extras", theme_extras}, {"version", version},
    {"version-pkgs", version_pkgs},
});

constexpr std::string_view help = R"(entropy-facts - what is asked about the computer

  entropy-facts WORD [WORDS...]       the same as entropy-WORD
  entropy-facts menu [--explain]      the answers to the menu's conditions, read from the input
  entropy-facts --list                every word there is
)";

// The one check that loads the GL libraries is a program of its own, so that the others stay static and quick to start.
Reply hw_software_rendering(Words words) {
    List call{"/usr/lib/entropy/entropy-facts-render"};
    call.insert(call.end(), words.begin(), words.end());
    std::vector<char *> argv;
    for (auto &word : call) argv.push_back(word.data());
    argv.push_back(nullptr);
    ::execv(argv.front(), argv.data());
    return {become_script("hw-software-rendering", words), {}};
}

constexpr std::string_view family = "entropy-";
// The program's own name begins as the names it stands for do.
bool a_script(std::string_view name) { return name.starts_with(family) && name != "entropy-facts"; }

int main_of(std::span<char *> arguments) {
    List words;
    for (const char *argument : arguments) words.emplace_back(argument);
    // By its own name, or as the interpreter of a script, whose path comes first.
    std::string called(words.empty() ? "" : base_name(words.front()));
    if (!words.empty()) words.erase(words.begin());
    // A link of the person's may call a script by any name: the file that it leads to has ours.
    if (!a_script(called) && !words.empty() && words.front().contains('/') && is_link(words.front()))
        if (std::string to = real_path(words.front()); a_script(base_name(to))) words.front() = std::move(to);
    if (!a_script(called) && !words.empty() && a_script(base_name(words.front()))) {
        called = base_name(words.front());
        if (words.front().contains('/')) called_in(std::string(folder_of(words.front())));
        words.erase(words.begin());
    }
    if (a_script(called)) called.erase(0, family.size());
    else {
        called = words.empty() ? "--help" : words.front();
        if (!words.empty()) words.erase(words.begin());
        if (!words.empty() && words.front() == "--help") called = "--help";     // a question is never the deed
    }
    if (called == "--help" || called == "-h" || called == "help") return write_all(1, help, "the help") ? 0 : 1;
    if (called == "--list") {
        std::string all;
        for (const auto &name : names) (all += name.word) += '\n';
        return write_all(1, all, "the list") ? 0 : 1;
    }
    try {
        if (called == "menu") return menu(words);
        const auto at = std::ranges::find(names, called, &Name::word);
        if (at == names.end()) { note("entropy-facts: there is no \"" + called + "\"; entropy-facts --list says what there is"); return 2; }
        const Reply reply = at->check(words);
        if (!write_all(1, reply.out, "the answer")) return 1;
        return reply.code;
    } catch (const std::exception &e) {
        note("entropy-facts: " + std::string(e.what()));
        return 1;
    }
}

}

int become_script(const std::string &name, Words rest) {
    List words{"/usr/lib/entropy/facts/" + std::string(family) + name};
    words.insert(words.end(), rest.begin(), rest.end());
    auto argv = detail::pointers(words);
    ::execv(argv.front(), argv.data());
    note("entropy-facts: cannot run " + words.front() + ": " + std::generic_category().message(errno));
    return 127;
}

}

int main(int count, char **arguments) {
    // Started without one of these three, the next file we open would get its number, and our notes with it.
    for (int fd : {0, 1, 2})
        if (::fcntl(fd, F_GETFD) < 0) (void)entropy::Fd(entropy::open_raw(AT_FDCWD, "/dev/null", O_RDWR)).release();
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGCHLD, SIG_DFL);
    return facts::main_of(std::span(arguments, static_cast<std::size_t>(count)));
}
