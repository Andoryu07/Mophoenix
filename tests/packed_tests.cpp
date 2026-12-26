// Packed games, made here from the demo game in every arrangement that the
// unpacker knows about.
#include <functional>

#include "asm.h"
#include "check.h"
#include "compress.h"
#include "demo.h"
#include "pack.h"
#include "packed.h"

using namespace mpx;

namespace {
Bytes headerOnly(const Packed& p) { return withLzHeader(p); }
Bytes sizeAndHeader(const Packed& p) { return withSize(withLzHeader(p)); }
Bytes sizeOnly(const Packed& p) { return withSize(p.bits); }
Bytes settingsAndSize(const Packed& p) {
    Bytes b;
    push16(b, u32(p.length)), push16(b, u32(p.offset));
    append(b, withSize(p.bits));
    return b;
}
using Wrap = Bytes (*)(const Packed&);
const Wrap kWraps[] = {headerOnly, sizeAndHeader, sizeOnly, settingsAndSize};

enum class Data { Packed, Plain, Together };
enum class End { Absolute, AfterHeader, Unknown }; // meaning of the field at 28

struct Source {
    Bytes file, code, data, rest;
};
Source split(const Bytes& file) {
    size_t code = rd32(&file[12]), data = rd32(&file[16]);
    auto at = file.begin() + 40;
    return {file, Bytes(at, at + code), Bytes(at + code, at + code + data), Bytes(at + code + data, file.end())};
}

using Cipher = std::function<Bytes(Bytes)>;
Bytes makePacked(const Source& s, Wrap wrap, Data mode, End end, bool aligned, const Cipher& cipher = nullptr) {
    Bytes out(s.file.begin(), s.file.begin() + 40);
    auto pad = [&] { while (aligned && out.size() % 4) out.push_back(0); };
    Bytes first = s.code;
    if (mode == Data::Together) append(first, s.data);
    Bytes stream = wrap(pack(first, 6, 11));
    append(out, cipher ? cipher(stream) : stream);
    pad();
    if (mode == Data::Packed) append(out, wrap(pack(s.data, 5, 10)));
    if (mode == Data::Plain) append(out, s.data);
    pad();
    if (end == End::Unknown) wr32(&out[8], rd32(&out[8]) | 0x80000000u);
    else wr32(&out[28], u32(out.size()) - (end == End::AfterHeader ? 40 : 0));
    append(out, s.rest);
    return out;
}

bool same(const Executable& a, const Executable& b) {
    bool pool = a.pool.size() == b.pool.size();
    for (size_t i = 0; pool && i < a.pool.size(); i++)
        pool = a.pool[i].type == b.pool[i].type && a.pool[i].value == b.pool[i].value && a.symbol(a.pool[i].meta) == b.symbol(b.pool[i].meta);
    return pool && a.code == b.code && a.data == b.data && a.resources == b.resources && a.info.title == b.info.title;
}

void testChecksum() {
    const std::string digits = "123456789"; // the usual check value, 0x906E
    CHECK_EQ(lzChecksum(Bytes(digits.begin(), digits.end())), 0x6E90);
}

void testRoundTrip() {
    const Bytes code = split(buildDemo()).code;
    for (int length = 1; length <= 9; length++) {
        for (int offset : {5, 9, 13}) {
            Packed p = pack(code, length, offset);
            LzHeader h;
            Bytes stream = withLzHeader(p), out;
            size_t used = 0;
            CHECK(lzReadHeader(stream.data(), stream.size(), h));
            CHECK(lzDecode(h, p.bits.data(), p.bits.size(), out, used) && out == code);
            CHECK_EQ(used, p.bits.size());
            CHECK(lzDecompress(h, p.bits.data(), p.bits.size()) == code);
            CHECK(!lzDecode(h, p.bits.data(), p.bits.size() - 1, out, used));
        }
    }
}

void testArrangements() {
    const Bytes plain = buildDemo();
    const Source s = split(plain);
    const Executable expected(plain);
    int n = 0;
    for (Wrap wrap : kWraps) {
        for (Data mode : {Data::Packed, Data::Plain, Data::Together})
            for (End end : {End::Absolute, End::AfterHeader, End::Unknown})
                for (bool aligned : {true, false}) {
                    n++;
                    try {
                        CHECK(same(Executable(makePacked(s, wrap, mode, end, aligned)), expected));
                    } catch (const Error& e) {
                        failures++;
                        std::cerr << "arrangement " << n << ": " << e.what() << "\n";
                    }
                }
    }
    CHECK_EQ(n, 72);
}

// A game without data, and one whose code is a single instruction.
void testSmallGames() {
    Asm a;
    a.set(Asm::S0, 5);
    a.call("vTerminateVMGP");
    const Bytes plain = a.build();
    // Too short to tell the settings apart: refused, not guessed.
    CHECK(fails([&] { Executable e(makePacked(split(plain), sizeOnly, Data::Plain, End::Absolute, true)); }));
    for (Wrap wrap : {headerOnly, sizeAndHeader})
        for (Data mode : {Data::Packed, Data::Plain})
            CHECK(same(Executable(makePacked(split(plain), wrap, mode, End::Absolute, true)), Executable(plain)));
}

u32 encryptWord(u32 w, const u32 key[4]) {
    u16 lo = u16(w), hi = u16(w >> 16), sum = 0;
    auto mix = [](u16 v) { return u16((u16(v << 4) ^ (v >> 5)) + v); };
    for (int i = 0; i < 7; i++) {
        lo = u16(lo + (mix(hi) ^ u16(sum + key[sum & 3])));
        sum = u16(sum + 0x79B9);
        hi = u16(hi + (mix(lo) ^ u16(sum + key[(sum >> 11) & 3])));
    }
    return lo | (u32(hi) << 16);
}

void testEncrypted() {
    // The key is wrapped by a cube root, so a small number gives a valid one.
    Asm a;
    for (u32 i = 0; i < 300; i++) a.set(Asm::S0, i * 77);
    a.bytes(Bytes(500, 7));
    Bytes meta = Asm::meta({{"Title", "Secret"}});
    for (int i = 0; i < 12; i++) meta[size_t(9 + i)] = u8(0x35 + i * 29);
    a.resources = {Bytes(10, 1), meta};
    u32 key[4];
    CHECK(gameKey(meta.data(), meta.size(), key));
    CHECK(key[0] && key[1]);

    const Bytes plain = a.build();
    const Source s = split(plain);
    const Executable expected(plain);
    for (Wrap wrap : {headerOnly, sizeAndHeader, sizeOnly})
        for (Data mode : {Data::Packed, Data::Plain, Data::Together})
            for (bool plainSize : {false, true}) {
                if (plainSize && wrap == headerOnly) continue;
                Bytes game = makePacked(s, wrap, mode, End::Absolute, true, [&](Bytes b) {
                    while (b.size() % 4) b.push_back(0);
                    for (size_t i = plainSize ? 4 : 0; i < b.size(); i += 4) wr32(&b[i], encryptWord(rd32(&b[i]), key));
                    return b;
                });
                try {
                    Executable e(game);
                    CHECK(e.info.encrypted && same(e, expected));
                } catch (const Error& e) {
                    failures++;
                    std::cerr << "encrypted: " << e.what() << "\n";
                }
            }
}

// With a checksum, damage to the packed part never goes unnoticed.
void testDamage() {
    const Bytes plain = buildDemo();
    const Bytes good = makePacked(split(plain), sizeAndHeader, Data::Packed, End::Absolute, true);
    const Executable expected(plain);
    const size_t end = rd32(&good[28]);
    u32 seed = 99;
    auto random = [&] { return seed = seed * 1664525 + 1013904223, seed >> 8; };
    int wrong = 0, refused = 0;
    for (int round = 0; round < 150; round++) {
        Bytes bad = good;
        bad[40 + random() % (end - 40)] ^= u8(1 + random() % 255);
        try {
            wrong += !same(Executable(bad), expected);
        } catch (const Error&) {
            refused++;
        }
    }
    CHECK_EQ(wrong, 0);
    CHECK(refused > 100);
    for (int round = 0; round < 150; round++) { // anywhere, several at once
        Bytes bad = good;
        for (int i = 0; i < 4; i++) bad[random() % (round % 2 ? 40 : bad.size())] = u8(random());
        try {
            Executable e(bad);
        } catch (const Error&) {
        } catch (const std::bad_alloc&) {
        }
    }
    for (size_t size : {size_t(40), size_t(47), end - 9, end, good.size() - 1}) {
        Bytes cut(good.begin(), good.begin() + size);
        CHECK(fails([&] { Executable e(cut); }));
    }
}
} // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"checksum", testChecksum}, {"round trip", testRoundTrip}, {"arrangements", testArrangements},
        {"small games", testSmallGames}, {"encrypted", testEncrypted}, {"damage", testDamage},
    };
    return runTests(tests);
}
