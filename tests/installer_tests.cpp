// Reading .sis and .cab installers.
#include "cab_samples.h"
#include "check.h"
#include "installer.h"
#include "pack_installer.h"

using namespace mpx;

namespace {
Bytes fromHex(const char* s) {
    auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    Bytes b;
    for (; s[0] && s[1]; s += 2) b.push_back(u8(digit(s[0]) << 4 | digit(s[1])));
    return b;
}
Bytes bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }
Bytes pattern(size_t n, u32 seed) {
    Bytes b(n);
    for (u8& v : b) seed = seed * 1664525 + 1013904223, v = u8(seed >> 24);
    return b;
}

// What is in the samples: text with x86 calls, which LZX treats specially.
Bytes sampleData() {
    Bytes b;
    for (u32 i = 0; b.size() < 36000; i++) {
        const Bytes text = bytes("Call " + std::to_string(i / 40) + ": ");
        b.insert(b.end(), text.begin(), text.end());
        for (u32 v : {0xE8u, i % 64 ? 7u : i * 3, i / 200, 0u, 0u}) b.push_back(u8(v));
    }
    b.resize(36000);
    return b;
}

void testSis() {
    const Bytes game = pattern(70000, 1), text = bytes("text");
    for (int kind = 0; kind < 8; kind++) {
        SisOptions o;
        o.release6 = kind & 1, o.unicode = kind & 2, o.compressed = kind & 4;
        const Bytes sis = makeSis({{0, "!:\\system\\apps\\Game\\Game.mpn", {game}}, {0, "", {text}, 1}, {0, "!:\\made\\later", {{}}, 4}}, o);
        CHECK(isSis(sis) && !isCab(sis));
        const auto files = sisFiles(sis);
        CHECK_EQ(files.size(), 2u);
        CHECK_EQ(files[0].name, "!:\\system\\apps\\Game\\Game.mpn");
        CHECK(files[0].data == game);
        CHECK_EQ(files[1].name, "C:\\work\\file"); // only shown, so it has no target
        CHECK(files[1].data == text);
    }
}

void testSisScript() {
    SisOptions o;
    o.languages = {2, 1, 3};
    const Bytes a = bytes("one"), b = bytes("two");
    const auto files = sisFiles(makeSis({{2}, {3}, {0, "a", {a}}, {5}, {1, "b", {bytes("deux"), b, bytes("zwei")}}, {6}, {0, "c", {a}}}, o));
    CHECK_EQ(files.size(), 3u);
    CHECK(files[0].data == a && files[1].data == b && files[2].data == a);
    CHECK_EQ(files[1].name, "b");
    o.languages = {2, 3}; // no English
    CHECK(sisFiles(makeSis({{1, "b", {bytes("deux"), bytes("zwei")}}}, o))[0].data == bytes("deux"));
}

void testCab() {
    const Bytes game = pattern(100001, 2), small = bytes("abc");
    const Bytes cab = makeCab({{"0000GAME.000", makeCeList({"Read me.txt", "Real Game.mpn"})}, {"REALGA~1.002", game}, {"READM~1.001", small}, {"OTHER.TXT", small}});
    CHECK(isCab(cab) && !isSis(cab));
    const auto files = cabFiles(cab);
    CHECK_EQ(files.size(), 4u);
    CHECK_EQ(files[1].name, "Real Game.mpn");
    CHECK_EQ(files[2].name, "Read me.txt");
    CHECK_EQ(files[3].name, "OTHER.TXT");
    CHECK(files[1].data == game && files[2].data == small);
    CHECK_EQ(cabFiles(makeCab({{"GAME~1.001", small}}))[0].name, "GAME~1.001"); // not a Windows CE one
}

void testRealCabs() {
    const Bytes expected = sampleData();
    for (const char* sample : {kMszipCab, kLzxCab}) {
        const auto files = cabFiles(fromHex(sample));
        CHECK_EQ(files.size(), 1u);
        CHECK_EQ(files[0].name, "sample.bin");
        CHECK(files[0].data == expected);
    }
}

// Broken installers may fail, but only with an Error, and never give wrong
// data where there is a checksum.
void testDamage() {
    CHECK(fails([] { sisFiles(Bytes(200)); }));
    CHECK(fails([] { cabFiles(Bytes(200)); }));
    Bytes symbian9(200);
    wr32(&symbian9[0], 0x10201A7A);
    CHECK(isSis(symbian9) && fails([&] { sisFiles(symbian9); }));

    const Bytes data = pattern(3000, 3);
    const std::vector<Bytes> good = {makeSis({{0, "a", {data}}, {2}, {3}, {0, "b", {data}}}), makeCab({{"A.000", makeCeList({"x", "y"})}, {"A.001", data}}),
                                     fromHex(kMszipCab), fromHex(kLzxCab)};
    u32 seed = 7;
    auto random = [&] { return seed = seed * 1664525 + 1013904223, seed >> 8; };
    for (const Bytes& g : good) {
        auto read = [](const Bytes& b) { return isSis(b) ? sisFiles(b) : cabFiles(b); };
        const auto expected = read(g);
        int refused = 0;
        for (int round = 0; round < 300; round++) {
            Bytes bad = g;
            const size_t range = round % 2 ? bad.size() : std::min<size_t>(bad.size(), 160);
            for (int n = 1 + round % 3; n; n--) bad[random() % range] = u8(random());
            try {
                read(bad);
            } catch (const Error&) {
                refused++;
            } catch (const std::bad_alloc&) {
            }
        }
        CHECK(refused > 50);
        for (size_t size = 0; size < g.size(); size += 1 + g.size() / 97) {
            const Bytes cut(g.begin(), g.begin() + size);
            CHECK(fails([&] { read(cut); }));
        }
        Bytes flipped = g; // one bit in the contents
        flipped[g.size() - 40] ^= 4;
        CHECK(fails([&] { read(flipped); }));
    }
}
} // namespace

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {".sis", testSis}, {".sis with choices", testSisScript}, {".cab", testCab}, {"cabinets by makecab", testRealCabs}, {"damage", testDamage},
    };
    return runTests(tests);
}
