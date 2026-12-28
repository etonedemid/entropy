// Author: etonedemid
// The speed test's client: several connections to Cloudflare's test server, the bytes counted where the kernel counts them
// (TCP_INFO), so that what only waits in a buffer is not measured (docs/net.md).
//
//   entropy-speedtest down|up [--json] | --version
//
// It prints a line of Mbps each quarter second and ends with the parent that ENTROPY_SPEEDTEST_PARENT_PID names.
#include "speed.hpp"
#include <entropy/owned.hpp>
#include <curl/curl.h>
#include <linux/tcp.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <memory>
#include <set>
#include <thread>

using namespace entropy::speed;

namespace {

struct Wire {
    bool up = false;
    std::uint64_t closed = 0;               // of the connections that are gone
    std::set<curl_socket_t> open;

    std::uint64_t of(curl_socket_t s) const {
        tcp_info info{};
        socklen_t size = sizeof info;
        if (::getsockopt(s, IPPROTO_TCP, TCP_INFO, &info, &size) != 0) return 0;
        return up ? info.tcpi_bytes_acked : info.tcpi_bytes_received;
    }
    std::uint64_t total() const {
        std::uint64_t sum = closed;
        for (const curl_socket_t s : open) sum += of(s);
        return sum;
    }
};

curl_socket_t opened(void *wire, curlsocktype, curl_sockaddr *to) {
    const curl_socket_t s = ::socket(to->family, to->socktype | SOCK_CLOEXEC, to->protocol);
    if (s == CURL_SOCKET_BAD) return s;
    // A close throws away what still waits to go, also when we are stopped: megabytes of an upload would otherwise go on
    // filling a slow line after the test, and the next one would share it with them.
    const linger now{.l_onoff = 1, .l_linger = 0};
    (void)::setsockopt(s, SOL_SOCKET, SO_LINGER, &now, sizeof now);
    static_cast<Wire *>(wire)->open.insert(s);
    return s;
}
int closing(void *wire, curl_socket_t s) {
    Wire &w = *static_cast<Wire *>(wire);
    if (w.open.erase(s)) w.closed += w.of(s);
    return ::close(s);
}

// What goes up: the same bytes again and again. They are not compressed on the way, so what they say does not matter.
struct Body {
    std::uint64_t left = 0;
};
std::size_t supply(char *to, std::size_t size, std::size_t count, void *body) {
    Body &b = *static_cast<Body *>(body);
    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(b.left, size * count));
    std::memset(to, 'e', n);
    b.left -= n;
    return n;
}
std::size_t discard(char *, std::size_t size, std::size_t count, void *) { return size * count; }

struct EasyGone {
    CURLM *multi = nullptr;
    void operator()(CURL *easy) const {
        if (multi) curl_multi_remove_handle(multi, easy);
        curl_easy_cleanup(easy);
    }
};
struct MultiGone {
    void operator()(CURLM *m) const { curl_multi_cleanup(m); }
};
struct ListGone {
    void operator()(curl_slist *l) const { curl_slist_free_all(l); }
};

struct Connection {
    Body body;
    std::unique_ptr<CURL, EasyGone> easy;
};

bool put(int fd, std::string_view text) {
    while (!text.empty()) {
        const ssize_t n = ::write(fd, text.data(), text.size());
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        text.remove_prefix(static_cast<std::size_t>(n));
    }
    return true;
}
// Ends at once. libcurl's own way out waits for a name that is still being looked up, and a dead name server takes 15 s for that.
[[noreturn]] int failed(const std::string &why) {
    static std::atomic_flag said;
    if (!said.test_and_set()) put(2, "Speed test failed: " + why + "\n");
    std::_Exit(1);
}
// libcurl may also wait for such a name in the middle, and then nothing below looks at the clock or at our parent.
void watch(pid_t parent) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(ramp_seconds + window_seconds + 1.5);
    for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (::getppid() != parent) std::_Exit(1);
        if (std::chrono::steady_clock::now() >= end) failed("no answer from the server");
    }
}

std::string environment(const char *name) {
    const char *value = std::getenv(name);
    return value ? value : "";
}

