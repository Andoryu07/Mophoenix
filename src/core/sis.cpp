#include <algorithm>

#include "compress.h"
#include "installer.h"

namespace mpx {

// The format used up to Symbian OS 9.0: a header that points to a list of
// records, which point to names and contents.

namespace {
constexpr u32 kUidSis = 0x10000419, kUidRelease6 = 0x10003A12, kUidSymbian9 = 0x10201A7A;
constexpr u32 kUnicode = 1, kNotCompressed = 8;
constexpr size_t kLargest = 64u << 20, kLargestTotal = 256u << 20;

[[noreturn]] void damaged() { throw Error("The .sis installer is damaged or incomplete."); }

struct Sis {
    const Bytes& f;

    u32 u16At(u64 at) const {
        if (at + 2 > f.size()) damaged();
        return rd16(&f[size_t(at)]);
    }
    u32 u32At(u64 at) const {
        if (at + 4 > f.size()) damaged();
        return rd32(&f[size_t(at)]);
    }
    std::string text(u64 at, u32 bytes, bool unicode) const {
        if (at + bytes > f.size()) damaged();
        std::string s;
        for (u32 i = 0; i + (unicode ? 1 : 0) < bytes; i += unicode ? 2 : 1) {
            const u32 c = unicode ? rd16(&f[size_t(at + i)]) : f[size_t(at + i)];
            if (c) appendUtf8(s, c);
        }
        return s;
    }
};

Bytes unzlib(const Bytes& f, u64 at, u32 unpackedSize) {
    if (at + 2 > f.size()) damaged();
    const u8* p = &f[size_t(at)];
    const size_t left = f.size() - size_t(at);
    if ((p[0] & 15) != 8 || (p[0] << 8 | p[1]) % 31 != 0 || (p[1] & 0x20)) damaged();
    Bytes out;
    const size_t used = 2 + inflateAppend(out, p + 2, left - 2, std::min<size_t>(unpackedSize, kLargest));
    u32 a = 1, b = 0;
    for (u8 v : out) a = (a + v) % 65521, b = (b + a) % 65521;
    if (left - used < 4 || out.size() != unpackedSize) damaged();
    const u8* sum = p + used;
    if ((u32(sum[0]) << 24 | u32(sum[1]) << 16 | u32(sum[2]) << 8 | sum[3]) != (b << 16 | a)) damaged();
    return out;
}
} // namespace

bool isSis(const Bytes& f) {
    return f.size() >= 68 && (rd32(&f[8]) == kUidSis || rd32(&f[0]) == kUidSymbian9);
}

std::vector<InstalledFile> sisFiles(const Bytes& f) {
    if (!isSis(f)) throw Error("This is not a .sis installer.");
    if (rd32(&f[0]) == kUidSymbian9)
        throw Error("This installer is for Symbian 9 or later, which is not supported.");
    const Sis s{f};
    const bool release6 = s.u32At(4) == kUidRelease6;
    const u32 languages = std::max(1u, s.u16At(18)), count = s.u16At(20), options = s.u16At(36);
    const u32 languageList = s.u32At(48);
    const bool compressed = release6 && !(options & kNotCompressed);

    // Files that differ by language: English if there is one, else the first.
    u32 language = 0;
    for (u32 i = languages; i-- > 0;) {
        const u32 code = languages > 1 ? s.u16At(u64(languageList) + i * 2) : 0;
        if (code == 1 || code == 10) language = i;
    }

    std::vector<InstalledFile> files;
    size_t total = 0;
    u64 at = s.u32At(52);
    for (u32 i = 0; i < count; i++) {
        const u32 record = s.u32At(at);
        if (record == 2) { // a choice for the user
            at += 8 + u64(s.u32At(at + 4)) * languages * 8 + 16;
            continue;
        }
        if (record == 3 || record == 4) { // a condition
            at += 8 + u64(s.u32At(at + 4));
            continue;
        }
        if (record == 5 || record == 6) {
            at += 4;
            continue;
        }
        if (record > 6) damaged();
        const u32 versions = record == 1 ? languages : 1, version = record == 1 ? language : 0;
        const u32 type = s.u32At(at + 4);
        const u64 sizes = at + 28, places = sizes + u64(versions) * 4, originals = places + u64(versions) * 4;
        const u32 size = s.u32At(sizes + version * 4), place = s.u32At(places + version * 4);
        const u32 nameAt = s.u32At(at + 20) ? 20 : 12; // files that are only shown have no target
        InstalledFile file;
        file.name = s.text(s.u32At(at + nameAt + 4), s.u32At(at + nameAt), options & kUnicode);
        const u32 original = release6 ? s.u32At(originals + version * 4) : size;
        at = release6 ? originals + u64(versions) * 4 + 8 : originals;

        if (type == 4 || size == 0) continue; // made by the program later
        if (original > kLargest || (total += std::max(size, original)) > kLargestTotal) throw Error("The .sis installer is too large.");
        if (u64(place) + size > f.size()) damaged();
        if (compressed) file.data = unzlib(f, place, original);
        else file.data.assign(f.begin() + place, f.begin() + place + size);
        files.push_back(std::move(file));
    }
    return files;
}

} // namespace mpx
