// Author: etonedemid
// entropy-disk-speedtest: four files read and written past the cache, and the disk's own counters for the figures. The files
// have no name, so nothing is left of them however this ends.
#include "shared.hpp"
#include "tool.hpp"
#include <atomic>
#include <cstdint>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/random.h>
#include <thread>

namespace entropy::net {
namespace {

constexpr std::size_t chunk = 4U << 20U, chunks_apart = 4, per_file = 64, files = 4;
constexpr std::uint64_t needed_mb = files * 256 * 2;

// Memory that begins where direct transfers want it.
class Buffer {
    std::vector<std::byte> room;
    std::size_t skip;
public:
    explicit Buffer(std::size_t size) : room(size + 4096), skip((4096 - reinterpret_cast<std::uintptr_t>(room.data()) % 4096) % 4096) {}
    std::span<std::byte> part(std::size_t at, std::size_t size) { return std::span(room).subspan(skip + at, size); }
};

Result<Fd> nameless(const std::string &folder) {
    Fd fd(open_raw(AT_FDCWD, folder, O_TMPFILE | O_RDWR, 0600));
    if (!fd) {      // a file system without nameless files: the name goes at once
        std::string path = folder + "/disk-speedtest-XXXXXX";
        fd = Fd(::mkostemp(path.data(), O_CLOEXEC));
        if (!fd) return failed(errno, "cannot write in", folder);
        ::unlink(path.c_str());
    }
    // No copy on write: on btrfs, without this, direct transfers quietly go through the cache.
    int flags = 0;
    if (!::ioctl(fd.get(), FS_IOC_GETFLAGS, &flags)) {
        flags |= FS_NOCOW_FL;
        (void)::ioctl(fd.get(), FS_IOC_SETFLAGS, &flags);
    }
    if (::fcntl(fd.get(), F_SETFL, O_DIRECT)) return failed(errno, "cannot go past the cache in", folder);
    return fd;
}

// One pass over a file. False: the disk refused, or TOKEN said stop.
bool pass(const Fd &file, Buffer &buffer, bool write, const std::stop_token &token) {
    for (std::size_t i = 0; i < per_file; ++i) {
        if (token.stop_requested()) return false;
        const auto part = buffer.part(write ? i % chunks_apart * chunk : 0, chunk);
        const auto at = static_cast<off_t>(i * chunk);
        const ssize_t n = write ? ::pwrite(file.get(), part.data(), part.size(), at) : ::pread(file.get(), part.data(), part.size(), at);
        if (n != static_cast<ssize_t>(chunk)) return false;
    }
    return true;
}

std::string rate_text(double value) {
    if (!(value > 0)) return "0.0";
    std::array<char, 64> text{};
    std::snprintf(text.data(), text.size(), value < 10 ? "%.1f" : "%.0f", value);
    return text.data();
}

// The script's trap ends with 143 for SIGINT as for SIGTERM.
int stop_code() { return stopped == SIGHUP ? 129 : 143; }

struct Disk {
    std::vector<std::string> stats;     // the counters of the devices behind the folder
    unsigned copies = 1;                // how often each byte is written to them
    std::array<Fd, files> open;
    Buffer source{chunks_apart * chunk};

    std::uint64_t sectors(bool write) const {
        std::uint64_t sum = 0;
        for (const std::string &stat : stats) {
            const std::string text = text_of(stat, 4096);
            std::string_view rest = text;
            for (int field = 0; !rest.empty(); ++field) {
                rest.remove_prefix(std::min(rest.find_first_not_of(' '), rest.size()));
                const std::string_view word = rest.substr(0, rest.find_first_of(" \n"));
                if (field == (write ? 6 : 2)) {
                    sum += number<std::uint64_t>(word).value_or(0);
                    break;
                }
                rest.remove_prefix(word.size());
            }
        }
        return write ? sum / copies : sum;
    }

    // Writes every file once; TRUE when all of it went.
    bool stage() {
        std::atomic<bool> good{true};
        {
            std::atomic<std::size_t> done{0};
            std::vector<std::jthread> workers;
            for (const Fd &file : open)
                workers.emplace_back([&](std::stop_token token) {
                    if (!pass(file, source, true, token)) good = false;
                    ++done;
                });
            // A signal ends it here too: the workers are told to stop as they go away.
            while (done < files && pause_for(20ms)) {}
        }
        return good;
    }

