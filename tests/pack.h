// A small compressor for making packed games in the tests.
#pragma once
#include <algorithm>
#include <functional>

#include "compress.h"

namespace mpx {

inline void push16(Bytes& b, u32 v) { b.push_back(u8(v)), b.push_back(u8(v >> 8)); }
inline void push32(Bytes& b, u32 v) { push16(b, v), push16(b, v >> 16); }
inline void append(Bytes& b, const Bytes& more) { b.insert(b.end(), more.begin(), more.end()); }

struct Packed {
    Bytes bits;
    int length, offset;
    Bytes original;
};

inline Packed pack(const Bytes& in, int lengthBits, int offsetBits) {
    Packed p{{}, lengthBits, offsetBits, in};
    int used = 8;
    auto put = [&](u32 v, int n) {
        while (n-- > 0) {
            if (used == 8) p.bits.push_back(0), used = 0;
            p.bits.back() |= u8(((v >> n) & 1) << (7 - used++));
        }
    };
    const size_t window = (size_t(1) << offsetBits) - 1, longest = size_t(1) + (size_t(1) << lengthBits);
    for (size_t at = 0; at < in.size();) {
        size_t best = 0, distance = 0;
        for (size_t from = at > window ? at - window : 0; from < at; from++) {
            size_t n = 0, limit = std::min({longest, in.size() - at, at - from}); // no overlap
            while (n < limit && in[from + n] == in[at + n]) n++;
            if (n >= best) best = n, distance = at - from;
        }
        if (best < 2 || (best == 2 && distance - 2 > 255)) {
            put(0, 1), put(in[at++], 8);
            continue;
        }
        put(1, 1);
        int n = 0;
        while ((2u << n) <= best - 1) n++;
        for (int i = 0; i < n; i++) put(1, 1);
        if (n < lengthBits) put(0, 1);
        put(u32(best - 1) - (1u << n), n);
        put(u32(distance - best), best == 2 ? 8 : offsetBits);
        at += best;
    }
    return p;
}

inline Bytes withLzHeader(const Packed& p) {
    Bytes b = {'L', 'Z', u8(p.length), u8(p.offset)};
    push32(b, u32(p.original.size()));
    push32(b, u32(p.bits.size()));
    push16(b, lzChecksum(p.original));
    push16(b, 4), push32(b, 0), push16(b, 1);
    append(b, p.bits);
    return b;
}
// What to leave unpacked.
enum Keep { KeepCode = 1, KeepData = 2, KeepPool = 4, KeepNames = 8 };

// Turns a plain game into a packed one. `cipher` may change the packed code.
inline Bytes packGame(const Bytes& plain, int keep = 0, const std::function<Bytes(Bytes)>& cipher = nullptr) {
    Bytes out(plain.begin(), plain.begin() + 40);
    size_t at = 40;
    auto take = [&](size_t size) {
        Bytes b(plain.begin() + at, plain.begin() + at + size);
        at += size;
        return b;
    };
    auto part = [&](Bytes b, bool kept, int lengthBits, int offsetBits) {
        Bytes p;
        if (b.empty()) return p;
        const Bytes body = kept ? b : withLzHeader(pack(b, lengthBits, offsetBits));
        push32(p, kept ? 0 : u32(body.size()));
        append(p, body);
        return p;
    };
    Bytes code = part(take(rd32(&plain[12])), keep & KeepCode, 6, 11);
    append(out, cipher ? cipher(code) : code);
    append(out, part(take(rd32(&plain[16])), keep & KeepData, 5, 10));
    out[11] |= 0x80;
    wr32(&out[28], u32(out.size()));
    append(out, take(rd32(&plain[24])));
    append(out, part(take(rd32(&plain[32]) * 8), keep & KeepPool, 4, 9));
    Bytes names = take(rd32(&plain[36]));
    while (names.size() % 4) names.push_back(0);
    append(out, part(names, keep & KeepNames, 3, 8));
    return out;
}

} // namespace mpx
