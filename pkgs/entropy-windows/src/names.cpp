#include "names.hpp"

#include <fcntl.h>
#include <hyprutils/os/FileDescriptor.hpp>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace Entropy {
    static std::string lower(std::string s) {
        std::ranges::transform(s, s.begin(), [](unsigned char c) { return sc<char>(std::tolower(c)); });
        return s;
    }

    // Limits for what comes from outside. The longest id of a real program has some 60 letters.
    constexpr size_t MAX_ID = 256, MAX_ANSWERS = 512, MAX_FILE = 1 << 18, MAX_FILES = 10'000;

    // The beginning of a plain file, enough for the entry a .desktop file starts with. A pipe in its place would hold the
    // whole desktop up.
    static std::string beginning(const fs::path& path) {
        const Hyprutils::OS::CFileDescriptor FD{open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK)};
        struct stat                          about = {};
        if (!FD.isValid() || fstat(FD.get(), &about) || !S_ISREG(about.st_mode))
            return "";
        std::string text(std::min(sc<size_t>(std::max<off_t>(about.st_size, 0)), MAX_FILE), '\0');
        size_t      have = 0;
        while (have < text.size()) {
            const auto N = ::read(FD.get(), &text.at(have), text.size() - have);
            if (N <= 0)
                break;
            have += sc<size_t>(N);
        }
        text.resize(have);
        return text;
    }

    std::string_view webAddress(std::string_view id) {
        const auto is = [](char c, bool digits) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || (digits && ((c >= '0' && c <= '9') || c == '.')); };
        const auto  END = id.find('_');
        if (END == id.npos || id.substr(END, 2) != "__")
            return "";
        const auto HEAD = id.substr(0, END), TAIL = id.substr(END + 2);
        if (!std::ranges::all_of(HEAD, [&](char c) { return is(c, true); }))
            return "";
        const auto DASH = TAIL.rfind('-');
        if (DASH == TAIL.npos || DASH + 1 == TAIL.size() || TAIL.substr(0, DASH).find_first_of("\r\n") != TAIL.npos)
            return "";
        const auto DOT = HEAD.rfind('.');
        if (DOT == HEAD.npos || DOT + 1 == HEAD.size() || HEAD.find('-', DOT) != HEAD.npos || HEAD.find_first_of("0123456789", DOT) != HEAD.npos)
            return "";
        // The browser's name goes as far as it can: to the last hyphen that has nothing but letters and hyphens before it.
        const auto LETTERS = sc<size_t>(std::ranges::find_if_not(HEAD, [&](char c) { return is(c, false); }) - HEAD.begin());
        const auto LAST    = HEAD.rfind('-', std::min(LETTERS, DOT < 2 ? 0 : DOT - 2));
        return LAST == HEAD.npos || LAST < 1 ? "" : HEAD.substr(LAST + 1);
    }

    static std::vector<fs::path> folders() {
        std::vector<fs::path> all;
        const char*           home = std::getenv("XDG_DATA_HOME");
        const char*           user = std::getenv("HOME");
        if (home && *home)
            all.emplace_back(fs::path{home} / "applications");
        else if (user)
            all.emplace_back(fs::path{user} / ".local/share/applications");

        const char*        dirs = std::getenv("XDG_DATA_DIRS");
        std::istringstream list{dirs && *dirs ? dirs : "/usr/local/share:/usr/share"};
        for (std::string dir; std::getline(list, dir, ':');) {
            if (!dir.empty())
                all.emplace_back(fs::path{dir} / "applications");
        }
        return all;
    }

    // About 5 ms for 300 files, once at the start and again only after a program was installed.
    void CNames::read() {
        m_known.clear();
        m_answers.clear();
        m_folders.clear();

        const char* lang = std::getenv("LANGUAGE");
        for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
            if (!lang || !*lang)
                lang = std::getenv(name);
        }
        m_language = lang ? std::string{lang}.substr(0, std::string{lang}.find_first_of("_.@:")) : "";

        const auto      LOCAL = "Name[" + m_language + "]=";
        size_t          files = 0;
        std::error_code ec;
        for (const auto& folder : folders()) {
            m_folders[folder] = fs::last_write_time(folder, ec);
            for (auto it = fs::directory_iterator{folder, fs::directory_options::skip_permission_denied, ec}; !ec && it != fs::directory_iterator{}; it.increment(ec)) {
                if (it->path().extension() != ".desktop")
                    continue;
                if (++files > MAX_FILES)
                    return;

                std::istringstream file{beginning(it->path())};
                std::string        name, local, wmClass;
                bool               inside = false;
                for (std::string line; std::getline(file, line);) {
                    if (line.starts_with('[')) {
                        if (inside)
                            break;
                        inside = line.starts_with("[Desktop Entry]");
                    } else if (!inside)
                        continue;
                    else if (line.starts_with("Name="))
                        name = line.substr(5);
                    else if (!m_language.empty() && line.starts_with(LOCAL))
                        local = line.substr(LOCAL.size());
                    else if (line.starts_with("StartupWMClass="))
                        wmClass = line.substr(15);
                }
                if (!local.empty())
                    name = local;
                if (name.empty())
                    continue;
                // The first folder wins, as everywhere else.
                m_known.try_emplace(lower(it->path().stem().string()), name);
                if (!wmClass.empty())
                    m_known.try_emplace(lower(wmClass), name);
            }
            ec.clear();
        }
    }

    bool CNames::changed() {
        const auto NOW = std::chrono::steady_clock::now();
        if (NOW - m_lastLook < std::chrono::seconds{5})
            return false;
        m_lastLook = NOW;
        std::error_code ec;
        return m_folders.empty() || std::ranges::any_of(m_folders, [&](const auto& f) { return fs::last_write_time(f.first, ec) != f.second; });
    }

    std::string CNames::of(const std::string& appID) {
        if (appID.empty() || appID.size() > MAX_ID)
            return appID.substr(0, MAX_ID);
        if (const auto IT = m_answers.find(appID); IT != m_answers.end())
            return IT->second;

        const auto KEY = lower(appID);
        if (!m_known.contains(KEY) && changed())
            read();
        if (m_answers.size() >= MAX_ANSWERS)
            m_answers.clear();

        if (const auto IT = m_known.find(KEY); IT != m_known.end())
            return m_answers[appID] = IT->second;

        // Unknown. A web program is called after its address, others after the last part of their id.
        std::string name = appID;
        if (const auto ADDRESS = webAddress(appID); !ADDRESS.empty())
            name = ADDRESS;
        else if (const auto DOT = name.find_last_of('.'); std::ranges::count(name, '.') >= 2 && DOT + 1 < name.size())
            name = name.substr(DOT + 1);
        return m_answers[appID] = name;
    }
}
