// The name a program calls itself, from its .desktop file: "Dolphin" for org.kde.dolphin.
#pragma once

#include "hypr.hpp"

namespace Entropy {
    class CNames {
      public:
        std::string of(const std::string& appID);

      private:
        void                                         read();
        bool                                         changed();

        std::unordered_map<std::string, std::string> m_known; // lowercase id or window class -> name
        std::unordered_map<std::string, std::string> m_answers;
        std::map<std::filesystem::path, std::filesystem::file_time_type> m_folders;
        std::string                                  m_language;
        std::chrono::steady_clock::time_point        m_lastLook = {};
    };

    inline CNames names;

    // The address in the id a browser gives a web program of its own, "www.youtube.com" for "brave-www.youtube.com__-Default".
    // Empty when it is no such id. The rule is ^[a-z-]+-([a-z0-9.-]+\.[a-z]+)__.*-[^-]+$ in either case; std::regex tries
    // again from every hyphen, and a program chooses its id.
    std::string_view webAddress(std::string_view id);
}
