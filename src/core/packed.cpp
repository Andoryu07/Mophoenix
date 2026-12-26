#include "packed.h"

#include <algorithm>

#include "compress.h"
#include "vmgp.h"

namespace mpx {

namespace {
constexpr size_t kHeader = 40;
constexpr u64 kMaxSize = 64u << 20;

struct Params {
    int length = 0, offset = 0;
};

struct Stream {
    Bytes out;
    size_t next = 0; // first byte after the packed data
    Params params;
    int oddities = 0;
};

size_t align4(size_t v) { return (v + 3) & ~size_t(3); }

// A stream without checksum counts only if it fills `want` bytes exactly and
// uses up its input, give or take the padding.
bool decodeExactly(const u8* body, size_t size, Params p, size_t want, Stream& s) {
    LzHeader h;
    h.maxLengthBits = u8(p.length);
    h.offsetBits = u8(p.offset);
    h.unpackedSize = u32(want);
    size_t used = 0;
    if (!lzDecode(h, body, size, s.out, used, &s.oddities) || size - used >= 4) return false;
    s.oddities += int(size - used);
    return true;
}

bool validParams(u32 length, u32 offset) { return length >= 1 && length <= 15 && offset >= 1 && offset <= 16; }

bool withHeader(const Bytes& f, size_t at, size_t end, const std::vector<size_t>& wants, Stream& s) {
    LzHeader h;
    if (at >= end || !lzReadHeader(&f[at], end - at, h)) return false;
    size_t body = at + kLzHeaderSize, used = 0;
    if (h.packedSize > end - body || std::find(wants.begin(), wants.end(), h.unpackedSize) == wants.end()) return false;
    if (!lzDecode(h, &f[body], h.packedSize, s.out, used) || lzChecksum(s.out) != h.checksum) return false;
    s.next = body + h.packedSize;
    s.params = {h.maxLengthBits, h.offsetBits};
    return true;
}

// Reads one packed part that unpacks to one of the sizes in `wants`.
bool readStream(const Bytes& f, size_t at, size_t end, const std::vector<size_t>& wants, const Params* before, Stream& s) {
    if (at + 8 > end) return false;
    if (withHeader(f, at, end, wants, s) || withHeader(f, at + 4, end, wants, s)) return true;

    auto attempt = [&](size_t body, size_t size, Params p, size_t want) {
        if (size == 0 || body > end || size > end - body || !decodeExactly(&f[body], size, p, want, s)) return false;
        s.next = body + size;
        s.params = p;
        return true;
    };
    const u32 first = rd32(&f[at]), second = rd32(&f[at + 4]);
    for (size_t want : wants) {
        // Settings next to the size, as in packed songs.
        if (validParams(first & 0xFFFF, first >> 16) && attempt(at + 8, second, {int(first & 0xFFFF), int(first >> 16)}, want)) return true;
        if (validParams(second & 0xFFFF, second >> 16) && attempt(at + 8, first, {int(second & 0xFFFF), int(second >> 16)}, want)) return true;
        // Only a size: find the settings. Wrong ones mostly break off within a
        // few bytes, but can get to the end when they differ in rare cases only.
        Stream best;
        bool any = false, ambiguous = false;
        for (int length = 1; length <= 15; length++)
            for (int offset = 1; offset <= 16; offset++) {
                if (!attempt(at + 4, first, {length, offset}, want)) continue;
                const bool preferred = before && before->length == length && before->offset == offset;
                if (!any || s.oddities < best.oddities) ambiguous = false;
                else if (s.oddities > best.oddities || s.out == best.out) continue;
                else if (!preferred) { ambiguous = true; continue; }
                else ambiguous = false;
                best = s;
                any = true;
                if (preferred) best.oddities--; // wins a tie
            }
        if (any && !ambiguous) {
            s = std::move(best);
            return true;
        }
    }
    return false;
}

// The file with the packed code that starts at `at` deciphered.
bool decipher(const Bytes& f, size_t at, size_t end, const u32 key[4], bool plainSize, bool roundUp, Bytes& out) {
    if (at + 12 > end) return false;
    auto word = [&](size_t i) { return decryptWord(rd32(&f[at + i * 4]), key); };
    u64 size = plainSize ? rd32(&f[at]) : word(0);
    if ((size & 0xFFFF) == 0x5A4C) size = u64(word(2)) + kLzHeaderSize - 4;
    if (size > end - at - 4) return false;
    u64 words = (roundUp ? size + 3 : size) / 4 + 1;
    if (at + words * 4 > end) return false;
    out = f;
    for (size_t i = plainSize ? 1 : 0; i < words; i++) wr32(&out[at + i * 4], word(i));
    return true;
}

const u8* findMeta(const Bytes& f, size_t tail, size_t& size) {
    const u64 resSize = rd32(&f[24]);
    for (u64 p = tail; p + 4 <= tail + resSize; p += 4) {
        u64 v = rd32(&f[size_t(p)]);
        if (v == 0) break;
        if (v + 8 <= resSize && std::memcmp(&f[size_t(tail + v)], "META", 4) == 0) {
            size = size_t(resSize - v);
            return &f[size_t(tail + v)];
        }
    }
    return nullptr;
}

// The data follows the code, packed on its own or not at all.
bool readData(const Bytes& f, const Stream& code, size_t tail, size_t dataSize, Bytes& data) {
    auto reachesTail = [&](size_t end) { return end <= tail && tail - end < 4; };
    for (size_t at : {code.next, align4(code.next)}) {
        if (dataSize == 0) {
            data.clear();
            if (reachesTail(at)) return true;
            if (at + 4 > tail) continue;
            // There may be a packed part with nothing in it.
            Stream s;
            if (rd32(&f[at]) == 0 && reachesTail(at + 4)) return true;
            if ((withHeader(f, at, tail, {0}, s) || withHeader(f, at + 4, tail, {0}, s)) && reachesTail(s.next)) return true;
            continue;
        }
        Stream s;
        if (readStream(f, at, tail, {dataSize}, &code.params, s) && reachesTail(s.next)) {
            data = std::move(s.out);
            return true;
        }
    }
    for (size_t at : {code.next, align4(code.next)})
        if (at + dataSize == tail) {
            data.assign(f.begin() + at, f.begin() + tail);
            return true;
        }
    return false;
}
} // namespace

bool plausibleTail(const Bytes& f, u64 at) {
    const u64 resSize = rd32(&f[24]), poolCount = rd32(&f[32]), names = rd32(&f[36]);
    if (at < kHeader || at + resSize + poolCount * 8 + names > f.size()) return false;
    u32 last = 4;
    for (u64 p = 0; p + 4 <= resSize; p += 4) {
        u32 v = rd32(&f[size_t(at + p)]);
        if (v == 0) break;
        if (v < last || v > resSize) return false;
        last = v;
    }
    for (u64 i = 0; i < poolCount; i++)
        if ((f[size_t(at + resSize + i * 8)] & 15) > u8(PoolType::SymbolAdd)) return false;
    return true;
}

bool unpackGame(const Bytes& f, UnpackedGame& game) {
    const u64 codeSize = rd32(&f[12]), dataSize = rd32(&f[16]), packedEnd = rd32(&f[28]);
    const u64 names = rd32(&f[36]), rest = u64(rd32(&f[24])) + u64(rd32(&f[32])) * 8;
    if (codeSize == 0 || codeSize + dataSize > kMaxSize) return false;

    std::vector<u64> tails;
    if (packedEnd) tails = {packedEnd, packedEnd + kHeader};
    for (u64 n : {names, (names + 3) & ~u64(3)})
        if (rest + n < f.size()) tails.push_back(f.size() - rest - n);

    const std::vector<size_t> wants = {size_t(codeSize + dataSize), size_t(codeSize)};
    int oddities = 0;
    auto read = [&](const Bytes& codeView, size_t tail) {
        Stream s;
        if (!readStream(codeView, kHeader, tail, wants, nullptr, s)) return false;
        if (dataSize && s.out.size() == codeSize + dataSize) { // both in one
            if (s.next > tail || tail - s.next >= 4) return false;
            game.data.assign(s.out.begin() + size_t(codeSize), s.out.end());
            s.out.resize(size_t(codeSize));
        } else if (!readData(f, s, tail, size_t(dataSize), game.data)) {
            return false;
        }
        game.code = std::move(s.out);
        game.resources = tail;
        oddities = s.oddities;
        return true;
    };

    for (size_t i = 0; i < tails.size(); i++) {
        if (std::find(tails.begin(), tails.begin() + i, tails[i]) != tails.begin() + i || !plausibleTail(f, tails[i])) continue;
        const size_t tail = size_t(tails[i]);
        game.decrypted = false;
        if (read(f, tail)) return true;
        size_t metaSize = 0;
        u32 key[4];
        const u8* meta = findMeta(f, tail, metaSize);
        if (!meta || !gameKey(meta, metaSize, key)) continue;
        // Whether the last odd bytes are enciphered is not known either. Without
        // a checksum both readings may unpack, but only one looks right.
        Bytes view;
        UnpackedGame best;
        int fewest = 0;
        bool any = false, ambiguous = false;
        for (bool plainSize : {true, false})
            for (bool roundUp : {false, true}) {
                if (!decipher(f, kHeader, tail, key, plainSize, roundUp, view) || !read(view, tail)) continue;
                if (any && oddities == fewest && (game.code != best.code || game.data != best.data)) ambiguous = true;
                if (any && oddities >= fewest) continue;
                best = std::move(game);
                fewest = oddities;
                any = true;
                ambiguous = false;
            }
        if (any && !ambiguous) {
            game = std::move(best);
            game.decrypted = true;
            return true;
        }
    }
    return false;
}

} // namespace mpx