    int phase(bool write) {
        const std::string name = write ? "write" : "read";
        std::atomic<std::size_t> gave_up{0};
        std::uint64_t before = sectors(write), base = 0, after = before;
        auto base_time = std::chrono::steady_clock::now(), end_time = base_time;
        int samples = 0;
        {
            std::vector<std::jthread> workers;
            for (std::size_t i = 0; i < files; ++i)
                workers.emplace_back([&, i](std::stop_token token) {
                    Buffer mine{chunk};
                    Buffer &from = write ? source : mine;
                    while (!token.stop_requested())
                        if (!pass(open.at(i), from, write, token)) {
                            if (!token.stop_requested()) ++gave_up;
                            return;
                        }
                });
            const auto deadline = std::chrono::steady_clock::now() + 8s;
            while (std::chrono::steady_clock::now() < deadline && gave_up < files && output()) {
                if (!pause_for(1s)) break;
                after = sectors(write);
                end_time = std::chrono::steady_clock::now();
                line(name + " " + rate_text(after < before ? 0 : static_cast<double>(after - before) * 512 / 1e6));
                if (++samples == 1) base = after, base_time = end_time;      // the first second is warming up
                before = after;
            }
        }
        if (stopped) return stop_code();
        if (!output()) return 1;
        if (gave_up) return complain("Disk " + name + " test failed before finishing");
        if (samples > 1) {
            const double seconds = std::chrono::duration<double>(end_time - base_time).count();
            line(name + " " + rate_text(seconds <= 0 || after < base ? 0 : static_cast<double>(after - base) * 512 / 1e6 / seconds));
        }
        return 0;
    }
};

// A btrfs may lie on several disks, and findmnt names one of them: the files can be on any, so all are counted. A mirrored
// one writes each byte more than once.
Disk counted(const std::string &device) {
    const std::string btrfs = "/sys/fs/btrfs";
    Disk test;
    std::vector<std::string> &all = test.stats;
    for (const Entry &system : entries(btrfs, 1000)) {
        const std::string members = btrfs + "/" + system.name + "/devices";
        if (!exists(members + "/" + device)) continue;
        for (const Entry &member : entries(members, 100)) all.push_back("/sys/class/block/" + member.name + "/stat");
        const std::string data = btrfs + "/" + system.name + "/allocation/data/";
        constexpr std::array<std::pair<std::string_view, unsigned>, 5> mirrored{{{"dup", 2}, {"raid1", 2}, {"raid10", 2}, {"raid1c3", 3}, {"raid1c4", 4}}};
        for (const auto &[profile, copies] : mirrored)
            if (is_folder(data + std::string(profile))) test.copies = std::max(test.copies, copies);
        break;
    }
    if (all.empty()) all.push_back("/sys/class/block/" + device + "/stat");
    return test;
}

}

int disk_speedtest(const Words &args) {
    std::string folder = args.empty() ? "" : args.front();
    if (!folder.empty() && !is_folder(folder)) return complain("Usage: entropy-disk-speedtest [target-dir]", 2);
    if (folder.empty()) {
        std::string cache = environment("XDG_CACHE_HOME");
        if (cache.empty()) cache = environment("HOME") + "/.cache";
        folder = cache + "/entropy";
    }
    if (auto made = make_folders(folder); !made) return complain(made.error().text);
    std::string source = said({"findmnt", "-no", "SOURCE", "--target", folder});
    source = source.substr(0, source.find('['));     // btrfs names its subvolume: /dev/sda2[/@home]
    if (!source.starts_with("/dev/")) return complain("Cannot find a disk behind " + folder);
    const std::string real = real_path(source), device(base_name(real));
    const std::string block = "/sys/class/block/";
    if (::access((block + device + "/stat").c_str(), R_OK)) return complain("No I/O statistics for " + device);
    const auto rows = lines_of(said({"df", "--output=avail", "-m", folder}));
    const std::string last = rows.empty() ? "" : rows.back();
    if (number<std::uint64_t>(trim(last)).value_or(0) < needed_mb)
        return complain("Need at least " + std::to_string(needed_mb) + "MB free on " + folder);

    // The disk itself, through encryption, volumes and the partition table: the one that has the model.
    std::string disk = device;
    for (int depth = 0; depth < 8; ++depth) {
        auto below = entries(block + disk + "/slaves", 100);
        if (below.empty()) break;
        std::ranges::sort(below, {}, &Entry::name);
        disk = below.front().name;
    }
    if (is_file(block + disk + "/partition")) {
        const std::string whole = real_path(block + disk);
        disk = base_name(folder_of(whole));
    }
    const std::string answer = said({"lsblk", "-dno", "MODEL", "/dev/" + disk}), model(trim(answer));
    say("disk " + (model.empty() ? disk : model));

    catch_stops();
    Disk test = counted(device);
    for (Fd &file : test.open) {
        auto made = nameless(folder);
        if (!made) return complain("Direct disk I/O is not available on " + folder);
        file = std::move(*made);
    }
    // Random, so that nothing on the way to the flash can shrink it.
    for (auto rest = test.source.part(0, chunks_apart * chunk); !rest.empty();) {
        const ssize_t n = ::getrandom(rest.data(), rest.size(), 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return complain("Disk speed test: no random bytes");
        rest = rest.subspan(static_cast<std::size_t>(n));
    }
    // Read first: what is read has to be there.
    if (!test.stage()) return stopped ? stop_code() : complain("Direct disk I/O is not available on " + folder);
    if (stopped) return stop_code();
    if (const int code = test.phase(false)) return code;
    return test.phase(true);
}

}
