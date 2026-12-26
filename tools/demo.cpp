#include "demo.h"

#include "asm.h"

namespace mpx {
namespace {

using A = Asm;

// Sprite header followed by RGB332 pixels; '.' is transparent.
Bytes sprite(const std::vector<std::string>& rows, const std::map<char, u8>& colors) {
    const u32 w = u32(rows[0].size()), h = u32(rows.size());
    Bytes b = {0, 7, 0, 0, 0, 0, u8(w), u8(w >> 8), u8(h), u8(h >> 8)};
    for (auto& r : rows)
        for (char c : r) b.push_back(c == '.' ? 0 : colors.at(c));
    return b;
}

Bytes music() {
    Bytes t;
    auto wait = [&](int ticks) {
        if (ticks > 127) t.push_back(u8(0x80 | (ticks >> 7)));
        t.push_back(u8(ticks & 127));
    };
    auto put = [&](std::initializer_list<int> v) { for (int x : v) t.push_back(u8(x)); };
    wait(0), put({0xFF, 0x51, 3, 0x08, 0x7A, 0x23}); // 108 bpm
    wait(0), put({0xC0, 11});                         // vibraphone
    wait(0), put({0xC1, 33});                         // bass
    wait(0), put({0xB0, 7, 70});
    wait(0), put({0xB1, 7, 80});
    const int chords[8][3] = {{60, 64, 67}, {57, 60, 64}, {53, 57, 60}, {55, 59, 62},
                              {60, 64, 67}, {52, 55, 59}, {53, 57, 60}, {55, 59, 65}};
    const int order[8] = {0, 1, 2, 3, 2, 1, 2, 1};
    for (auto& c : chords) {
        for (int i = 0; i < 8; i++) {
            const int note = order[i] == 3 ? c[0] + 24 : c[order[i]] + 12, bass = c[0] - 24;
            if (i % 4 == 0) wait(0), put({0x91, bass, 90});
            wait(0), put({0x90, note, i % 4 ? 60 : 85});
            wait(44), put({0x80, note, 0});
            wait(4);
            if (i % 4 == 3) put({0x81, bass, 0});
            else put({0xB0, 7, 70});
        }
    }
    wait(0), put({0xFF, 0x2F, 0});
    Bytes m = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 0, 96, 'M', 'T', 'r', 'k', 0, 0, u8(t.size() >> 8), u8(t.size())};
    m.insert(m.end(), t.begin(), t.end());
    return m;
}

constexpr u32 color(u32 r, u32 g, u32 b) { return 0x80000000u | (r << 10) | (g << 5) | b; }

} // namespace

