#include "asm.h"
#include "demo.h"

namespace mpx {
namespace {
using A = Asm;
constexpr u32 color(u32 r, u32 g, u32 b) { return 0x80000000u | (r << 10) | (g << 5) | b; }
} // namespace

// The field is 256 by 256, whatever the size of the screen. The phone that
// waited moves the ball and sends five numbers for every picture: the ball,
// its paddle and both scores. The other one answers with its paddle, and
// shows everything upside down, so that both play at the bottom.
Bytes buildPaddles() {
    Asm a;
    enum : u32 { W = 0, H = 4, Next = 8, Pick = 12, Stream = 16, Host = 20, Have = 24, Mine = 28, Theirs = 32, BallX = 36, BallY = 40,
                 SpeedX = 44, SpeedY = 48, MyScore = 52, TheirScore = 56, In = 60, Out = 80, Caps = 100, Text = 112, Size = 176 };
    constexpr int kPaddle = 22, kLine = 236, kPoints = 5, kStep = 7;
    const u32 vars = a.space(Size);
    const u32 title = a.string("TWIN PADDLES"), wait = a.string("Wait for a player"), find = a.string("Find a player"), number = a.string("%d"),
              none = a.string("No Bluetooth"), won = a.string("You win!"), lost = a.string("You lose"), gone = a.string("Player left");
    a.resources.push_back(Asm::meta({{"Title", "Twin Paddles"}, {"Vendor", "Mophoenix"}, {"Program version", "1.0"}}));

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
    a.call("vClearScreen", color(1, 4, 3));
    a.call("vSetForeColor", color(12, 31, 16));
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
    for (int i = 0; i < 2; i++) {
        const std::string other = i ? "other1" : "other0";
        a.call("vSetForeColor", color(14, 16, 14));
        a.load(A::G0, A::S0, Pick);
        a.jumpIf(A::Ne, A::G0, u32(i), other);
        a.call("vSetForeColor", color(31, 31, 31));
        a.label(other);
        a.address(A::P0, i ? find : wait);
        a.set(A::P1, u32(128 + i * 28));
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

    a.set(A::P0, 0);
    a.set(A::P1, 0x8303); // Bluetooth, read and write, wait for the other phone
    a.set(A::G0, 1);
    a.load(A::G1, A::S0, Pick);
    a.op(A::Sub, A::G0, A::G0, A::G1);
    a.store(A::G0, A::S0, Host);
    a.jumpIf(A::Ne, A::G0, A::ZERO, "open");
    a.set(A::P1, 0x303);
    a.label("open");
    a.call("vStreamOpen");
    a.store(A::R0, A::S0, Stream);
    a.jumpIf(A::Lt, A::R0, A::ZERO, "letGo");

    a.store(A::ZERO, A::S0, Have);
    a.store(A::ZERO, A::S0, MyScore);
    a.store(A::ZERO, A::S0, TheirScore);
    a.set(A::G0, 128);
    a.store(A::G0, A::S0, Mine);
    a.store(A::G0, A::S0, Theirs);
    a.set(A::P0, 1);
    a.callLabel("serve");

    // ----------------------------------------------------------------- play
    a.label("play");
    a.label("receive");
    a.load(A::P0, A::S0, Stream);
    a.set(A::P1, 0x100);
    a.call("vStreamReady");
    a.jumpIf(A::Eq, A::R0, A::ZERO, "received");
    a.set(A::S1, 20); // what the other phone sends at a time
    a.load(A::G0, A::S0, Host);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "sized");
    a.set(A::S1, 4);
    a.label("sized");
    a.load(A::G1, A::S0, Have);
    a.load(A::P0, A::S0, Stream);
    a.op(A::Add, A::P1, A::S0, In);
    a.op(A::Add, A::P1, A::P1, A::G1);
    a.op(A::Sub, A::P2, A::S1, A::G1);
    a.call("vStreamRead");
    a.jumpIf(A::Le, A::R0, A::ZERO, "left");
    a.load(A::G1, A::S0, Have);
    a.op(A::Add, A::G1, A::G1, A::R0);
    a.store(A::G1, A::S0, Have);
    a.jumpIf(A::Lt, A::G1, A::S1, "receive");
    a.store(A::ZERO, A::S0, Have);
    a.load(A::G0, A::S0, Host);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "news");
    a.load(A::G0, A::S0, In);
    a.store(A::G0, A::S0, Theirs);
    a.jump("receive");
    a.label("news");
    a.load(A::G0, A::S0, In);
    a.store(A::G0, A::S0, BallX);
    a.set(A::G1, 256);
    a.load(A::G0, A::S0, In + 4);
    a.op(A::Sub, A::G0, A::G1, A::G0);
    a.store(A::G0, A::S0, BallY);
    a.load(A::G0, A::S0, In + 8);
    a.store(A::G0, A::S0, Theirs);
    a.load(A::G0, A::S0, In + 12);
    a.store(A::G0, A::S0, TheirScore);
    a.load(A::G0, A::S0, In + 16);
    a.store(A::G0, A::S0, MyScore);
    a.jump("receive");
    a.label("received");

