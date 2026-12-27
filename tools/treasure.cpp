#include "asm.h"
#include "demo.h"

namespace mpx {
namespace {
using A = Asm;
constexpr u32 color(u32 r, u32 g, u32 b) { return 0x80000000u | (r << 10) | (g << 5) | b; }
} // namespace

// The field is 256 by 256, whatever the size of the screen. The phone that
// waited knows everything: the others send their buttons, one byte for every
// picture, and it sends each of them its number and the whole field. Players
// may come and go at any time.
Bytes buildTreasure() {
    Asm a;
    enum : u32 { W = 0, H = 4, Next = 8, Pick = 12, Stream = 16, Host = 20, Have = 24, Pause = 28, Caps = 32, Text = 44, Extra = 76,
                 Field = 96, Me = Field, GoldX = Field + 4, GoldY = Field + 8, Winner = Field + 12, Players = Field + 16, // each: x, y, points or -1
                 FieldSize = 16 + 8 * 12, In = Field + FieldSize, Keys = In + FieldSize, Size = Keys + 32 };
    constexpr u32 kPlayers = 8, kPoints = 10, kStep = 5, kReach = 15;
    const u32 vars = a.space(Size);
    const u32 title = a.string("TREASURE RUSH"), wait = a.string("Wait for players"), find = a.string("Join a game"), number = a.string("%d"),
              none = a.string("No Bluetooth"), won = a.string("You win!"), other = a.string("Player %d wins"), gone = a.string("Nobody is left");
    Bytes shades(kPlayers * 4);
    const u32 palette[kPlayers] = {color(12, 31, 16), color(31, 14, 8), color(10, 20, 31), color(31, 16, 28), color(20, 31, 31), color(31, 24, 14), color(20, 14, 31), color(22, 22, 22)};
    for (u32 i = 0; i < kPlayers; i++) wr32(&shades[i * 4], palette[i]);
    const u32 colors = a.bytes(shades);
    a.resources.push_back(Asm::meta({{"Title", "Treasure Rush"}, {"Vendor", "Mophoenix"}, {"Program version", "1.0"}}));

    // The player with the number in `index`: points `to` at its place in a list
    auto at = [&](A::Reg to, A::Reg index, u32 list, u32 each) {
        a.op(A::Mul, to, index, each);
        a.op(A::Add, to, to, A::S0);
        a.op(A::Add, to, to, list);
    };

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

    // ---------------------------------------------------------------- title
    a.label("title");
    a.call("vClearScreen", color(3, 3, 6));
    a.call("vSetForeColor", color(31, 26, 6));
    a.address(A::P0, title);
    a.set(A::P1, 60);
    a.callLabel("centred");
    a.op(A::Add, A::P1, A::S0, Caps);
    a.set(A::P0, 3);
    a.call("vGetCaps");
    a.loadHalf(A::G0, A::S0, Caps + 2);
    a.op(A::And, A::G0, A::G0, 8);
    a.jumpIf(A::Ne, A::G0, A::ZERO, "choices");
    a.address(A::P0, none);
    a.set(A::P1, 128);
    a.callLabel("centred");
    a.callLabel("frame");
    a.jump("title");
    a.label("choices");
    for (u32 i = 0; i < 2; i++) {
        const std::string n = std::to_string(i);
        a.call("vSetForeColor", color(14, 14, 18));
        a.load(A::G0, A::S0, Pick);
        a.jumpIf(A::Ne, A::G0, i, "other" + n);
        a.call("vSetForeColor", color(31, 31, 31));
        a.label("other" + n);
        a.address(A::P0, i ? find : wait);
        a.set(A::P1, 128 + i * 28);
        a.callLabel("centred");
    }
    a.callLabel("frame");
    a.mov(A::S1, A::R0);
    a.op(A::And, A::G0, A::S1, 1);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "notUp");
    a.store(A::ZERO, A::S0, Pick);
    a.label("notUp");
    a.op(A::And, A::G0, A::S1, 2);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "notDown");
    a.set(A::G1, 1);
    a.store(A::G1, A::S0, Pick);
    a.label("notDown");
    a.op(A::And, A::G0, A::S1, 0x10);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "title");

    // Nobody is here yet, except for the phone that waits.
    a.set(A::S1, 0);
    a.label("empty");
    at(A::G0, A::S1, Players, 12);
    a.set(A::G1, ~0u);
    a.store(A::G1, A::G0, 8);
    at(A::G0, A::S1, Keys, 4);
    a.store(A::ZERO, A::G0);
    a.op(A::Add, A::S1, A::S1, 1);
    a.jumpIf(A::Lt, A::S1, kPlayers, "empty");
    a.set(A::G1, ~0u);
    a.store(A::G1, A::S0, Winner);
    a.store(A::ZERO, A::S0, Me);
    a.store(A::ZERO, A::S0, Have);
    a.set(A::P0, 0);
    a.callLabel("enter");
    a.callLabel("hide");

    a.set(A::P0, 0);
    a.set(A::P1, 0x8309); // several over Bluetooth, read and write, wait for the others
    a.set(A::G0, 1);
    a.load(A::G1, A::S0, Pick);
    a.op(A::Sub, A::G0, A::G0, A::G1);
    a.store(A::G0, A::S0, Host);
    a.jumpIf(A::Ne, A::G0, A::ZERO, "open");
    a.set(A::P1, 0x309);
    a.label("open");
    a.call("vStreamOpen");
    a.store(A::R0, A::S0, Stream);
    a.jumpIf(A::Lt, A::R0, A::ZERO, "letGo");

    // ----------------------------------------------------------------- play
    a.label("play");
    a.load(A::G0, A::S0, Host);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "guest");

    a.label("receive"); // who comes, who goes, and which buttons are down
    a.load(A::P0, A::S0, Stream);
    a.set(A::P1, 0x100);
    a.call("vStreamReady");
    a.jumpIf(A::Eq, A::R0, A::ZERO, "received");
    a.set(A::G0, 12);
    a.store(A::G0, A::S0, Extra);
    a.load(A::P0, A::S0, Stream);
    a.op(A::Add, A::P1, A::S0, In);
    a.set(A::P2, 32);
    a.op(A::Add, A::P3, A::S0, Extra);
    a.call("vStreamFrom");
    a.load(A::S1, A::S0, Extra + 4);
    a.load(A::G1, A::S0, Extra + 8);
    a.jumpIf(A::Eq, A::G1, 1u, "comes");
    a.jumpIf(A::Eq, A::G1, 2u, "goes");
    a.jumpIf(A::Le, A::R0, A::ZERO, "left");
    a.op(A::Add, A::G2, A::S0, A::R0); // only the last byte counts
    a.loadByte(A::G2, A::G2, In - 1);
    at(A::G0, A::S1, Keys, 4);
    a.store(A::G2, A::G0);
    a.jump("receive");
    a.label("comes");
    a.mov(A::P0, A::S1);
    a.callLabel("enter");
    a.call("vBeep", 700u, 60);
    a.jump("receive");
    a.label("goes");
    at(A::G0, A::S1, Players, 12);
    a.set(A::G1, ~0u);
    a.store(A::G1, A::G0, 8);
    a.jump("receive");
    a.label("received");

    a.callLabel("move");
    // Everybody gets the field, unless somebody cannot keep up.
    a.load(A::P0, A::S0, Stream);
    a.set(A::P1, 0x200);
    a.call("vStreamReady");
    a.op(A::And, A::G0, A::R0, 0x200);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "sent");
    a.set(A::S1, 1);
    a.label("sending");
    at(A::G0, A::S1, Players, 12);
    a.load(A::G1, A::G0, 8);
    a.jumpIf(A::Lt, A::G1, A::ZERO, "skip");
    a.set(A::G0, 8);
    a.store(A::G0, A::S0, Extra);
    a.store(A::S1, A::S0, Extra + 4);
    a.store(A::S1, A::S0, Me);
    a.load(A::P0, A::S0, Stream);
    a.op(A::Add, A::P1, A::S0, Field);
    a.set(A::P2, FieldSize);
    a.op(A::Add, A::P3, A::S0, Extra);
    a.call("vStreamTo");
    a.label("skip");
    a.op(A::Add, A::S1, A::S1, 1);
    a.jumpIf(A::Lt, A::S1, kPlayers, "sending");
    a.store(A::ZERO, A::S0, Me);
    a.label("sent");
    a.callLabel("draw");
    a.callLabel("frame");
    a.store(A::R0, A::S0, Keys);
    a.jump("play");

    a.label("guest");
    a.load(A::P0, A::S0, Stream);
    a.set(A::P1, 0x100);
    a.call("vStreamReady");
    a.op(A::And, A::R0, A::R0, 0x100);
    a.jumpIf(A::Eq, A::R0, A::ZERO, "seen");
    a.load(A::G1, A::S0, Have);
    a.load(A::P0, A::S0, Stream);
    a.op(A::Add, A::P1, A::S0, In);
    a.op(A::Add, A::P1, A::P1, A::G1);
    a.set(A::P2, FieldSize);
    a.op(A::Sub, A::P2, A::P2, A::G1);
    a.call("vStreamRead");
    a.jumpIf(A::Le, A::R0, A::ZERO, "left");
    a.load(A::G1, A::S0, Have);
    a.op(A::Add, A::G1, A::G1, A::R0);
    a.store(A::G1, A::S0, Have);
    a.jumpIf(A::Lt, A::G1, u32(FieldSize), "guest");
    a.store(A::ZERO, A::S0, Have);
    for (u32 i = 0; i < FieldSize; i += 4) a.load(A::G0, A::S0, In + i), a.store(A::G0, A::S0, Field + i);
    a.jump("guest");
    a.label("seen");
    a.callLabel("draw");
    a.callLabel("frame");
    a.store(A::R0, A::S0, Keys);
    a.load(A::P0, A::S0, Stream);
    a.op(A::Add, A::P1, A::S0, Keys);
    a.set(A::P2, 1);
    a.call("vStreamWrite");
    a.jump("play");

    a.label("left");
    a.set(A::S1, 60);
    a.label("leftLoop");
    a.call("vClearScreen", color(3, 3, 6));
    a.call("vSetForeColor", color(31, 26, 6));
    a.address(A::P0, gone);
    a.set(A::P1, 110);
    a.callLabel("centred");
    a.callLabel("frame");
    a.op(A::Sub, A::S1, A::S1, 1);
    a.jumpIf(A::Gt, A::S1, A::ZERO, "leftLoop");
    a.load(A::P0, A::S0, Stream);
    a.call("vStreamClose");
    a.label("letGo"); // the button that is still down is not a new choice
    a.callLabel("frame");
    a.jumpIf(A::Ne, A::R0, A::ZERO, "letGo");
    a.jump("title");

    // ---------------------------------------------------------- subroutines
    a.label("enter"); // the player P0 starts at a place of its own
    a.enter(0);
    at(A::G0, A::P0, Players, 12);
    a.op(A::Mul, A::G1, A::P0, 28);
    a.op(A::Add, A::G1, A::G1, 30);
    a.store(A::G1, A::G0, 0);
    a.set(A::G1, 220);
    a.store(A::G1, A::G0, 4);
    a.store(A::ZERO, A::G0, 8);
    at(A::G0, A::P0, Keys, 4);
    a.store(A::ZERO, A::G0);
    a.leave(0);

    a.label("hide"); // a new place for the treasure
    a.enter(0);
    for (u32 v : {u32(GoldX), u32(GoldY)}) {
        a.call("vGetRandom");
        a.op(A::And, A::G0, A::R0, 127);
        a.op(A::Add, A::G0, A::G0, v == GoldX ? 64 : 50);
        a.store(A::G0, A::S0, v);
    }
    a.leave(0);

    a.label("move"); // everybody, on the phone that waited
    a.enter(4);
    a.load(A::G0, A::S0, Winner);
    a.jumpIf(A::Lt, A::G0, A::ZERO, "running");
    a.load(A::G0, A::S0, Pause);
    a.op(A::Sub, A::G0, A::G0, 1);
    a.store(A::G0, A::S0, Pause);
    a.jumpIf(A::Gt, A::G0, A::ZERO, "moveEnd");
    a.set(A::G0, ~0u); // another round
    a.store(A::G0, A::S0, Winner);
    a.set(A::S1, 0);
    a.label("again");
    at(A::S2, A::S1, Players, 12);
    a.load(A::G0, A::S2, 8);
    a.jumpIf(A::Lt, A::G0, A::ZERO, "nobody");
    a.mov(A::P0, A::S1);
    a.callLabel("enter");
    a.label("nobody");
    a.op(A::Add, A::S1, A::S1, 1);
    a.jumpIf(A::Lt, A::S1, kPlayers, "again");
    a.label("running");
    a.set(A::S1, 0);
    a.label("each");
    at(A::S2, A::S1, Players, 12);
    a.load(A::G0, A::S2, 8);
    a.jumpIf(A::Lt, A::G0, A::ZERO, "done");
    at(A::G0, A::S1, Keys, 4);
    a.load(A::S3, A::G0);
    for (u32 way = 0; way < 4; way++) { // up, down, left, right
        const std::string n = "still" + std::to_string(way);
        a.op(A::And, A::G0, A::S3, 1u << way);
        a.jumpIf(A::Eq, A::G0, A::ZERO, n);
        a.load(A::P0, A::S2, way < 2 ? 4 : 0);
        a.op(A::Add, A::P0, A::P0, way & 1 ? kStep : u32(-int(kStep)));
        a.call("vLimit", A::P0, way < 2 ? 34u : 8u, 248u);
        a.store(A::R0, A::S2, way < 2 ? 4 : 0);
        a.label(n);
    }
    for (u32 i = 0; i < 2; i++) {
        a.load(A::G0, A::S2, i * 4);
        a.load(A::G1, A::S0, GoldX + i * 4);
        a.op(A::Sub, A::P0, A::G0, A::G1);
        a.call("vAbs");
        a.jumpIf(A::Gt, A::R0, kReach, "done");
    }
    a.load(A::G0, A::S2, 8);
    a.op(A::Add, A::G0, A::G0, 1);
    a.store(A::G0, A::S2, 8);
    a.jumpIf(A::Lt, A::G0, kPoints, "caught");
    a.store(A::S1, A::S0, Winner);
    a.set(A::G0, 100);
    a.store(A::G0, A::S0, Pause);
    a.label("caught");
    a.callLabel("hide");
    a.call("vBeep", 900u, 50);
    a.label("done");
    a.op(A::Add, A::S1, A::S1, 1);
    a.jumpIf(A::Lt, A::S1, kPlayers, "each");
    a.label("moveEnd");
    a.leave(4);

    a.label("print"); // P0 = place on the screen, P1 = height, P2 = pattern, P3 = number
    a.enter(3);
    a.mov(A::S1, A::P0);
    a.mov(A::S2, A::P1);
    a.op(A::Sub, A::SP, A::SP, 8);
    a.store(A::P3, A::SP);
    a.mov(A::P1, A::P2);
    a.op(A::Add, A::P0, A::S0, Text);
    a.mov(A::P2, A::P3);
    a.call("vSprintf");
    a.op(A::Add, A::SP, A::SP, 8);
    a.op(A::Add, A::G0, A::S0, Text);
    a.jumpIf(A::Lt, A::S1, A::ZERO, "middle");
    a.call("vTextOut", A::S1, A::S2, A::G0);
    a.leave(3);
    a.label("middle");
    a.mov(A::P0, A::G0);
    a.mov(A::P1, A::S2);
    a.callLabel("centred");
    a.leave(3);

    a.label("draw");
    a.enter(4);
    a.call("vClearScreen", color(3, 3, 6));
    a.call("vSetForeColor", color(31, 26, 6));
    a.load(A::P0, A::S0, GoldX);
    a.load(A::P1, A::S0, GoldY);
    a.set(A::P2, 7);
    a.set(A::P3, 5);
    a.callLabel("block");
    a.call("vSetForeColor", color(31, 31, 24));
    a.load(A::P0, A::S0, GoldX);
    a.load(A::P1, A::S0, GoldY);
    a.set(A::P2, 2);
    a.set(A::P3, 2);
    a.callLabel("block");
    a.set(A::S1, 0);
    a.label("picture");
    at(A::S2, A::S1, Players, 12);
    a.load(A::S3, A::S2, 8);
    a.jumpIf(A::Lt, A::S3, A::ZERO, "absent");
    a.address(A::G0, colors);
    a.op(A::Mul, A::G1, A::S1, 4);
    a.op(A::Add, A::G0, A::G0, A::G1);
    a.load(A::P0, A::G0);
    a.call("vSetForeColor");
    a.load(A::P0, A::S2, 0);
    a.load(A::P1, A::S2, 4);
    a.set(A::P2, 8);
    a.set(A::P3, 8);
    a.callLabel("block");
    a.load(A::G0, A::S0, W);
    a.op(A::Mul, A::G0, A::G0, A::S1);
    a.op(A::Sar, A::G0, A::G0, 3);
    a.op(A::Add, A::P0, A::G0, 2);
    a.set(A::P1, 2);
    a.address(A::P2, number);
    a.mov(A::P3, A::S3);
    a.callLabel("print");
    a.load(A::G0, A::S0, Me); // which one is you
    a.jumpIf(A::Ne, A::G0, A::S1, "absent");
    a.call("vSetForeColor", color(31, 31, 31));
    a.load(A::P0, A::S2, 0);
    a.load(A::P1, A::S2, 4);
    a.set(A::P2, 3);
    a.set(A::P3, 3);
    a.callLabel("block");
    a.label("absent");
    a.op(A::Add, A::S1, A::S1, 1);
    a.jumpIf(A::Lt, A::S1, kPlayers, "picture");
    a.load(A::P3, A::S0, Winner);
    a.jumpIf(A::Lt, A::P3, A::ZERO, "drawn");
    a.call("vSetForeColor", color(31, 31, 31));
    a.load(A::P3, A::S0, Winner);
    a.address(A::P2, other);
    a.load(A::G0, A::S0, Me);
    a.jumpIf(A::Ne, A::G0, A::P3, "their");
    a.address(A::P2, won);
    a.label("their");
    a.op(A::Add, A::P3, A::P3, 1);
    a.set(A::P0, ~0u);
    a.set(A::P1, 100);
    a.callLabel("print");
    a.label("drawn");
    a.leave(4);

    a.label("block"); // P0, P1 = middle, P2, P3 = half the size, all on the field
    a.enter(0);
    a.load(A::G6, A::S0, W);
    a.load(A::G7, A::S0, H);
    a.op(A::Sub, A::G0, A::P0, A::P2);
    a.op(A::Add, A::G1, A::P0, A::P2);
    a.op(A::Sub, A::G2, A::P1, A::P3);
    a.op(A::Add, A::G3, A::P1, A::P3);
    for (auto r : {A::G0, A::G1}) a.op(A::Mul, r, r, A::G6), a.op(A::Sar, r, r, 8);
    for (auto r : {A::G2, A::G3}) a.op(A::Mul, r, r, A::G7), a.op(A::Sar, r, r, 8);
    a.call("vFillRect", A::G0, A::G2, A::G1, A::G3);
    a.leave(0);

    a.label("centred"); // P0 = text, P1 = height on the field
    a.enter(3);
    a.mov(A::S1, A::P0);
    a.load(A::G0, A::S0, H);
    a.op(A::Mul, A::S2, A::P1, A::G0);
    a.op(A::Sar, A::S2, A::S2, 8);
    a.call("vTextExtent");
    a.op(A::And, A::G0, A::R0, 0xFFFF);
    a.load(A::G1, A::S0, W);
    a.op(A::Sub, A::G1, A::G1, A::G0);
    a.op(A::Sar, A::P0, A::G1, 1);
    a.call("vTextOut", A::P0, A::S2, A::S1);
    a.leave(3);

    a.label("frame"); // show the picture, wait for the next tick, read the buttons
    a.enter(0);
    a.call("vFlipScreen", 1u);
    a.label("tick");
    a.call("vGetTickCount");
    a.load(A::G0, A::S0, Next);
    a.op(A::Sub, A::G0, A::R0, A::G0);
    a.jumpIf(A::LtU, A::G0, 33u, "tick");
    a.store(A::R0, A::S0, Next);
    a.call("vGetButtonData");
    a.leave(0);
    return a.build();
}

} // namespace mpx