int measure(const Options &what) {
    const auto base = server(environment("ENTROPY_SPEEDTEST_URL"));
    if (!base) return failed("ENTROPY_SPEEDTEST_URL is no address of a server");
    const std::string url = *base + (what.up ? std::string("/__up") : "/__down?bytes=" + std::to_string(request_bytes));
    const int count = connections(environment("ENTROPY_SPEEDTEST_CONNECTIONS"));

    pid_t parent = ::getppid();
    if (const std::string named = environment("ENTROPY_SPEEDTEST_PARENT_PID"); !named.empty()) {
        int n = 0;
        const auto [end, error] = std::from_chars(named.data(), named.data() + named.size(), n);
        if (error == std::errc() && end == named.data() + named.size() && n > 0) parent = n;
    }

    std::thread(watch, parent).detach();
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) return failed("cannot start libcurl");
    Wire wire{.up = what.up, .closed = 0, .open = {}};
    const std::unique_ptr<curl_slist, ListGone> headers([&] {
        curl_slist *list = nullptr;
        // No "Expect: 100-continue": it would have every upload wait a round trip.
        for (const char *h : {"Expect:", "Content-Type: application/octet-stream"}) list = curl_slist_append(list, h);
        return list;
    }());
    const std::unique_ptr<CURLM, MultiGone> multi(curl_multi_init());
    if (!multi || !headers) return failed("cannot start libcurl");
    std::vector<Connection> all(static_cast<std::size_t>(count));
    const auto start = [&](Connection &c) {
        c.body.left = request_bytes;
        return curl_multi_add_handle(multi.get(), c.easy.get()) == CURLM_OK;
    };
    for (Connection &c : all) {
        c.easy = std::unique_ptr<CURL, EasyGone>(curl_easy_init(), EasyGone{multi.get()});
        CURL *e = c.easy.get();
        if (!e) return failed("cannot start libcurl");
        curl_easy_setopt(e, CURLOPT_URL, url.c_str());
        curl_easy_setopt(e, CURLOPT_PROTOCOLS_STR, "http,https");
        // One connection each: HTTP/2 would put all of them into one.
        curl_easy_setopt(e, CURLOPT_HTTP_VERSION, static_cast<long>(CURL_HTTP_VERSION_1_1));
        curl_easy_setopt(e, CURLOPT_USERAGENT, "Entropy-Speedtest/1.0");
        curl_easy_setopt(e, CURLOPT_HTTPHEADER, headers.get());
        curl_easy_setopt(e, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(e, CURLOPT_QUICK_EXIT, 1L);
        curl_easy_setopt(e, CURLOPT_CONNECTTIMEOUT_MS, 5000L);
        curl_easy_setopt(e, CURLOPT_BUFFERSIZE, 262144L);
        curl_easy_setopt(e, CURLOPT_UPLOAD_BUFFERSIZE, 262144L);
        curl_easy_setopt(e, CURLOPT_WRITEFUNCTION, discard);
        curl_easy_setopt(e, CURLOPT_OPENSOCKETFUNCTION, opened);
        curl_easy_setopt(e, CURLOPT_OPENSOCKETDATA, &wire);
        curl_easy_setopt(e, CURLOPT_CLOSESOCKETFUNCTION, closing);
        curl_easy_setopt(e, CURLOPT_CLOSESOCKETDATA, &wire);
        curl_easy_setopt(e, CURLOPT_PRIVATE, &c);
        if (what.up) {
            curl_easy_setopt(e, CURLOPT_POST, 1L);
            curl_easy_setopt(e, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request_bytes));
            curl_easy_setopt(e, CURLOPT_READFUNCTION, supply);
            curl_easy_setopt(e, CURLOPT_READDATA, &c.body);
        }
        if (!start(c)) return failed("cannot start libcurl");
    }

    Meter meter;
    const auto began = std::chrono::steady_clock::now();
    const auto now = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
    double tick = 0.25;
    int broken = 0;                 // requests in a row that did not end well
    std::string why = "no answer from the server";
    for (;;) {
        int running = 0;
        if (curl_multi_perform(multi.get(), &running) != CURLM_OK) return failed("libcurl stopped");
        int left = 0;
        while (CURLMsg *m = curl_multi_info_read(multi.get(), &left)) {
            if (m->msg != CURLMSG_DONE) continue;
            CURL *e = m->easy_handle;
            const CURLcode result = m->data.result;
            long status = 0;
            curl_off_t came = 0;
            Connection *c = nullptr;
            curl_easy_getinfo(e, CURLINFO_SIZE_DOWNLOAD_T, &came);
            curl_easy_getinfo(e, CURLINFO_RESPONSE_CODE, &status);
            curl_easy_getinfo(e, CURLINFO_PRIVATE, &c);
            curl_multi_remove_handle(multi.get(), e);
            // Whole answers that hold next to nothing measure only how fast somebody says so, a hotel's login page for one.
            const bool little = !what.up && static_cast<std::uint64_t>(std::max<curl_off_t>(came, 0)) < request_bytes / 2;
            if (result == CURLE_OK && status == 200 && !little) broken = 0;
            else {
                ++broken;
                why = result == CURLE_OK && status == 200 ? "the server sent less than we asked for" : status == 429 ? "the server asks us to wait (429)" : status && status != 200 ? "the server answered " + std::to_string(status) : curl_easy_strerror(result);
                // A server that refuses is not asked again and again.
                if (status >= 400 || broken >= 3 * count) return failed(why);
            }
            if (!c || !start(*c)) return failed("cannot start libcurl");
        }
        const double at = now();
        meter.count(at, wire.total());
        if (meter.over(at)) break;
        if (meter.silent(at)) {
            if (meter.bytes() == 0) return failed(why);
            break;                                      // the line died: what it did counts, and the time it stood
        }
        if (at >= tick) {
            tick = at + 0.25;
            if (!what.json && meter.bytes() && meter.seconds(at) >= 0.2 && !put(1, figure(meter.value(at)) + "\n")) return 1;
        }
        curl_multi_poll(multi.get(), nullptr, 0, 50, nullptr);
    }
    const double at = now();
    if (meter.bytes() == 0) return failed(why);
    const double result = meter.value(at);
    if (!what.json) return put(1, figure(result) + "\n") ? 0 : 1;
    std::array<char, 160> text{};
    std::snprintf(text.data(), text.size(), "{\"bytes\":%llu,\"seconds\":%.2f,\"mbps\":%.3f,\"connections\":%d}\n",
                  static_cast<unsigned long long>(meter.bytes()), meter.seconds(at), result, count);
    return put(1, text.data()) ? 0 : 1;
}

}

int main(int argc, char **argv) {
    std::signal(SIGPIPE, SIG_IGN);      // a reader that is gone shows as a failed write
    std::vector<std::string> words(argv, std::next(argv, argc));
    if (!words.empty()) words.erase(words.begin());
    const auto what = options(words);
    if (!what) return put(2, "Usage: entropy-speedtest down|up [--json] | --version\n"), 2;
    if (what->version) return put(1, "entropy-speedtest 1.0\n") ? 0 : 1;
    try {
        std::_Exit(measure(*what));
    } catch (const std::exception &e) {
        return failed(e.what());
    }
}
