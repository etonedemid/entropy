// Pictures and videos made smaller for sharing. magick and ffmpeg do the work.
#include "picks.hpp"

namespace picks {
namespace {

constexpr std::string_view usage = R"(Usage:
  entropy transcode [--path path] [input] [format] [resolution]

With no input, pick a picture or video from ~/Pictures and ~/Videos,
or only from --path when provided. Then pick the output format and resolution.

Options:
  --path path  Limit interactive fuzzy file selection to this path

Formats:
  Pictures: jpg, png
  Videos: mp4, gif

Resolutions:
  Pictures: high, medium, low
  Videos: 4k, 1080p, 720p
)";

struct Stop {
    int code;
};
// $(...) under `set -e`: a failure ends it all with that code.
std::string ask(const List &words) {
    const Said answer = said(words, {}, false, a_day);
    if (answer.code) throw Stop{answer.code};
    return answer.text;
}
void must(const List &words) {
    if (const int code = pass(words)) throw Stop{code};
}
std::string choose(const std::string &title, const List &options) { return ask(picks::with({"entropy-menu-select", title}, options)); }

void picture(const std::string &input, const std::string &format, const std::string &size, const std::string &output) {
    const std::string resize = size == "high" ? "3160x>" : size == "medium" ? "2160x>" : size == "low" ? "1080x>" : "";
    if (resize.empty()) { note("Invalid picture resolution: " + size); throw Stop{1}; }
    if (format == "jpg") return must({"magick", input, "-resize", resize, "-quality", "85", "-strip", output});
    if (format == "png")
        return must({"magick", input, "-resize", resize, "-strip", "-define", "png:compression-filter=5", "-define", "png:compression-level=9",
                     "-define", "png:compression-strategy=1", "-define", "png:exclude-chunk=all", output});
    note("Invalid picture format: " + format);
    throw Stop{1};
}

void video(const std::string &input, const std::string &format, const std::string &size, const std::string &output) {
    const std::string scale = size == "4k" ? "scale=-2:2160" : size == "1080p" ? "scale=-2:1080" : size == "720p" ? "scale=-2:720" : "";
    if (scale.empty()) { note("Invalid video resolution: " + size); throw Stop{1}; }
    if (format == "mp4")
        return must({"ffmpeg", "-i", input, "-vf", scale, "-c:v", size == "4k" ? "libx265" : "libx264", "-preset", size == "4k" ? "slow" : "fast",
                     "-crf", size == "4k" ? "24" : "23", "-c:a", "aac", "-b:a", "192k", "-movflags", "+faststart", output});
    if (format == "gif") return must({"ffmpeg", "-i", input, "-vf", "fps=10," + scale + ":flags=lanczos,split[s0][s1];[s0]palettegen[p];[s1][p]paletteuse", output});
    note("Invalid video format: " + format);
    throw Stop{1};
}

// The file on the clipboard, as a file manager puts it there.
void copy_to_clipboard(const std::string &output) {
    std::string uri = "file://";
    for (char c : entropy::real_path(output)) {
        if (c == '/' || (entropy::is_word(c)) || c == '-' || c == '.' || c == '~') uri += c;
        else {
            const auto byte = static_cast<unsigned char>(c);
            constexpr std::string_view digits = "0123456789ABCDEF";
            ((uri += '%') += digits[byte >> 4U]) += digits[byte & 15U];
        }
    }
    const auto done = entropy::run({.words = {"wl-copy", "--type", "text/uri-list"}, .time = seconds(10), .input = uri + "\n", .complain = true});
    if (!done || done->code) throw Stop{done ? done->code : 1};
}

int convert(Words words) {
    std::string search;
    List positional;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string &word = words[i];
        if (word == "--path") {
            if (++i == words.size()) { note("Missing value for --path"); return 2; }
            search = words[i];
        } else if (word == "--help" || word == "-h") {
            print(usage);
            return 0;
        } else if (word == "--") {
            positional.insert(positional.end(), words.begin() + static_cast<std::ptrdiff_t>(i) + 1, words.end());
            break;
        } else if (word.starts_with("--")) {
            note("Unknown option: " + word);
            (void)entropy::write_all(2, usage, "a note");
            return 2;
        } else positional.push_back(word);
    }
    positional.resize(3);
    std::string input = positional[0], format = positional[1], resolution = positional[2];
    if (search.empty()) search = in_home("Pictures") + ":" + in_home("Videos");
    if (input.empty()) input = ask({"entropy-menu-file", phrase("transcode.pickInput"), search, "jpg jpeg png webp gif heic avif mp4 mov m4v mkv webm avi"});
    if (input.empty()) return 1;
    if (!entropy::is_file(input)) { note("File not found: " + input); return 1; }

    const std::string mime = said({"file", "-b", "--mime-type", input}).text;
    const bool moving = mime.starts_with("video/");
    if (!moving && !mime.starts_with("image/")) { note("Unsupported file type: " + mime); return 1; }
    if (format.empty()) format = choose(phrase("transcode.selectFormat"), moving ? List{"mp4", "gif"} : List{"jpg", "png"});
    // The qualities of pictures are words, shown in the language and turned back.
    const std::string high = phrase("transcode.qualityHigh"), medium = phrase("transcode.qualityMedium"), low = phrase("transcode.qualityLow");
    if (resolution.empty()) {
        if (moving) resolution = choose(phrase("transcode.selectResolution"), {"4k", "1080p", "720p"});
        else {
            const std::string choice = choose(phrase("transcode.selectResolution"), {high, medium, low});
            resolution = choice == high ? "high" : choice == medium ? "medium" : choice == low ? "low" : "";
        }
    }
    // dirname and basename of it
    const std::size_t slash = input.rfind('/');
    const std::string folder = slash == std::string::npos ? "." : slash == 0 ? "/" : input.substr(0, slash), base = input.substr(slash + 1);
    const std::string stem = base.substr(0, base.rfind('.')), output = folder + "/" + stem + "-" + resolution + "." + format;
    const std::string label = resolution == "high" ? high : resolution == "medium" ? medium : resolution == "low" ? low : resolution;

    if (moving) {
        must({"entropy-notification-send", "-g", "\uf03d", phrase("transcode.working"), phrase("transcode.workingBody", {base, format, resolution})});
        video(input, format, resolution, output);
    } else picture(input, format, resolution, output);
    copy_to_clipboard(output);
    must({"entropy-notification-send", "-g", moving ? "\uf03d" : "\uf03e", phrase("transcode.done", {moving ? resolution : label, format}), phrase("transcode.saved")});
    return 0;
}

}

int transcode(Words words) {
    try {
        return convert(words);
    } catch (const Stop &stop) {
        return stop.code;
    }
}

}
