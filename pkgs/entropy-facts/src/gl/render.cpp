// Author: etonedemid
// Does Hyprland draw on the processor? The command entropy-hw-software-rendering (docs/facts.md). Mesa is asked on the card that the
// compositor holds, so it picks the driver that Hyprland got. A program of its own: it loads the GL libraries.
#include <entropy/files.hpp>
#include <entropy/text.hpp>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <algorithm>
#include <climits>
#include <csignal>
#include <gbm.h>
#include <glob.h>
#include <memory>

using namespace entropy;

namespace {

using Paths = std::vector<std::string>;

long number_of(std::string_view path) {
    const std::string_view name = base_name(path);
    std::size_t at = name.size();
    while (at && is_digit(name.at(at - 1))) --at;
    return number<long>(name.substr(at)).value_or(LONG_MAX);
}
Paths matching(const std::string &pattern) {
    ::glob_t found{};
    Paths out;
    if (!::glob(pattern.c_str(), 0, nullptr, &found))
        for (const char *path : std::span(found.gl_pathv, found.gl_pathc)) out.emplace_back(path);
    ::globfree(&found);
    return out;
}
Paths named(const Paths &nodes, std::string_view start) {
    Paths out;
    for (const auto &node : nodes)
        if (base_name(node).starts_with(start)) out.push_back(node);
    std::ranges::stable_sort(out, {}, number_of);
    return out;
}
std::string word_in(const std::string &path) {
    const std::string text = text_of(path, 64);
    return std::string(trim(text));
}

// The nodes the running Hyprland holds open; nothing outside a session, none before it has opened its card.
std::optional<Paths> compositor_nodes() {
    const std::string runtime = environment("XDG_RUNTIME_DIR"), session = environment("HYPRLAND_INSTANCE_SIGNATURE");
    if (runtime.empty() || session.empty()) return std::nullopt;
    const std::string lock = text_of(runtime + "/hypr/" + session + "/hyprland.lock", 4096);
    const auto pid = number<unsigned>(trim(first_line(lock)));
    Paths nodes;
    if (!pid) return nodes;
    const std::string folder = "/proc/" + std::to_string(*pid) + "/fd";
    const auto open = open_folder(folder);
    const auto all = open ? entries(*open) : std::unexpected(open.error());
    if (!all) return nodes;
    for (const auto &entry : *all) {
        std::string to = link_text(folder + "/" + entry.name);
        if (to.starts_with("/dev/dri/") && !std::ranges::contains(nodes, to)) nodes.push_back(std::move(to));
    }
    std::ranges::sort(nodes);
    return nodes;
}

// Aquamarine's primary GPU: the first AQ_DRM_DEVICES entry that exists, else the card with the most built-in panels, else the one
// the firmware started on.
std::optional<std::string> primary_card(const Paths &cards) {
    const std::string configured = environment("AQ_DRM_DEVICES", 1U << 16U);
    for (std::size_t from = 0, to = 0; from < configured.size(); from = to + 1) {
        to = std::min(configured.find(':', from), configured.size());
        const std::string wanted = configured.substr(from, to - from);
        if (wanted.empty()) continue;
        for (const auto &card : cards)
            if (real_path(card) == real_path(wanted)) return card;
    }
    std::size_t most = 0;
    std::optional<std::string> best;
    for (const auto &card : cards) {
        std::size_t panels = 0;
        for (const auto &status : matching("/sys/class/drm/" + std::string(base_name(card)) + "-*/status")) {
            const std::string_view connector = base_name(folder_of(status));
            const std::size_t dash = connector.find('-');
            const std::string_view kind = connector.substr(dash + 1, connector.find('-', dash + 1) - dash - 1);
            panels += (kind == "eDP" || kind == "LVDS" || kind == "DSI") && word_in(status) == "connected";
        }
        if (panels > most) most = panels, best = card;
    }
    if (best) return best;
    for (const auto &card : cards)
        if (word_in("/sys/class/drm/" + std::string(base_name(card)) + "/device/boot_vga") == "1") return card;
    return std::nullopt;
}

// Hyprland renders on its primary card's render node when it has one, and on the display node when it does not.
std::optional<std::string> pick_node(const Paths &nodes) {
    const Paths render = named(nodes, "renderD"), cards = named(nodes, "card");
    const auto primary = primary_card(cards);
    if (primary) {
        const auto theirs = named(matching("/sys/class/drm/" + std::string(base_name(*primary)) + "/device/drm/renderD*"), "renderD");
        if (!theirs.empty())
            if (std::string node = "/dev/dri/" + std::string(base_name(theirs.front())); std::ranges::contains(render, node)) return node;
    }
    if (!render.empty()) return render.front();
    if (primary) return primary;
    if (!cards.empty()) return cards.front();
    return std::nullopt;
}

struct Gone { void operator()(gbm_device *device) const { ::gbm_device_destroy(device); } };

// Surfaceless and configless, as Hyprland's own context is. Nothing where there is no Mesa to ask.
std::optional<std::string> renderer_of(const std::string &node) {
    const Fd card(open_raw(AT_FDCWD, node.c_str(), O_RDWR | O_CLOEXEC));
    if (!card) return std::nullopt;
    const std::unique_ptr<gbm_device, Gone> device(::gbm_create_device(card.get()));
    if (!device) return std::nullopt;
    const EGLDisplay display = ::eglGetPlatformDisplay(EGL_PLATFORM_GBM_KHR, device.get(), nullptr);
    if (display == EGL_NO_DISPLAY || !::eglInitialize(display, nullptr, nullptr)) return std::nullopt;
    std::optional<std::string> answer;
    constexpr std::array<EGLint, 3> version{EGL_CONTEXT_MAJOR_VERSION, 2, EGL_NONE};
    EGLContext context = EGL_NO_CONTEXT;
    if (::eglBindAPI(EGL_OPENGL_ES_API)) context = ::eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, version.data());
    if (context != EGL_NO_CONTEXT && ::eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context))
        if (const auto *name = ::glGetString(GL_RENDERER)) {
            answer.emplace();
            for (const auto byte : std::string_view(reinterpret_cast<const char *>(name))) answer->push_back(byte);
        }
    ::eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (context != EGL_NO_CONTEXT) ::eglDestroyContext(display, context);
    ::eglTerminate(display);
    return answer;
}

}

