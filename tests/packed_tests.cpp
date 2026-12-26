// Packed games, made here from the demo game.
#include "asm.h"
#include "check.h"
#include "compress.h"
#include "demo.h"
#include "pack.h"
#include "packed.h"

using namespace mpx;

namespace {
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
    const Bytes code = Executable(buildDemo()).code;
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

// Every part can be packed or not.
void testParts() {
    const Bytes plain = buildDemo();
    const Executable expected(plain);
    for (int keep = 0; keep < 16; keep++) CHECK(same(Executable(packGame(plain, keep)), expected));
    CHECK(packGame(plain).size() < plain.size());
}

// Empty parts are left out: this one has no data, and nothing worth packing.
void testSmallGame() {
    Asm a;
    a.set(Asm::S0, 5);
    a.call("vTerminateVMGP");
    const Bytes plain = a.build();
    for (int keep = 0; keep < 16; keep++) CHECK(same(Executable(packGame(plain, keep)), Executable(plain)));
}

// Without the checksum, which the phones did not look at.
void testNoChecksum() {
    const Bytes plain = buildDemo();
    Bytes game = packGame(plain);
    game[44 + 12] = game[44 + 13] = 0;
    CHECK(same(Executable(game), Executable(plain)));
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
    const Executable expected(plain);
    for (int keep : {0, int(KeepData), int(KeepPool | KeepNames)})
        for (bool plainSize : {false, true})
            for (bool padded : {false, true}) {
                const Bytes game = packGame(plain, keep, [&](Bytes b) {
                    while (padded && b.size() % 4) b.push_back(0);
                    wr32(&b[0], u32(b.size() - 4));
                    for (size_t i = plainSize ? 4 : 0; i + 4 <= b.size(); i += 4) wr32(&b[i], encryptWord(rd32(&b[i]), key));
                    return b;
                });
                Executable e(game);
                CHECK(e.info.encrypted && same(e, expected));
            }
}

// With a checksum, damage to the packed part never goes unnoticed.
void testDamage() {
    const Bytes plain = buildDemo();
    const Bytes good = packGame(plain);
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
        {"checksum", testChecksum}, {"round trip", testRoundTrip}, {"parts", testParts},
        {"small game", testSmallGame}, {"no checksum", testNoChecksum}, {"encrypted", testEncrypted}, {"damage", testDamage},
    };
    return runTests(tests);
}
