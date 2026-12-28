// Author: etonedemid
// What the menu, the sign-in and other programs ask about the computer (docs/facts.md). main.cpp says which name runs which of these.
#pragma once
#include <csignal>
#include <entropy/run.hpp>
#include <span>

namespace facts {

using Words = std::span<const std::string>;
using List = std::vector<std::string>;
using entropy::environment;
using std::chrono::milliseconds;
using std::chrono::seconds;

// What a check says: its exit code and what it prints. The command line prints it, the menu reads it.
struct Reply {
    int code = 0;
    std::string out{};
};
inline Reply yes(bool good) { return {good ? 0 : 1, {}}; }
inline Reply line(std::string_view text, int code = 0) { return {code, std::string(text) + "\n"}; }

// A file of /sys or /proc is a page at most; settings and lists are some kilobytes. This is far above any.
inline constexpr std::size_t text_limit = 4U << 20U;

inline void note(std::string_view text) { (void)entropy::write_all(2, std::string(text) + "\n", "a note"); }
inline std::string home() { return environment("HOME"); }
inline std::string in_home(std::string_view path) { return (home() + "/").append(path); }
inline std::string or_else(const char *name, std::string_view otherwise) {
    std::string value = environment(name, 1U << 16U);
    return value.empty() ? std::string(otherwise) : value;
}
inline std::string state(std::string_view name) { return in_home(".local/state/entropy/").append(name); }

// ---- system.cpp: the tools the scripts use ------------------------------------------------------------------------------------

// Where PATH has NAME, or "".
std::string where(const std::string &name);
// Is the NAME that PATH finds the system's own? Somebody who put another in front is asked, as the script asked.
bool systems(const std::string &name);
struct Said {
    int code = 127;         // 127 also where it could not be started
    std::string text{};     // as $(...) has it: without the newlines at its end
};
// Starts WORDS and reads what it prints. Its errors go where ours go only with COMPLAIN.
Said ask(const List &words, seconds time = seconds(10), bool complain = false);
// The text of a file as $(<FILE) has it, or nothing where it cannot be read.
std::optional<std::string> text_in(const std::string &path);
bool may(const std::string &path, int how);                 // test -r, -w, -x
bool there(const std::string &path);                        // test -e
// The files that PATTERN names, in order; hidden ones only where the pattern says so. Nothing when there are too many.
std::vector<std::string> glob(const std::string &pattern);
std::vector<std::string> each(const std::string &folder);   // FOLDER/*, whatever is in FOLDER's own name
// A script asks its neighbors by name. When the name PATH finds first is not the system's (the owner's own file, a stand-in),
// that one answers, as it did. NAME is without "entropy-".
bool replaced(const std::string &name);
// Another program's answer as it says it, and its code.
Reply passed_on(const List &words);
Reply neighbor(const std::string &name, Reply (*own)(Words), const List &words = {});
// The names of the platform ask the file beside them instead, whatever PATH says. main() says where the one that was called lies.
void called_in(std::string folder);
Reply beside(const std::string &name, Reply (*own)(Words));
// grep -q PATTERN FILES, its exit code: 0 a line matches, 1 none does, 2 a file could not be read. EXTENDED is -E, ANY_CASE -i.
// The first says nothing where grep might read the pattern or a line otherwise than the C library does; the second asks grep then.
std::optional<int> grep_here(const std::string &pattern, const List &files, bool extended = false, bool any_case = false);
int grep_code(const std::string &pattern, const List &files, bool any_case = false);
// shell-like number: 0x.. is hex. Nothing for what is no number.
std::optional<long long> shell_number(std::string_view text);

// ---- packages.cpp ------------------------------------------------------------------------------------------------------------

bool package_present(const std::string &name);              // pacman -Q NAME
std::optional<std::string> package_version(const std::string &name);
bool has_command(const std::string &name);                  // command -v

// ---- hardware.cpp, platform.cpp ----------------------------------------------------------------------------------------------

Reply hw_aarch64(Words), hw_amd_gfx6_8(Words), hw_apple_silicon(Words), hw_expertbook(Words), hw_rog(Words), hw_zenbook(Words), hw_clamshell(Words),
    hw_haptic_touchpad(Words), hw_xps_oled(Words), hw_camlink(Words), hw_external_monitors(Words), hw_facetimehd(Words), hw_fingerprint(Words),
    hw_framework16(Words), hw_hybrid_gpu(Words), hw_intel(Words), hw_intel_ptl(Words), hw_intel_sof(Words), hw_intel_vaapi(Words), hw_laptop(Words),
    hw_match(Words), hw_device_tree(Words), hw_nvidia(Words), hw_nvidia_display(Words), hw_nvidia_gsp(Words), hw_nvidia_without_gsp(Words),
    hw_pci(Words), hw_razer(Words), hw_surface(Words), hw_touchpad(Words), hw_touchscreen(Words), hw_vm(Words), hw_vulkan(Words),
    hw_webcam(Words), hw_x86(Words), battery_present(Words);
Reply hw_platform(Words), hw_apple(Words), hw_gb10(Words), hw_n1x(Words), hw_qualcomm(Words);
// These three wait or change something: the menu never asks them.
Reply hw_wait_camera(Words), hw_wait_soundwire(Words), hw_recover_monitor(Words);
std::optional<bool> webcam_seen();                         // nothing: only the live list says it, entropy-capture-webcam-list
std::string machine();                                      // uname -m
bool external_monitor();

// ---- software.cpp ------------------------------------------------------------------------------------------------------------

Reply version(Words), version_pkgs(Words),
    about_cpu(Words), region(Words), region_cn(Words), region_global(Words), hibernation_available(Words), hibernation_encrypted(Words),
    theme_extras(Words), icons_extras(Words), wifi_connected(Words), sudo_docker(Words), runs_browser(Words), runs_dropbox(Words),
    runs_tailscale(Words), bluetooth_privacy(Words), high_memory(Words);

// Hands over to the script that was, for what is not ours to do.
int become_script(const std::string &name, Words rest);

// ---- menu.cpp ----------------------------------------------------------------------------------------------------------------

int menu(Words);

}
