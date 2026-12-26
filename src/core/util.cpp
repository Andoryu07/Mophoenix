#include "util.h"

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace mpx {

static fs::path toPath(const std::string& utf8) {
#ifdef _WIN32
    std::wstring w;
    for (u32 cp : decodeUtf8(utf8)) {
        if (cp >= 0x10000) {
            cp -= 0x10000;
            w += wchar_t(0xD800 + (cp >> 10));
            w += wchar_t(0xDC00 + (cp & 0x3FF));
        } else {
            w += wchar_t(cp);
        }
    }
    return fs::path(w);
#else
    return fs::path(utf8);
#endif
}

bool readFile(const std::string& path, Bytes& out) {
    std::ifstream f(toPath(path), std::ios::binary | std::ios::ate);
    if (!f) return false;
    std::streamoff n = f.tellg();
    if (n < 0) return false;
    out.resize(size_t(n));
    f.seekg(0);
    if (n) f.read(reinterpret_cast<char*>(out.data()), n);
    return bool(f);
}

bool writeFile(const std::string& path, const u8* data, size_t size) {
    // Write next to the target and rename, so a crash never leaves half a save.
    fs::path target = toPath(path), tmp = target;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        if (size) f.write(reinterpret_cast<const char*>(data), std::streamsize(size));
        if (!f.flush()) return false;
    }
    std::error_code ec;
    fs::rename(tmp, target, ec);
    if (ec) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool fileExists(const std::string& path) {
    std::error_code ec;
    return fs::is_regular_file(toPath(path), ec);
}

bool makeDirs(const std::string& path) {
    std::error_code ec;
    fs::create_directories(toPath(path), ec);
    return fs::is_directory(toPath(path), ec);
}

std::string safeFileName(const std::string& name) {
    std::string out;
    for (char c : name) {
        u8 b = u8(c);
        bool ok = b >= 0x80 || (b >= '0' && b <= '9') || (b >= 'A' && b <= 'Z') || (b >= 'a' && b <= 'z') ||
                  c == '-' || c == '_' || c == '.' || c == ' ';
        out += ok ? c : '_';
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    size_t lead = out.find_first_not_of(" .");
    out = lead == std::string::npos ? "" : out.substr(lead);
    return out.empty() ? "unnamed" : out;
}

void appendUtf8(std::string& s, u32 cp) {
    if (cp < 0x80) {
        s += char(cp);
    } else if (cp < 0x800) {
        s += char(0xC0 | (cp >> 6));
        s += char(0x80 | (cp & 63));
    } else if (cp < 0x10000) {
        s += char(0xE0 | (cp >> 12));
        s += char(0x80 | ((cp >> 6) & 63));
        s += char(0x80 | (cp & 63));
    } else {
        s += char(0xF0 | (cp >> 18));
        s += char(0x80 | ((cp >> 12) & 63));
        s += char(0x80 | ((cp >> 6) & 63));
        s += char(0x80 | (cp & 63));
    }
}

std::vector<u32> decodeUtf8(const std::string& s) {
    std::vector<u32> out;
    for (size_t i = 0; i < s.size();) {
        u8 b = u8(s[i]);
        int extra = b < 0x80 ? 0 : (b >> 5) == 6 ? 1 : (b >> 4) == 14 ? 2 : (b >> 3) == 30 ? 3 : -1;
        if (extra < 0 || i + extra >= s.size()) {
            out.push_back(0xFFFD);
            i++;
            continue;
        }
        u32 cp = extra == 0 ? b : b & (0x3F >> extra);
        bool ok = true;
        for (int k = 1; k <= extra; k++) {
            u8 c = u8(s[i + k]);
            if ((c & 0xC0) != 0x80) ok = false;
            cp = (cp << 6) | (c & 63);
        }
        out.push_back(ok ? cp : 0xFFFD);
        i += ok ? extra + 1 : 1;
    }
    return out;
}

} // namespace mpx