int main(int count, char **arguments) {
    const std::vector<std::string> given(std::from_range, std::span(arguments, static_cast<std::size_t>(count)));
    const std::vector<std::string> words(given.begin() + (given.empty() ? 0 : 1), given.end());
    if (!words.empty() && words != std::vector<std::string>{"--print"}) {
        (void)write_all(2, "Usage: entropy-hw-software-rendering [--print]\n", "the usage");
        return 2;
    }
    ::alarm(30);        // a driver that hangs must not hold the sign-in
    const auto nodes = compositor_nodes();
    const auto node = pick_node(nodes ? *nodes : matching("/dev/dri/*"));
    if (!node) return 2;
    // Mesa says what it could not open while it looks for a card: the normal course without one.
    const Fd errors(::fcntl(2, F_DUPFD_CLOEXEC, 3)), nowhere(open_raw(AT_FDCWD, "/dev/null", O_WRONLY | O_CLOEXEC));
    if (nowhere) ::dup2(nowhere.get(), 2);
    const auto renderer = renderer_of(*node);
    if (errors) ::dup2(errors.get(), 2);
    if (!renderer || renderer->empty()) return 2;
    if (!words.empty() && !write_all(1, *renderer + "\n", "the answer")) return 1;
    std::string low = *renderer;
    for (char &c : low) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    const bool software = low.contains("llvmpipe") || low.contains("softpipe") || low.contains("software rasterizer");
    return software ? 0 : 1;
}
