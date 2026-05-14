#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
static std::atomic_bool g_stop{false};

void handle_signal(int) {
    g_stop.store(true);
}

std::string to_lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

std::string strip_dot(std::string ext) {
    if (!ext.empty() && ext.front() == '.') {
        ext.erase(0, 1);
    }
    return ext;
}

bool matches_extension(const std::string& ext, const std::vector<std::string>& list) {
    return std::find(list.begin(), list.end(), ext) != list.end();
}

std::string json_escape(const std::string& text) {
    std::ostringstream out;
    for (unsigned char c : text) {
        switch (c) {
            case '\"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\b': out << "\\b"; break;
            case '\f': out << "\\f"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (c < 0x20) {
                    out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c) << std::dec;
                } else {
                    out << c;
                }
                break;
        }
    }
    return out.str();
}

std::string make_json(const std::vector<std::string>& audio,
                      const std::vector<std::string>& video,
                      const std::vector<std::string>& images) {
    auto write_array = [&](const std::vector<std::string>& items) {
        std::ostringstream out;
        out << "[";
        for (size_t i = 0; i < items.size(); ++i) {
            out << "\"" << json_escape(items[i]) << "\"";
            if (i + 1 < items.size()) {
                out << ", ";
            }
        }
        out << "]";
        return out.str();
    };

    std::ostringstream json;
    json << "{\n"
         << "  \"audio\": " << write_array(audio) << ",\n"
         << "  \"video\": " << write_array(video) << ",\n"
         << "  \"images\": " << write_array(images) << "\n"
         << "}\n";
    return json.str();
}

void scan_media(const fs::path& root,
                std::vector<std::string>& audio,
                std::vector<std::string>& video,
                std::vector<std::string>& images) {
    static const std::vector<std::string> audio_exts = {
        "mp3", "wav", "flac", "ogg", "aac", "m4a", "alac", "wma"
    };
    static const std::vector<std::string> video_exts = {
        "mp4", "mkv", "avi", "mov", "mpeg", "mpg", "m4v", "ts", "webm"
    };
    static const std::vector<std::string> image_exts = {
        "jpg", "jpeg", "png", "gif", "bmp", "tiff", "webp"
    };

    for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied)) {
        if (g_stop.load()) {
            break;
        }

        try {
            if (!entry.is_regular_file()) {
                continue;
            }

            std::string ext = to_lower(strip_dot(entry.path().extension().string()));
            if (ext.empty()) {
                continue;
            }

            const std::string name = entry.path().filename().string();
            if (matches_extension(ext, audio_exts)) {
                audio.push_back(name);
            } else if (matches_extension(ext, video_exts)) {
                video.push_back(name);
            } else if (matches_extension(ext, image_exts)) {
                images.push_back(name);
            }
        } catch (const fs::filesystem_error&) {
            continue;
        }
    }
}

void print_usage(const std::string& program_name) {
    std::cout << "Usage: " << program_name << " [--path <directory>] [--interval <seconds>]" << std::endl;
    std::cout << "  --path <directory>   Directory to scan (default: $HOME)" << std::endl;
    std::cout << "  --interval <seconds> Scan interval in seconds (default: 60)" << std::endl;
    std::cout << "  --help               Show this help message" << std::endl;
}

int main(int argc, char* argv[]) {
    const char* home_dir = std::getenv("HOME");
    if (home_dir == nullptr) {
        std::cerr << "ERROR: HOME environment variable is not set." << std::endl;
        return 1;
    }

    fs::path scan_root = home_dir;
    int interval_seconds = 60;

    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "--help") {
            print_usage(argv[0]);
            return 0;
        }
        if (arg == "--path" && i + 1 < argc) {
            scan_root = fs::path(argv[++i]);
            continue;
        }
        if (arg == "--interval" && i + 1 < argc) {
            try {
                interval_seconds = std::stoi(argv[++i]);
            } catch (...) {
                std::cerr << "ERROR: invalid interval value." << std::endl;
                return 1;
            }
            if (interval_seconds <= 0) {
                std::cerr << "ERROR: interval must be positive." << std::endl;
                return 1;
            }
            continue;
        }
        std::cerr << "Unknown argument: " << arg << std::endl;
        print_usage(argv[0]);
        return 1;
    }

    if (!fs::exists(scan_root) || !fs::is_directory(scan_root)) {
        std::cerr << "ERROR: scan path is not a directory: " << scan_root << std::endl;
        return 1;
    }

    fs::path output_path = fs::path(home_dir) / ".media_files";
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    std::cout << "Scanning " << scan_root << " every " << interval_seconds << " seconds." << std::endl;
    std::cout << "Output file: " << output_path << std::endl;

    while (!g_stop.load()) {
        std::vector<std::string> audio;
        std::vector<std::string> video;
        std::vector<std::string> images;

        scan_media(scan_root, audio, video, images);
        std::sort(audio.begin(), audio.end());
        std::sort(video.begin(), video.end());
        std::sort(images.begin(), images.end());

        std::string json = make_json(audio, video, images);
        std::ofstream output(output_path, std::ios::trunc);
        if (!output) {
            std::cerr << "ERROR: cannot write output file: " << output_path << std::endl;
            return 1;
        }
        output << json;
        output.close();

        std::cout << "Updated " << output_path << " (found " << audio.size() << " audio, " << video.size() << " video, " << images.size() << " images)." << std::endl;

        for (int second = 0; second < interval_seconds && !g_stop.load(); second++) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }

    std::cout << "Stopping." << std::endl;
    return 0;
}
