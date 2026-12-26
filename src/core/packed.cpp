#include "packed.h"

#include "compress.h"
#include "vmgp.h"

namespace mpx {

// Code, data, pool and names are packed one by one; the resources lie between
// data and pool as they are. A packed part is its size, an LZ header and the
// data. Size 0 means that the part follows unpacked, and parts that would be
// empty are left out. The header of the file gives the unpacked sizes, and at
// 28 the place where the packed data section ends.

namespace {
constexpr size_t kHeader = 40;
constexpr u64 kMaxSize = 64u << 20;

bool readPart(const Bytes& f, size_t& at, u64 unpackedSize, Bytes& out) {
    out.clear();
    if (unpackedSize == 0) return true;
    if (unpackedSize > kMaxSize || at > f.size() || f.size() - at < 4) return false;
    const u32 size = rd32(&f[at]);
    const size_t body = at + 4;
    if (size == 0) {
        if (unpackedSize > f.size() - body) return false;
        out.assign(f.begin() + body, f.begin() + body + size_t(unpackedSize));
        at = body + size_t(unpackedSize);
        return true;
    }
    LzHeader h;
    size_t used = 0;
    if (size > f.size() - body || !lzReadHeader(&f[body], size, h) || h.unpackedSize != unpackedSize) return false;
    if (!lzDecode(h, &f[body + kLzHeaderSize], size - kLzHeaderSize, out, used)) return false;
    if (h.checksum && h.checksum != lzChecksum(out)) return false;
    at = body + size;
    return true;
}

// The game's key is in its META resource.
bool findKey(const Bytes& f, size_t resources, u32 key[4]) {
    const u64 size = rd32(&f[24]);
    if (resources + size > f.size()) return false;
    for (u64 p = 0; p + 4 <= size; p += 4) {
        const u64 v = rd32(&f[size_t(resources + p)]);
        if (v == 0) break;
        if (v + 8 <= size && std::memcmp(&f[size_t(resources + v)], "META", 4) == 0)
            return gameKey(&f[size_t(resources + v)], size_t(size - v), key);
    }
    return false;
}

// Deciphers the packed code. Whether its size is enciphered as well is not
// known, so both are tried.
bool decipherCode(const Bytes& f, size_t end, const u32 key[4], bool plainSize, Bytes& out) {
    if (end > f.size() || end < kHeader + 8) return false;
    auto word = [&](size_t i) { return decryptWord(rd32(&f[kHeader + i * 4]), key); };
    const u64 size = plainSize ? rd32(&f[kHeader]) : word(0);
    const u64 words = size / 4 + 1; // odd bytes at the end stay as they are
    if (kHeader + words * 4 > end) return false;
    out = f;
    for (size_t i = plainSize ? 1 : 0; i < words; i++) wr32(&out[kHeader + i * 4], word(i));
    return true;
}
} // namespace

bool isPacked(const Bytes& f) { return (rd16(&f[10]) & 0x8000) != 0; }

bool unpackGame(const Bytes& f, UnpackedGame& g) {
    const u64 codeSize = rd32(&f[12]), dataSize = rd32(&f[16]);
    g.resources = rd32(&f[28]);
    auto codeAndData = [&](const Bytes& view) {
        size_t at = kHeader;
        return readPart(view, at, codeSize, g.code) && readPart(f, at, dataSize, g.data) && at == g.resources;
    };
    g.decrypted = false;
    if (!codeAndData(f)) {
        u32 key[4];
        Bytes view;
        if (!findKey(f, g.resources, key)) return false;
        for (bool plainSize : {true, false})
            if (!g.decrypted) g.decrypted = decipherCode(f, g.resources, key, plainSize, view) && codeAndData(view);
        if (!g.decrypted) return false;
    }
    const u64 pool = u64(g.resources) + rd32(&f[24]);
    if (pool > f.size()) return false;
    size_t at = size_t(pool);
    return readPart(f, at, u64(rd32(&f[32])) * 8, g.pool) && readPart(f, at, (u64(rd32(&f[36])) + 3) & ~u64(3), g.names);
}

} // namespace mpx
