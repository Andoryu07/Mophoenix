// Plays every game in a folder for a while and writes a page that shows which
// ones have problems.
//   mpncheck FOLDER_OR_FILE [--out REPORT] [--seconds N] [--device N] [--jobs N]
// Takes the same files as the program: .mpn, .zip, .sis and .cab.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <random>
#include <set>
#include <thread>

#include "report.h"
#include "version.h"

using namespace mpx;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    std::string out = "report";
    CheckOptions options;
    unsigned jobs = std::max(1u, std::thread::hardware_concurrency() / 2);
    for (int i = 2; i + 1 < argc; i += 2) {
        const std::string k = argv[i], v = argv[i + 1];
        if (k == "--out") out = fs::path(v).u8string();
        else if (k == "--seconds") options.length = u32(clampv(std::atoi(v.c_str()), 5, 3600)) * 1000;
        else if (k == "--device") options.device = std::atoi(v.c_str());
        else if (k == "--jobs") jobs = unsigned(clampv(std::atoi(v.c_str()), 1, 64));
        else argc = 0;
    }
    if (argc < 2 || argc % 2) return std::cerr << "Usage: mpncheck FOLDER_OR_FILE [--out REPORT] [--seconds N] [--device N] [--jobs N]\n", 2;

    std::vector<fs::path> files;
    std::error_code ec;
    const fs::path from = argv[1];
    if (fs::is_directory(from, ec)) {
        for (fs::recursive_directory_iterator it(from, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            std::string e = it->path().extension().string();
            for (char& c : e) c = char(c >= 'A' && c <= 'Z' ? c + 32 : c);
            if (it->is_regular_file(ec) && (e == ".mpn" || e == ".zip" || e == ".sis" || e == ".cab")) files.push_back(it->path());
        }
    } else if (fs::exists(from, ec)) {
        files.push_back(from);
    }
    if (files.empty()) return std::cerr << "No games there\n", 2;
    std::sort(files.begin(), files.end());

    // The originals are only read; copies are unpacked here.
    const fs::path work = fs::temp_directory_path() / ("mpncheck-" + std::to_string(std::random_device()()));
    std::mutex lock;
    std::vector<Check> checks;
    std::set<std::string> seen;
    std::atomic<size_t> next{0};
    auto worker = [&] {
        for (size_t i; (i = next++) < files.size();) {
            const std::string name = files[i].filename().u8string();
            std::vector<Check> found;
            try {
                Library library((work / std::to_string(i)).u8string());
                library.add(files[i].u8string());
                for (const Game& g : library.games()) {
                    {
                        std::lock_guard<std::mutex> l(lock);
                        if (!seen.insert(g.id).second) continue; // the same game again
                        std::cout << "Playing " << g.title << " (" << name << ")" << std::endl; // the last one, if this program itself crashes
                    }
                    found.push_back(checkGame(library, g, options));
                    if (g.file != name) found.back().file = name + ": " + g.file;
                }
            } catch (const std::exception& e) {
                Check c;
                c.verdict = Check::Bad, c.title = c.file = name, c.remarks = {e.what()};
                found.push_back(c);
            }
            std::lock_guard<std::mutex> l(lock);
            for (Check& c : found) checks.push_back(std::move(c));
        }
    };
    std::vector<std::thread> threads;
    for (unsigned i = 0; i < std::min<size_t>(jobs, files.size()); i++) threads.emplace_back(worker);
    for (std::thread& t : threads) t.join();
    fs::remove_all(work, ec);

    std::sort(checks.begin(), checks.end(), [](const Check& a, const Check& b) { return a.file < b.file; });
    static const char* const names[] = {"plays ", "unsure", "BROKEN"};
    bool bad = false;
    std::cout << "\n";
    for (const Check& c : checks) {
        std::cout << names[c.verdict] << "  " << c.title << "  (" << c.file << ")\n";
        for (const std::string& r : c.remarks) std::cout << "          " << r << "\n";
        bad |= c.verdict == Check::Bad;
    }
    if (!writeChecks(out, checks, MPX_VERSION)) return std::cerr << "The report could not be written\n", 2;
    std::cout << "\n" << checks.size() << " games. Open " << out << "/index.html to see them.\n";
    return bad;
}
