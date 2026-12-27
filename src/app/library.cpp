#include "library.h"

#include <algorithm>
#include <filesystem>
#include <functional>

#include "compress.h"
#include "installer.h"
#include "machine.h"
#include "vmgp.h"

namespace mpx {

namespace fs = std::filesystem;

static std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

static bool hasExtension(const std::string& name, const char* ext) {
    size_t n = std::strlen(ext);
    return name.size() > n && lower(name.substr(name.size() - n)) == ext;
}

static std::string baseName(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

static std::string idOf(const Bytes& data) {
    u64 h = 14695981039346656037ull;
    for (u8 b : data) h = (h ^ b) * 1099511628211ull;
    char s[17];
    std::snprintf(s, sizeof s, "%016llx", static_cast<unsigned long long>(h));
    return s;
}

// "Some_Game_[v1.0]_[T610].mpn" -> "Some Game"
static std::string titleFromFile(const std::string& file) {
    std::string s;
    int depth = 0;
    for (char c : file.substr(0, file.find_last_of('.'))) {
        if (c == '[' || c == '(') depth++;
        else if ((c == ']' || c == ')') && depth) depth--;
        else if (!depth) s += c == '_' ? ' ' : c;
    }
    std::string out;
    for (char c : s)
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? file : out;
}

Library::Library(std::string root) : root_(std::move(root)) {
    for (const char* d : {"/games", "/saves", "/states", "/pictures", "/screenshots", "/reports"}) makeDirs(root_ + d);
    refresh();
}

const Game* Library::find(const std::string& id) const {
    for (const Game& g : games_)
        if (g.id == id) return &g;
    return nullptr;
}

void Library::refresh() {
    games_.clear();
    std::error_code ec;
    for (fs::directory_iterator it(fs::u8path(gamesDir()), ec), end; !ec && it != end; it.increment(ec)) {
        Game g;
        g.path = it->path().u8string();
        g.file = it->path().filename().u8string();
        Bytes data;
        if (!hasExtension(g.file, ".mpn") || !readFile(g.path, data)) continue;
        g.id = idOf(data);
        if (find(g.id)) continue;
        try {
            Executable exe(std::move(data));
            g.title = exe.info.title;
            g.uses3D = exe.info.uses3D;
            g.device = guessDevice(g.file, exe.info);
        } catch (const Error&) {
            continue;
        }
        g.version = titleFromFile(g.file);
        if (g.title.empty()) g.title = g.version;
        games_.push_back(std::move(g));
    }
    std::sort(games_.begin(), games_.end(), [](const Game& a, const Game& b) {
        std::string x = lower(a.title), y = lower(b.title);
        return x != y ? x < y : a.file < b.file;
    });
}

std::string Library::addFile(const std::string& name, const Bytes& data) {
    Executable check(data); // throws when it is not a playable game
    const std::string id = idOf(data);
    if (find(id)) return id;
    std::string file = safeFileName(baseName(name));
    if (!hasExtension(file, ".mpn")) file += ".mpn";
    const std::string stem = file.substr(0, file.size() - 4);
    for (int n = 2; fileExists(gamesDir() + "/" + file); n++) file = stem + " (" + std::to_string(n) + ").mpn";
    if (!writeFile(gamesDir() + "/" + file, data.data(), data.size())) throw Error("The game could not be copied into the library.");
    refresh();
    return id;
}

std::string Library::add(const std::string& path) {
    Bytes data;
    if (!readFile(path, data)) throw Error("Cannot read " + baseName(path));
    // Games may have a companion file with their data.
    auto keep = [&](const std::string& name, const Bytes& b) {
        std::string to = gamesDir() + "/" + safeFileName(baseName(name));
        if (!fileExists(to)) writeFile(to, b.data(), b.size());
    };
    if (isVmgp(data)) {
        std::string id = addFile(path, data);
        Bytes extra;
        std::string companion = path.substr(0, path.find_last_of('.')) + ".mpc";
        if (readFile(companion, extra)) keep(companion, extra);
        return id;
    }
    auto isZip = [](const Bytes& b) { return b.size() >= 4 && std::memcmp(b.data(), "PK", 2) == 0; };
    if (!isZip(data) && !isSis(data) && !isCab(data))
        throw Error(baseName(path) + " is not a mophun game. Choose a .mpn file, or a .sis, .cab or .zip with one inside.");

    // Installers may be in an archive, or in another installer.
    std::string first, problem;
    std::function<void(const Bytes&, int)> open;
    auto take = [&](const std::string& name, const Bytes& b, int depth) {
        if (isVmgp(b)) {
            const std::string id = addFile(name, b);
            if (first.empty()) first = id;
        } else if (hasExtension(name, ".mpn")) {
            throw Error("This is not a mophun game.");
        } else if (hasExtension(name, ".mpc")) {
            keep(name, b);
        } else if ((isSis(b) || isCab(b)) && depth < 3) {
            open(b, depth + 1);
        }
    };
    auto attempt = [&](const std::string& name, const std::function<void()>& f) {
        try {
            f();
        } catch (const Error& err) {
            problem = baseName(name) + ": " + err.what();
        }
    };
    open = [&](const Bytes& b, int depth) {
        if (isZip(b)) {
            for (const ZipEntry& e : zipList(b))
                for (const char* ext : {".mpn", ".mpc", ".sis", ".cab"})
                    if (hasExtension(e.name, ext)) attempt(e.name, [&] { take(e.name, zipExtract(b, e), depth); });
        } else {
            for (const InstalledFile& f : isSis(b) ? sisFiles(b) : cabFiles(b)) attempt(f.name, [&] { take(f.name, f.data, depth); });
        }
    };
    open(data, 0);
    if (first.empty()) throw Error(problem.empty() ? "There is no mophun game in " + baseName(path) : problem);
    return first;
}

void Library::remove(const std::string& id) {
    if (const Game* g = find(id)) {
        std::error_code ec;
        fs::remove(fs::u8path(g->path), ec);
        if (ec) throw Error("The game could not be removed.");
    }
    refresh();
}

void Library::storePicture(const Game& g, const Picture& p) const {
    Archive ar(false);
    Picture copy = p;
    ar.io(copy.width);
    ar.io(copy.height);
    ar.vec(copy.pixels);
    Bytes b = ar.take();
    writeFile(root_ + "/pictures/" + g.id + ".pic", b.data(), b.size());
}

bool Library::loadPicture(const Game& g, Picture& p) const {
    Bytes b;
    if (!readFile(root_ + "/pictures/" + g.id + ".pic", b)) return false;
    try {
        Archive ar(true, std::move(b));
        ar.io(p.width);
        ar.io(p.height);
        ar.vec(p.pixels);
    } catch (const Error&) {
        return false;
    }
    return p.width > 0 && p.height > 0 && p.width < 4096 && p.height < 4096 && p.pixels.size() == size_t(p.width) * size_t(p.height);
}

} // namespace mpx