    a.load(A::G0, A::S0, Host);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "moved");
    a.callLabel("move");
    a.label("moved");
    a.load(A::P0, A::S0, Stream);
    a.load(A::G0, A::S0, Host);
    a.jumpIf(A::Ne, A::G0, A::ZERO, "sendAll");
    a.op(A::Add, A::P1, A::S0, Mine);
    a.set(A::P2, 4);
    a.jump("send");
    a.label("sendAll");
    const u32 sent[] = {BallX, BallY, Mine, MyScore, TheirScore};
    for (u32 i = 0; i < 5; i++) a.load(A::G0, A::S0, sent[i]), a.store(A::G0, A::S0, Out + i * 4);
    a.op(A::Add, A::P1, A::S0, Out);
    a.set(A::P2, 20);
    a.label("send");
    a.call("vStreamWrite");

    a.callLabel("draw");
    a.callLabel("frame");
    a.mov(A::S1, A::R0);
    a.load(A::S2, A::S0, Mine);
    a.op(A::And, A::G0, A::S1, 4);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "notLeft");
    a.op(A::Sub, A::S2, A::S2, kStep);
    a.label("notLeft");
    a.op(A::And, A::G0, A::S1, 8);
    a.jumpIf(A::Eq, A::G0, A::ZERO, "notRight");
    a.op(A::Add, A::S2, A::S2, kStep);
    a.label("notRight");
    a.call("vLimit", A::S2, kPaddle, 256 - kPaddle);
    a.store(A::R0, A::S0, Mine);
    a.address(A::S3, won);
    a.load(A::G0, A::S0, MyScore);
    a.jumpIf(A::Ge, A::G0, u32(kPoints), "over");
    a.address(A::S3, lost);
    a.load(A::G0, A::S0, TheirScore);
    a.jumpIf(A::Ge, A::G0, u32(kPoints), "over");
    a.jump("play");

    a.label("left");
    a.address(A::S3, gone);
    a.label("over");
    a.set(A::S1, 75);
    a.label("overLoop");
    a.callLabel("draw");
    a.call("vSetForeColor", color(31, 28, 8));
    a.mov(A::P0, A::S3);
    a.set(A::P1, 90);
    a.callLabel("centred");
    a.callLabel("frame");
    a.op(A::Sub, A::S1, A::S1, 1);
    a.jumpIf(A::Gt, A::S1, A::ZERO, "overLoop");
    a.load(A::P0, A::S0, Stream);
    a.call("vStreamClose");
    a.label("letGo"); // the button that is still down is not a new choice
    a.callLabel("frame");
    a.jumpIf(A::Ne, A::R0, A::ZERO, "letGo");
    a.jump("title");

    // ---------------------------------------------------------- subroutines
    a.label("serve"); // P0 = 1 downwards, -1 upwards
    a.enter(0);
    a.set(A::G0, 128);
    a.store(A::G0, A::S0, BallX);
    a.store(A::G0, A::S0, BallY);
    a.op(A::Mul, A::G0, A::P0, 4);
    a.store(A::G0, A::S0, SpeedY);
    a.call("vGetRandom");
    a.op(A::And, A::G0, A::R0, 3);
    a.op(A::Sub, A::G0, A::G0, 2);
    a.store(A::G0, A::S0, SpeedX);
    a.leave(0);

    a.label("move"); // the ball, on the phone that waited
    a.enter(3);
    a.load(A::S1, A::S0, BallX);
    a.load(A::S2, A::S0, BallY);
    a.load(A::G2, A::S0, SpeedX);
    a.load(A::G3, A::S0, SpeedY);
    a.op(A::Add, A::S1, A::S1, A::G2);
    a.op(A::Add, A::S2, A::S2, A::G3);
    a.jumpIf(A::Lt, A::S1, 4u, "side");
    a.jumpIf(A::Lt, A::S1, 252u, "inside");
    a.label("side");
    a.op(A::Sub, A::S1, A::S1, A::G2);
    a.op(A::Sub, A::G2, A::ZERO, A::G2);
    a.store(A::G2, A::S0, SpeedX);
    a.label("inside");
    a.store(A::S1, A::S0, BallX);
    a.store(A::S2, A::S0, BallY);
    for (int i = 0; i < 2; i++) { // my line at the bottom, theirs at the top
        const std::string n = std::to_string(i);
        if (i == 0) a.jumpIf(A::Lt, A::G3, A::ZERO, "away0"), a.jumpIf(A::Lt, A::S2, u32(kLine - 4), "away0");
        else a.jumpIf(A::Gt, A::G3, A::ZERO, "away1"), a.jumpIf(A::Gt, A::S2, u32(256 - kLine + 4), "away1");
        a.load(A::G4, A::S0, i ? Theirs : Mine);
        a.op(A::Sub, A::G4, A::S1, A::G4);
        a.jumpIf(A::Lt, A::G4, u32(-kPaddle - 3), "past" + n);
        a.jumpIf(A::Gt, A::G4, u32(kPaddle + 3), "past" + n);
        a.op(A::Div, A::G4, A::G4, 4); // the edge of the paddle sends it off sideways
        a.store(A::G4, A::S0, SpeedX);
        a.set(A::G5, u32(i ? 6 : -6));
        a.store(A::G5, A::S0, SpeedY);
        a.call("vBeep", i ? 520u : 660u, 40);
        a.jump("away" + n);
        a.label("past" + n);
        if (i == 0) a.jumpIf(A::Lt, A::S2, 256u, "away0");
        else a.jumpIf(A::Gt, A::S2, A::ZERO, "away1");
        a.load(A::G0, A::S0, i ? MyScore : TheirScore);
        a.op(A::Add, A::G0, A::G0, 1);
        a.store(A::G0, A::S0, i ? MyScore : TheirScore);
        a.call("vBeep", i ? 880u : 200u, 150);
        a.set(A::P0, u32(i ? -1 : 1));
        a.callLabel("serve");
        a.label("away" + n);
        a.load(A::G3, A::S0, SpeedY);
        a.load(A::S1, A::S0, BallX);
        a.load(A::S2, A::S0, BallY);
    }
    a.leave(3);

    a.label("draw");
    a.enter(3);
    a.call("vClearScreen", color(1, 4, 3));
    a.call("vSetForeColor", color(5, 13, 8));
    a.set(A::P0, 128);
    a.set(A::P1, 128);
    a.set(A::P2, 128);
    a.set(A::P3, 1);
    a.callLabel("block");
    for (int i = 0; i < 2; i++) {
        a.op(A::Add, A::P0, A::S0, Text);
        a.address(A::P1, number);
        a.op(A::Sub, A::SP, A::SP, 8);
        a.load(A::P2, A::S0, i ? TheirScore : MyScore);
        a.store(A::P2, A::SP);
        a.call("vSprintf");
        a.op(A::Add, A::SP, A::SP, 8);
        a.load(A::P1, A::S0, H);
        a.op(A::Shr, A::P1, A::P1, 1);
        if (i) a.op(A::Sub, A::P1, A::P1, 18);
        else a.op(A::Add, A::P1, A::P1, 4);
        a.set(A::P0, 4);
        a.op(A::Add, A::P2, A::S0, Text);
        a.call("vTextOut");
    }
    a.call("vSetForeColor", color(12, 31, 16));
    a.load(A::P0, A::S0, Mine);
    a.set(A::P1, kLine + 4);
    a.set(A::P2, kPaddle);
    a.set(A::P3, 4);
    a.callLabel("block");
    a.call("vSetForeColor", color(31, 14, 8));
    a.load(A::P0, A::S0, Theirs);
    a.set(A::P1, 256 - kLine - 4);
    a.set(A::P2, kPaddle);
    a.set(A::P3, 4);
    a.callLabel("block");
    a.call("vSetForeColor", color(31, 31, 31));
    a.load(A::P0, A::S0, BallX);
    a.load(A::P1, A::S0, BallY);
    a.set(A::P2, 4);
    a.set(A::P3, 4);
    a.callLabel("block");
    a.leave(3);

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