Bytes buildDemo() {
    Asm a;
    enum : u32 { W = 0, H = 4, X = 8, Score = 12, Lives = 16, Best = 20, Next = 24, Stars = 32, StarSize = 12, StarCount = 3,
                 Caps = 80, Text = 96, Size = 160 };
    const u32 vars = a.space(Size);
    const u32 title = a.string("STAR CATCHER"), start = a.string("Press fire"), over = a.string("Game over"),
              file = a.string("best"), scoreFmt = a.string("%d"), bestFmt = a.string("Best %d"), livesFmt = a.string("x%d");
    const u32 star = a.bytes(sprite({"....Y....", "....Y....", "...YWY...", "YYYYWYYYY", ".YWWWWWY.", "..YWWWY..", "..YWYWY..", ".YYY.YYY.", ".Y.....Y."},
                                    {{'Y', 0xF8}, {'W', 0xFF}}));
    const u32 basket = a.bytes(sprite({"B.................B", "BB...............BB", "LLLLLLLLLLLLLLLLLLL", "LBLBLBLBLBLBLBLBLBL", ".BLBLBLBLBLBLBLBLB.",
                                       ".LBLBLBLBLBLBLBLBL.", "..LBLBLBLBLBLBLBL..", "..BLBLBLBLBLBLBLB..", "...BBBBBBBBBBBBB..."},
                                      {{'B', 0x88}, {'L', 0xD0}}));
    const Bytes tune = music();
    const u32 song = a.bytes(tune);
    a.resources.push_back(Asm::meta({{"Title", "Star Catcher"}, {"Vendor", "Mophoenix"}, {"Program version", "1.0"}}));

    // ---------------------------------------------------------------- start
    a.address(A::S0, vars);
    a.op(A::Add, A::P1, A::S0, Caps);
    a.set(A::G0, 12);
    a.store(A::G0, A::P1);
    a.set(A::P0, 0);
    a.call("vGetCaps");
    a.loadHalf(A::G0, A::S0, Caps + 4);
    a.store(A::G0, A::S0, W);
    a.loadHalf(A::G0, A::S0, Caps + 6);
    a.store(A::G0, A::S0, H);
    a.call("vSetTransferMode", 1u);
    a.call("vGetTickCount");
    a.store(A::R0, A::S0, Next);
    a.call("vSetRandom", A::R0);

    a.address(A::P0, file); // best score so far
    a.set(A::P1, 0x100);
    a.call("vStreamOpen");
    a.mov(A::S1, A::R0);
    a.jumpIf(A::Lt, A::S1, 0u, "title");
    a.op(A::Add, A::P1, A::S0, Best);
    a.mov(A::P0, A::S1);
    a.set(A::P2, 4);
    a.call("vStreamRead");
    a.call("vStreamClose", A::S1);

    a.label("title");
    a.address(A::P0, song);
    a.set(A::P1, u32(tune.size()));
    a.set(A::P2, 0x100);
    a.call("vPlayResource");
    a.label("titleLoop");
    a.callLabel("background");
    a.call("vSetForeColor", color(31, 28, 8));
    a.address(A::P0, title);
    a.load(A::P1, A::S0, H);
    a.op(A::Shr, A::P1, A::P1, 2);
    a.callLabel("centred");
    a.call("vSetForeColor", color(31, 31, 31));
    a.address(A::P0, start);
    a.load(A::P1, A::S0, H);
    a.op(A::Shr, A::P1, A::P1, 1);
    a.callLabel("centred");
    a.op(A::Add, A::P0, A::S0, Text);
    a.address(A::P1, bestFmt);
    a.load(A::P2, A::S0, Best);
    a.callLabel("print");
    a.op(A::Add, A::P0, A::S0, Text);
    a.load(A::P1, A::S0, H);
    a.op(A::Sub, A::P1, A::P1, 16);
    a.callLabel("centred");
    a.callLabel("frame");
    a.op(A::And, A::R0, A::R0, 0x10);
    a.jumpIf(A::Eq, A::R0, A::ZERO, "titleLoop");

    // ------------------------------------------------------------- new game
    a.store(A::ZERO, A::S0, Score);
    a.set(A::G0, 3);
    a.store(A::G0, A::S0, Lives);
    a.load(A::G0, A::S0, W);
    a.op(A::Shr, A::G0, A::G0, 1);
    a.store(A::G0, A::S0, X);
    a.set(A::S1, 0);
    a.label("place");
    a.mov(A::P0, A::S1);
    a.callLabel("newStar");
    a.op(A::Mul, A::G0, A::S1, StarSize);
    a.op(A::Add, A::G0, A::G0, A::S0);
    a.op(A::Mul, A::G1, A::S1, u32(-45)); // one after the other
    a.store(A::G1, A::G0, Stars + 4);
    a.op(A::Add, A::S1, A::S1, 1);
    a.jumpIf(A::Lt, A::S1, StarCount, "place");

    a.label("play");
    a.callLabel("background");
    a.set(A::S1, 0);
    a.label("starLoop");
    a.op(A::Mul, A::S2, A::S1, StarSize);
    a.op(A::Add, A::S2, A::S2, A::S0);
    a.op(A::Add, A::S2, A::S2, Stars);
    a.load(A::G0, A::S2, 4);
    a.load(A::G1, A::S2, 8);
    a.op(A::Add, A::G0, A::G0, A::G1);
    a.store(A::G0, A::S2, 4);
    a.load(A::G2, A::S0, H);
    a.op(A::Sub, A::G2, A::G2, 24);
    a.jumpIf(A::Lt, A::G0, A::G2, "drawStar");
    a.load(A::G3, A::S2);
    a.load(A::G4, A::S0, X);
    a.op(A::Sub, A::G3, A::G3, A::G4);
    a.jumpIf(A::Lt, A::G3, u32(-9), "missed");
    a.jumpIf(A::Gt, A::G3, 18u, "missed");
    a.load(A::G0, A::S0, Score);
    a.op(A::Add, A::G0, A::G0, 1);
    a.store(A::G0, A::S0, Score);
    a.op(A::And, A::G0, A::G0, 7);
    a.op(A::Mul, A::G0, A::G0, 80);
    a.op(A::Add, A::P0, A::G0, 660);
    a.set(A::P1, 70);
    a.call("vBeep");
    a.mov(A::P0, A::S1);
    a.callLabel("newStar");
    a.jump("drawStar");
    a.label("missed");
    a.load(A::G2, A::S0, H);
    a.jumpIf(A::Lt, A::G0, A::G2, "drawStar");
    a.load(A::G0, A::S0, Lives);
    a.op(A::Sub, A::G0, A::G0, 1);
    a.store(A::G0, A::S0, Lives);
    a.call("vBeep", 180u, 200);
    a.mov(A::P0, A::S1);
    a.callLabel("newStar");
    a.label("drawStar");
    a.load(A::P0, A::S2);
    a.load(A::P1, A::S2, 4);
    a.address(A::P2, star);
    a.call("vDrawObject");
    a.op(A::Add, A::S1, A::S1, 1);
    a.jumpIf(A::Lt, A::S1, StarCount, "starLoop");

    a.load(A::P0, A::S0, X);
    a.load(A::P1, A::S0, H);
    a.op(A::Sub, A::P1, A::P1, 18);
    a.address(A::P2, basket);
    a.call("vDrawObject");
    a.call("vSetForeColor", color(31, 31, 31));
    a.op(A::Add, A::P0, A::S0, Text);
    a.address(A::P1, scoreFmt);
    a.load(A::P2, A::S0, Score);
    a.callLabel("print");
    a.op(A::Add, A::P2, A::S0, Text);
    a.call("vTextOut", 3u, 2, A::P2);
    a.op(A::Add, A::P0, A::S0, Text);
    a.address(A::P1, livesFmt);
    a.load(A::P2, A::S0, Lives);
    a.callLabel("print");
    a.load(A::P0, A::S0, W);
    a.op(A::Sub, A::P0, A::P0, 16);
    a.set(A::P1, 2);
    a.op(A::Add, A::P2, A::S0, Text);
    a.call("vTextOut");
    a.callLabel("frame");

    a.mov(A::S1, A::R0);
    a.load(A::S2, A::S0, X);
    a.op(A::And, A::G0, A::S1, 4);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "notLeft");
    a.op(A::Sub, A::S2, A::S2, 4);
    a.label("notLeft");
    a.op(A::And, A::G0, A::S1, 8);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "notRight");
    a.op(A::Add, A::S2, A::S2, 4);
    a.label("notRight");
    a.load(A::P2, A::S0, W);
    a.op(A::Sub, A::P2, A::P2, 19);
    a.call("vLimit", A::S2, 0, A::P2);
    a.store(A::R0, A::S0, X);
    a.load(A::G0, A::S0, Lives);
    a.jumpIf(A::Gt, A::G0, A::ZERO, "play");

    // ------------------------------------------------------------ game over
    a.call("vPlayResource", 0u, 0, 0x400);
    a.load(A::G0, A::S0, Score);
    a.load(A::G1, A::S0, Best);
    a.jumpIf(A::Le, A::G0, A::G1, "noRecord");
    a.store(A::G0, A::S0, Best);
    a.address(A::P0, file);
    a.set(A::P1, 0x200 | 0x800);
    a.call("vStreamOpen");
    a.mov(A::S1, A::R0);
    a.jumpIf(A::Lt, A::S1, 0u, "noRecord");
    a.op(A::Add, A::P1, A::S0, Best);
    a.call("vStreamWrite", A::S1, A::P1, 4);
    a.call("vStreamClose", A::S1);
    a.label("noRecord");
    a.set(A::S1, 60);
    a.label("overLoop");
    a.callLabel("background");
    a.call("vSetForeColor", color(31, 12, 10));
    a.address(A::P0, over);
    a.load(A::P1, A::S0, H);
    a.op(A::Div, A::P1, A::P1, 3);
    a.callLabel("centred");
    a.call("vSetForeColor", color(31, 31, 31));
    a.op(A::Add, A::P0, A::S0, Text);
    a.address(A::P1, scoreFmt);
    a.load(A::P2, A::S0, Score);
    a.callLabel("print");
    a.op(A::Add, A::P0, A::S0, Text);
    a.load(A::P1, A::S0, H);
    a.op(A::Shr, A::P1, A::P1, 1);
    a.callLabel("centred");
    a.callLabel("frame");
    a.op(A::Sub, A::S1, A::S1, 1);
    a.jumpIf(A::Gt, A::S1, A::ZERO, "overLoop");
    a.jump("title");

    // ---------------------------------------------------------- subroutines
    a.label("newStar"); // P0 = number
    a.enter(2);
    a.op(A::Mul, A::S1, A::P0, StarSize);
    a.op(A::Add, A::S1, A::S1, A::S0);
    a.call("vGetRandom");
    a.load(A::G1, A::S0, W);
    a.op(A::Sub, A::G1, A::G1, 9);
    a.op(A::And, A::G0, A::R0, 0x7FFF);
    a.op(A::DivU, A::G2, A::G0, A::G1);
    a.op(A::Mul, A::G2, A::G2, A::G1);
    a.op(A::Sub, A::G0, A::G0, A::G2);
    a.store(A::G0, A::S1, Stars);
    a.set(A::G0, u32(-10));
    a.store(A::G0, A::S1, Stars + 4);
    a.load(A::G0, A::S0, Score); // faster and faster
    a.op(A::Div, A::G0, A::G0, 12);
    a.op(A::Add, A::P0, A::G0, 2);
    a.call("vLimit", A::P0, 2, 7);
    a.store(A::R0, A::S1, Stars + 8);
    a.leave(2);

    a.label("print"); // P0 = buffer, P1 = format, P2 = number
    a.enter(0);
    a.op(A::Sub, A::SP, A::SP, 8);
    a.store(A::P2, A::SP);
    a.call("vSprintf");
    a.op(A::Add, A::SP, A::SP, 8);
    a.leave(0);

    a.label("centred"); // P0 = text, P1 = y
    a.enter(3);
    a.mov(A::S1, A::P0);
    a.mov(A::S2, A::P1);
    a.call("vTextExtent");
    a.op(A::And, A::G0, A::R0, 0xFFFF);
    a.load(A::G1, A::S0, W);
    a.op(A::Sub, A::G1, A::G1, A::G0);
    a.op(A::Sar, A::P0, A::G1, 1);
    a.call("vTextOut", A::P0, A::S2, A::S1);
    a.leave(3);

    a.label("background"); // eight bands from black to blue
    a.enter(4);
    a.set(A::S1, 0);
    a.label("band");
    a.op(A::Mul, A::P0, A::S1, 2);
    a.op(A::Shl, A::G1, A::S1, 10);
    a.op(A::Or, A::P0, A::P0, A::G1);
    a.op(A::Or, A::P0, A::P0, 0x80000002u);
    a.call("vSetForeColor");
    a.load(A::S2, A::S0, H);
    a.op(A::Mul, A::G0, A::S2, A::S1);
    a.op(A::Shr, A::P1, A::G0, 3);
    a.op(A::Add, A::G0, A::G0, A::S2);
    a.op(A::Shr, A::P3, A::G0, 3);
    a.set(A::P0, 0);
    a.load(A::P2, A::S0, W);
    a.call("vFillRect");
    a.op(A::Add, A::S1, A::S1, 1);
    a.jumpIf(A::Lt, A::S1, 8u, "band");
    a.leave(4);

    a.label("frame"); // show the picture, wait for the next tick, read the buttons
    a.enter(0);
    a.call("vFlipScreen", 1u);
    a.label("wait");
    a.call("vGetTickCount");
    a.load(A::G0, A::S0, Next);
    a.op(A::Sub, A::G0, A::R0, A::G0);
    a.jumpIf(A::LtU, A::G0, 33u, "wait");
    a.store(A::R0, A::S0, Next);
    a.call("vGetButtonData");
    a.leave(0);

    return a.build();
}

} // namespace mpx
