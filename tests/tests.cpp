// Self-contained tests of the emulator core. No game files are needed: the
// programs are assembled here.
#include <cmath>
#include <functional>
#include <iostream>

#include "asm.h"
#include "check.h"
#include "compress.h"
#include "demo.h"
#include "machine.h"
#include "png.h"

using namespace mpx;
using A = Asm;

static Bytes fromHex(const std::string& s) {
    Bytes b;
    for (size_t i = 0; i + 1 < s.size(); i += 2) b.push_back(u8(std::stoi(s.substr(i, 2), nullptr, 16)));
    return b;
}

struct Rig {
    u32 now = 0;
    std::vector<std::string> log;
    std::unique_ptr<Machine> m;
    explicit Rig(const Bytes& game, int device = 2) {
        MachineConfig c;
        c.device = device;
        c.clock = [this] { return now; };
        c.log = [this](const std::string& s) { log.push_back(s); };
        m = std::make_unique<Machine>(std::make_shared<Executable>(game), c);
    }
    // Runs for a while of emulated time; false when the game ended.
    bool play(u32 ms) {
        for (u32 end = now + ms; now < end;) {
            Machine::Stop s = m->run(20000);
            if (s == Machine::Stop::Ended) return false;
            now += s == Machine::Stop::Frame ? 33 : 2;
        }
        return true;
    }
    u32 reg(int r) { return m->cpu().reg[r]; }
};

// Runs a program without loops to its end and hands over the machine.
static std::unique_ptr<Rig> execute(const std::function<void(Asm&)>& body) {
    Asm a;
    body(a);
    a.word(0x46);
    auto r = std::make_unique<Rig>(a.build());
    for (int i = 0; i < 100 && r->m->run(100000) != Machine::Stop::Ended; i++) r->now += 10;
    return r;
}

static void testArithmetic() {
    auto r = execute([](Asm& a) {
        a.set(A::S0, 0x80007FFF); // needs the constant pool
        a.set(A::S1, u32(-7));
        a.op(A::Div, A::S2, A::S1, 2);
        a.op(A::Div, A::S3, A::S1, A::ZERO); // must not trap
        a.op(A::Sar, A::S4, A::S1, 1);
        a.op(A::Shr, A::S5, A::S1, 28);
        a.op(A::Mul, A::S6, A::S1, A::S1);
        a.set(A::S7, 0x80000000);
        a.set(A::G0, u32(-1));
        a.op(A::Div, A::S7, A::S7, A::G0); // overflows on x86
        a.set(A::ZERO, 5);
        a.mov(A::G1, A::ZERO);
        a.set(A::G2, 0x11223344);
        a.word(0x16, A::G2 * 4 + 1, A::G2 * 4 + 3); // byte move inside a register
    });
    CHECK_EQ(r->reg(A::S0), 0x80007FFFu);
    CHECK_EQ(s32(r->reg(A::S2)), -3);
    CHECK_EQ(r->reg(A::S3), 0u);
    CHECK_EQ(s32(r->reg(A::S4)), -4);
    CHECK_EQ(r->reg(A::S5), 15u);
    CHECK_EQ(r->reg(A::S6), 49u);
    CHECK_EQ(r->reg(A::S7), 0x80000000u);
    CHECK_EQ(r->reg(A::G1), 0u);
    CHECK_EQ(r->reg(A::G2), 0x11221144u);
}

static void testControlFlow() {
    auto r = execute([](Asm& a) {
        a.set(A::S0, 10);
        a.set(A::S1, 0);
        a.label("loop");
        a.op(A::Add, A::S1, A::S1, A::S0);
        a.op(A::Sub, A::S0, A::S0, 1);
        a.jumpIf(A::Gt, A::S0, A::ZERO, "loop");
        a.set(A::S2, 77);
        a.callLabel("sub");
        a.jump("end");
        a.label("sub");
        a.enter(3);
        a.set(A::S2, 1);
        a.set(A::G5, 123);
        a.leave(3);
        a.label("end");
    });
    CHECK_EQ(r->reg(A::S1), 55u);
    CHECK_EQ(r->reg(A::S2), 77u); // restored from the stack
    CHECK_EQ(r->reg(A::G5), 123u);
    CHECK_EQ(r->reg(A::SP), r->reg(A::FP));
}

static void testMemoryAndHeap() {
    auto r = execute([](Asm& a) {
        a.call("vNewPtr", 100u);
        a.mov(A::S0, A::R0);
        a.call("vNewPtr", 100u);
        a.mov(A::S1, A::R0);
        a.call("vDisposePtr", A::S0);
        a.call("vNewPtr", 50u);
        a.mov(A::S2, A::R0);
        a.set(A::G0, 0x12345678);
        a.store(A::G0, A::S1, 96);
        a.loadHalf(A::S3, A::S1, 98);
        a.call("vNewPtr", 0x70000000u >> 1);
        a.mov(A::S4, A::R0);
        a.store(A::G0, A::ZERO, 16); // null pointer writes are ignored
        a.load(A::S5, A::ZERO, 16);
    });
    CHECK(r->reg(A::S0) != 0);
    CHECK_EQ(r->reg(A::S2), r->reg(A::S0)); // freed memory is used again
    CHECK_EQ(r->reg(A::S3), 0x1234u);
    CHECK_EQ(r->reg(A::S4), 0u);
    CHECK_EQ(r->reg(A::S5), 0u);
}

static void testStrings() {
    u32 out = 0;
    auto r = execute([&](Asm& a) {
        out = a.space(64);
        u32 fmt = a.string("%05d|%s|%x|%c%%"), word = a.string("abc");
        a.op(A::Sub, A::SP, A::SP, 16);
        a.set(A::G0, u32(-42));
        a.store(A::G0, A::SP, 0);
        a.address(A::G0, word);
        a.store(A::G0, A::SP, 4);
        a.set(A::G0, 0xBEEF);
        a.store(A::G0, A::SP, 8);
        a.set(A::G0, '!');
        a.store(A::G0, A::SP, 12);
        a.address(A::P0, out);
        a.address(A::P1, fmt);
        a.call("vSprintf");
        a.op(A::Add, A::SP, A::SP, 16);
        a.address(A::S0, out);
        a.call("vStrLen", A::S0);
        a.mov(A::S1, A::R0);
    });
    std::string s;
    for (u32 p = r->reg(A::S0); r->m->memory().r8(p); p++) s += char(r->m->memory().r8(p));
    CHECK_EQ(s, "-0042|abc|beef|!%");
    CHECK_EQ(r->reg(A::S1), u32(s.size()));
}

static void testTasksEndProgram() {
    Asm a;
    a.word(0x45); // return from main
    CHECK(Rig(a.build()).m->run(100) == Machine::Stop::Ended);
}

static void testMissingFunction() {
    auto r = execute([](Asm& a) { a.call("vNoSuchThing", 1u); });
    CHECK_EQ(r->m->missingFunctions().count("vNoSuchThing"), 1u);
    CHECK_EQ(r->log.size(), 1u);
}

static void testLoader() {
    CHECK(fails([] { Executable e(Bytes{}); }));
    CHECK(fails([] { Executable e(Bytes(100, 'x')); }));
    Bytes demo = buildDemo();
    Executable e(demo);
    CHECK_EQ(e.info.title, "Star Catcher");
    CHECK_EQ(e.info.vendor, "Mophoenix");
    CHECK_EQ(e.info.version, "1.0");
    CHECK(!e.info.encrypted && !e.info.uses3D);
    Bytes cut(demo.begin(), demo.end() - 200);
    CHECK(fails([&] { Executable x(cut); }));
    Bytes packed = demo;
    packed[11] |= 0x80; // says that it is packed, but is not
    CHECK(fails([&] { Executable x(packed); }));
    CHECK_EQ(guessDevice("Game_[T300].mpn", e.info), 0);
    CHECK_EQ(guessDevice("Game.mpn", e.info), 2);
}

static void testCipher() {
    const u32 key[4] = {0x01234567, 0x89ABCDEF, 0xDEADBEEF, 0x0BADF00D};
    auto encrypt = [&](u32 w) {
        u16 lo = u16(w), hi = u16(w >> 16), sum = 0;
        auto mix = [](u16 v) { return u16((u16(v << 4) ^ (v >> 5)) + v); };
        for (int i = 0; i < 7; i++) {
            lo = u16(lo + (mix(hi) ^ u16(sum + key[sum & 3])));
            sum = u16(sum + 0x79B9);
            hi = u16(hi + (mix(lo) ^ u16(sum + key[(sum >> 11) & 3])));
        }
        return lo | (u32(hi) << 16);
    };
    for (u32 w : {0u, 1u, 0x0000045Cu, 0xFFFFFFFFu, 0x12345678u}) CHECK_EQ(decryptWord(encrypt(w), key), w);
}

static void testZip() {
    // Python's zipfile: "Dir/Game.mpn" deflated, "a.txt" stored.
    Bytes zip = fromHex("504b03041400000008000000210084ed3f590e000000180100000c0000004469722f47616d652e6d706ecbcd2fc828cd"
                        "53c81da572512800504b030414000000000000002100cf622019050000000500000005000000612e747874706c61696e"
                        "504b010214001400000008000000210084ed3f590e000000180100000c00000000000000000000008001000000004469"
                        "722f47616d652e6d706e504b0102140014000000000000002100cf622019050000000500000005000000000000000000"
                        "0000800138000000612e747874504b050600000000020002006d000000600000000000");
    auto list = zipList(zip);
    CHECK_EQ(list.size(), 2u);
    if (list.size() != 2) return;
    std::string expected;
    for (int i = 0; i < 40; i++) expected += "mophun ";
    Bytes game = zipExtract(zip, list[0]), text = zipExtract(zip, list[1]);
    CHECK_EQ(list[0].name, "Dir/Game.mpn");
    CHECK_EQ(std::string(game.begin(), game.end()), expected);
    CHECK_EQ(std::string(text.begin(), text.end()), "plain");
    for (size_t i = 0; i < zip.size(); i++) { // damage must never crash
        Bytes bad = zip;
        bad[i] ^= 0xFF;
        try {
            for (auto& e : zipList(bad)) zipExtract(bad, e);
        } catch (const Error&) {
        }
    }
}

static void testPng() {
    std::vector<Color> px(4, 0xFFFF0000);
    Bytes png = encodePng(px.data(), 2, 2, 3);
    CHECK(png.size() > 50 && png[1] == 'P' && rd32(&png[16]) == 0x06000000);
}

static double loudness(Audio& a, int frames) {
    std::vector<s16> b(size_t(frames) * 2);
    a.render(b.data(), frames);
    double sum = 0;
    for (s16 v : b) sum += double(v) * v;
    return std::sqrt(sum / double(b.size()));
}

static void testAudio() {
    Audio a;
    CHECK(loudness(a, 1000) == 0);
    a.beep(440, 100);
    CHECK(loudness(a, 2205) > 500);
    loudness(a, 8820);
    CHECK(loudness(a, 1000) < 1);
    int h = a.load(std::vector<s16>(800, 12000), 1, 8000, 0, 0);
    CHECK(h > 0);
    CHECK(!a.playMidi(Bytes(40, 1), false));
}

static void testDemoGame() {
    Rig r(buildDemo());
    CHECK(r.play(500));
    CHECK(r.m->frameCount() > 8);
    std::vector<Color> title = r.m->frame();
    CHECK(loudness(r.m->audio(), 22050) > 50); // music
    Input fire;
    fire.buttons = BtnFire;
    r.m->setInput(fire);
    CHECK(r.play(100));
    r.m->setInput({});
    CHECK(r.play(1000));
    CHECK(r.m->frame() != title);
    CHECK(r.m->missingFunctions().empty());

    // From a save state the game continues exactly the same way.
    Bytes state = r.m->saveState();
    const u32 then = r.now;
    CHECK(r.play(2000));
    std::vector<Color> later = r.m->frame();
    r.m->loadState(state);
    r.now = then + 5000; // the clock moved on; the game must not notice
    r.m->loadState(state);
    CHECK(r.play(2000));
    CHECK(r.m->frame() == later);
    // Before version 3, states ended without the tracker music: here the number
    // of songs (none) and the next handle.
    // Version 4 added the wait for another phone at the end.
    Bytes old(state.begin(), state.end() - 16);
    wr32(&old[4], 3);
    r.now = then + 7000;
    r.m->loadState(old);
    CHECK(r.play(2000));
    CHECK(r.m->frame() == later);
    old.resize(old.size() - 8);
    wr32(&old[4], 2);
    r.now = then + 9000;
    r.m->loadState(old);
    CHECK(r.play(2000));
    CHECK(r.m->frame() == later);
    Bytes half(state.begin(), state.begin() + ptrdiff_t(state.size() / 2));
    CHECK(fails([&] { r.m->loadState(half); }));
    CHECK(r.m->frame() == later); // a damaged state changes nothing

    // Every screen size works.
    for (size_t d = 0; d < kDevices.size(); d++) {
        Rig other(buildDemo(), int(d));
        CHECK(other.play(300));
        CHECK_EQ(other.m->screen().width, kDevices[d].width);
    }
}

static void testSaveFiles() {
    const std::string dir = "test-saves";
    auto play = [&](u32 mode, bool write) {
        Asm a;
        u32 name = a.string("../score"), value = a.space(8);
        a.set(A::G0, 4711);
        a.address(A::S0, value);
        if (write) a.store(A::G0, A::S0);
        a.address(A::P0, name);
        a.set(A::P1, mode);
        a.call("vStreamOpen");
        a.mov(A::S1, A::R0);
        a.call(write ? "vStreamWrite" : "vStreamRead", A::S1, A::S0, 4);
        a.load(A::S2, A::S0);
        a.word(0x46);
        MachineConfig c;
        c.saveDir = dir;
        Machine m(std::make_shared<Executable>(a.build()), c);
        m.run(1000);
        return m.cpu().reg[A::S2];
    };
    std::remove((dir + "/" + safeFileName("../score") + ".sav").c_str());
    makeDirs(dir);
    CHECK_EQ(play(0x100, false), 0u);
    play(0xA00, true); // never closed, still written at exit
    CHECK_EQ(play(0x100, false), 4711u);
    CHECK(!fileExists("score.sav")); // stays inside the save folder
}

// Broken games may fail, but only with an Error.
namespace {
struct FakeLink : Link {
    State now = State::Waiting;
    std::string in, out;
    bool full = false, closed = false;
    State state() override { return now; }
    size_t available() override { return in.size(); }
    size_t receive(u8* to, size_t most) override {
        const size_t n = std::min(most, in.size());
        std::copy_n(in.begin(), n, to);
        in.erase(0, n);
        return n;
    }
    bool send(const u8* from, size_t size) override {
        if (full) return false;
        out.append(from, from + size);
        return true;
    }
    void close() override { closed = true, now = State::Closed; }
};
} // namespace

static void testBluetooth() {
    // Waits for a partner, says "hi", reads up to 8 bytes twice and leaves.
    Asm a;
    const u32 data = a.space(64), hi = a.string("hi");
    a.address(A::S0, data);
    a.set(A::P0, 3);
    a.mov(A::P1, A::S0);
    a.call("vGetCaps");
    a.set(A::P0, 0);
    a.set(A::P1, 0x8403);
    a.call("vStreamOpen");
    a.mov(A::S1, A::R0);
    a.call("vStreamMode", A::S1);
    a.store(A::R0, A::S0, 4);
    a.call("vStreamReady", A::S1, 0x300);
    a.store(A::R0, A::S0, 8);
    a.address(A::P1, hi);
    a.mov(A::P0, A::S1);
    a.set(A::P2, 2);
    a.call("vStreamWrite");
    a.store(A::R0, A::S0, 12);
    for (u32 i = 0; i < 2; i++) {
        a.mov(A::P0, A::S1);
        a.op(A::Add, A::P1, A::S0, 32 + i * 8);
        a.set(A::P2, 8);
        a.call("vStreamRead");
        a.store(A::R0, A::S0, 16 + i * 4);
    }
    a.call("vStreamReady", A::S1, 0x300);
    a.store(A::R0, A::S0, 24);
    a.call("vStreamClose", A::S1);
    a.call("vStreamReady", A::S1, 0x300);
    a.store(A::R0, A::S0, 28);
    a.word(0x46);
    const auto exe = std::make_shared<Executable>(a.build());
    const u32 at = Memory::kGuard + ((u32(exe->code.size()) + 0xFFF) & ~0xFFFu) + data;

    auto link = std::make_shared<FakeLink>();
    bool accepted = false;
    MachineConfig c;
    c.link = [&](bool accept, Link*) { return accepted = accept, link; };
    Machine m(exe, c);
    auto run = [&] { return m.run(1000); };
    auto word = [&](u32 i) { return m.memory().r32(at + i * 4); };
    for (int i = 0; i < 3; i++) CHECK(run() == Machine::Stop::Slice);
    CHECK(accepted);
    CHECK_EQ(word(0) >> 16, 0x8019u); // files, Bluetooth, infrared, all through OBEX
    CHECK_EQ(word(1), 0u);            // still waiting
    link->full = true;
    link->now = Link::State::Open;
    run();
    CHECK_EQ(word(1), 0x8403u);
    CHECK_EQ(word(2), 0x200u); // may write, nothing to read
    CHECK_EQ(word(3), 0u);     // no room to write yet
    link->full = false;
    for (int i = 0; i < 3; i++) CHECK(run() == Machine::Stop::Slice);
    CHECK_EQ(link->out, "hi");
    CHECK_EQ(word(3), 2u);
    CHECK_EQ(word(4), 0u); // reading waits
    const Bytes state = m.saveState();
    link->in = "hello";
    run();
    CHECK_EQ(word(4), 5u);
    CHECK_EQ(m.memory().r8(at + 32 + 4), u32('o'));
    link->in = "last";
    link->now = Link::State::Closed; // what was sent before still arrives
    CHECK(run() == Machine::Stop::Ended);
    CHECK_EQ(word(5), 4u);
    CHECK_EQ(word(6), 0x100u); // the end counts as readable
    CHECK_EQ(word(7), 0u);
    CHECK(link->closed);

    // A saved state cannot bring the other phone back: it has left.
    Machine again(exe, c);
    again.loadState(state);
    CHECK(again.run(1000) == Machine::Stop::Ended);
    CHECK_EQ(again.memory().r32(at + 16), 0u);
    CHECK_EQ(again.memory().r32(at + 24), 0x100u);

    // Nobody came, or the phone has no Bluetooth at all
    for (int i = 0; i < 2; i++) {
        link = std::make_shared<FakeLink>();
        link->close();
        if (i) c.link = nullptr;
        Machine alone(exe, c);
        CHECK(alone.run(1000) == Machine::Stop::Ended);
        CHECK_EQ(alone.cpu().reg[A::S1], ~0u);
        CHECK_EQ(alone.memory().r32(at + 16), ~0u);
        CHECK_EQ(alone.memory().r32(at) >> 16, i ? 1u : 0x8019u);
    }
}

static void testPen() {
    // Asks what the phone has, and where the pen is until it touches.
    Asm a;
    const u32 data = a.space(32);
    a.address(A::S0, data);
    a.set(A::G0, 6), a.store(A::G0, A::S0);
    a.set(A::P0, 1);
    a.mov(A::P1, A::S0);
    a.call("vGetCaps");
    a.call("vGetButtonData");
    a.store(A::R0, A::S0, 8);
    a.call("vGetPointerPos");
    a.store(A::R0, A::S0, 12);
    a.word(0x46);
    const Bytes game = a.build();
    for (int device : {2, 4}) {
        Rig r(game, device);
        Input in;
        in.buttons = BtnPen | BtnFire, in.penX = 200, in.penY = 1000;
        r.m->setInput(in);
        while (r.m->run(1000) != Machine::Stop::Ended) {}
        const u32 at = Memory::kGuard + ((u32(r.m->executable().code.size()) + 0xFFF) & ~0xFFFu) + data;
        auto word = [&](u32 byte) { return r.m->memory().r32(at + byte); };
        const bool pen = device == 4;
        CHECK_EQ(word(0), (pen ? 9u : 8u) << 16 | 6);
        CHECK_EQ(word(4) & 255, 12u);
        CHECK_EQ(word(8), u32(pen ? BtnPen | BtnFire : BtnFire));
        CHECK_EQ(word(12), pen ? 319u << 16 | 200 : 0u); // never outside the screen
        CHECK(r.m->unknownFunctions().empty());
    }
}

// The example of the manual, and an answer
static void testTexts() {
    struct Phone : Link {
        std::string sent, answer = "Hi!";
        int asked = 0;
        bool no = false;
        State state() override { return State::Open; }
        size_t available() override { return asked > 2 ? answer.size() : 0; }
        size_t receive(u8* to, size_t most) override {
            if (asked++ < 2) return 0;
            const size_t n = std::min(most, answer.size());
            std::copy_n(answer.begin(), n, to);
            return n;
        }
        bool send(const u8* from, size_t n) override {
            if (asked++ < 2) return false; // still thinking
            sent.assign(from, from + n);
            return true;
        }
        bool refused() override { return no; }
        void close() override {}
    };
    struct Opened { std::string number, mark; bool reads; };
    for (const bool no : {false, true}) {
        Asm a;
        const u32 data = a.space(64);
        a.address(A::S0, data);
        a.set(A::P0, 3), a.mov(A::P1, A::S0), a.call("vGetCaps");
        const std::pair<const char*, u32> names[] = {{"+46707360278:sms", 0x205}, {"123::MYPFX", 0x305}, {":sms", 0x8105}, {"72323", 0x205}, {":sms", 0x205}};
        u32 at = 4;
        for (auto& n : names) {
            a.address(A::P0, a.string(n.first)), a.set(A::P1, n.second), a.call("vStreamOpen");
            a.store(A::R0, A::S0, at), at += 4;
        }
        a.load(A::P0, A::S0, 4), a.address(A::P1, a.string("Testing sms!")), a.set(A::P2, 12), a.call("vStreamWrite");
        a.store(A::R0, A::S0, 24);
        a.load(A::P0, A::S0, 4), a.op(A::Add, A::P1, A::S0, 48), a.set(A::P2, 8), a.call("vStreamRead"); // only for writing
        a.store(A::R0, A::S0, 28);
        a.load(A::P0, A::S0, 12), a.op(A::Add, A::P1, A::S0, 48), a.set(A::P2, 8), a.call("vStreamRead");
        a.store(A::R0, A::S0, 32);
        a.word(0x46);
        const auto exe = std::make_shared<Executable>(a.build());
        const u32 base = Memory::kGuard + ((u32(exe->code.size()) + 0xFFF) & ~0xFFFu) + data;
        std::vector<Opened> opened;
        std::vector<std::shared_ptr<Phone>> phones;
        MachineConfig c;
        c.clock = [] { return 0u; };
        c.texts = [&](const std::string& number, const std::string& mark, bool reads) {
            opened.push_back({number, mark, reads});
            phones.push_back(std::make_shared<Phone>());
            phones.back()->no = no;
            return phones.back();
        };
        Machine m(exe, c);
        for (int i = 0; i < 50 && m.run(10000) != Machine::Stop::Ended; i++) {}
        auto word = [&](u32 byte) { return m.memory().r32(base + byte); };
        CHECK_EQ(opened.size(), size_t(4)); // to nobody is not possible
        CHECK(opened[0].number == "+46707360278" && opened[0].mark == "BEGIN:EGAMEmvm/sms:" && !opened[0].reads);
        CHECK(opened[1].number == "123" && opened[1].mark == "MYPFX:" && opened[1].reads);
        CHECK(opened[2].number.empty() && opened[2].mark == "BEGIN:EGAMEmvm/sms:" && opened[2].reads);
        CHECK(opened[3].number == "72323" && opened[3].mark.empty());
        CHECK_EQ(word(20), ~0u);
        CHECK_EQ(word(24), no ? ~0u : 12u);
        CHECK(phones[0]->sent == "Testing sms!");
        CHECK_EQ(word(28), ~0u);
        CHECK_EQ(word(32), 3u);
        CHECK_EQ(word(48) & 0xFFFFFF, u32('H' | 'i' << 8 | '!' << 16));
        CHECK_EQ(word(0) >> 16 & 0x20, 0x20u);
    }
}

static void testWideText() {
    auto r = execute([](Asm& a) {
        const u32 to = a.space(64), one = a.bytes({'a', 0, 0x59, 1, 0, 0}), two = a.bytes({'b', 0, 0, 0});
        a.address(A::S0, to);
        for (u32 s : {one, two}) a.mov(A::P0, A::S0), a.address(A::P1, s), a.call("vStrCatU");
        a.op(A::Sub, A::S1, A::R0, A::S0); // points at the end
        a.load(A::S2, A::S0), a.load(A::S3, A::S0, 4);
        a.address(A::P0, one), a.address(A::P1, one), a.call("vStrCmpU"), a.mov(A::S4, A::R0);
        a.address(A::P0, one), a.address(A::P1, two), a.call("vStrCmpU"), a.mov(A::S5, A::R0);
        a.mov(A::P0, A::S0), a.address(A::P1, one), a.call("vStrCmpU"), a.mov(A::S6, A::R0);
        a.set(A::P0, 4), a.call("vGetSupportedRenderStates"), a.mov(A::S7, A::R0);
        a.set(A::P0, 99), a.call("vGetSupportedRenderStates");
    });
    CHECK_EQ(r->reg(A::S1), 6u);
    CHECK_EQ(r->reg(A::S2), 0x01590061u);
    CHECK_EQ(r->reg(A::S3), u32('b'));
    CHECK_EQ(r->reg(A::S4), 0u);
    CHECK(s32(r->reg(A::S5)) < 0);
    CHECK(s32(r->reg(A::S6)) > 0);
    CHECK(r->reg(A::S7) != 0);
    CHECK_EQ(r->reg(A::R0), 0u);
    CHECK(r->log.empty());
}

// Seven guests and one too many, without a game
static void testCrowd() {
    std::vector<std::shared_ptr<FakeLink>> made;
    auto make = [&](bool waits, Link*) { return CHECK(waits), made.push_back(std::make_shared<FakeLink>()), made.back(); };
    auto say = [](Crowd& c, const std::string& s) { return c.send(reinterpret_cast<const u8*>(s.data()), s.size()); };
    auto hear = [](Crowd& c, size_t most = 100) {
        u8 b[100];
        const size_t n = c.receive(b, most);
        return std::string(b, b + n);
    };
    s32 id = 0;
    u32 sign = 0;
    Crowd c(true, make);
    CHECK(c.state() == Link::State::Waiting);
    CHECK(!c.news(id, sign));
    for (s32 i = 1; i <= 7; i++) {
        CHECK_EQ(made.size(), size_t(i));
        made.back()->now = Link::State::Open;
        CHECK(c.state() == Link::State::Open);
        CHECK_EQ(c.signs(), u32(Crowd::Joined));
        CHECK_EQ(c.signs(), 0u);
        CHECK(c.news(id, sign));
        CHECK_EQ(id, i);
        CHECK_EQ(sign, u32(Crowd::Joined));
    }
    CHECK_EQ(made.size(), 8u);
    CHECK(made[7]->closed); // no room for an eighth

    // To everybody, to one, to nobody
    CHECK(say(c, "all"));
    CHECK(c.aim(3));
    CHECK(say(c, "you"));
    CHECK(!c.aim(8));
    CHECK(!c.aim(0));
    for (int i = 0; i < 7; i++) CHECK_EQ(made[size_t(i)]->out, i == 2 ? "allyou" : "all");

    // From one at a time, and everybody gets a turn
    made[1]->in = "bbbb", made[4]->in = "ee";
    CHECK_EQ(c.available(), 6u);
    CHECK_EQ(hear(c, 2), "bb");
    CHECK_EQ(c.from(), 2);
    CHECK_EQ(hear(c), "ee");
    CHECK_EQ(c.from(), 5);
    CHECK_EQ(hear(c), "bb");
    CHECK_EQ(hear(c), "");

    // One is slow: the others do not get things twice, and nothing is lost.
    c.aim(Crowd::kEverybody);
    made[0]->full = true;
    CHECK(c.writable());
    const std::string big(40000, 'x');
    for (auto& m : made) m->out.clear();
    CHECK(say(c, big));
    CHECK(!c.writable());
    CHECK(!say(c, big));
    CHECK(!say(c, big));
    CHECK_EQ(made[1]->out.size(), 40000u);
    made[0]->full = false;
    c.state();
    CHECK(say(c, "!"));
    CHECK_EQ(made[0]->out.size(), 40001u);
    CHECK_EQ(made[1]->out.size(), 40001u);

    // One leaves, after its last words; another takes the free number.
    made[3]->in = "bye", made[3]->now = Link::State::Closed;
    c.state();
    CHECK_EQ(c.signs(), 0u);
    CHECK_EQ(hear(c), "bye");
    c.state();
    CHECK_EQ(c.signs(), u32(Crowd::Left));
    CHECK(c.news(id, sign));
    CHECK_EQ(id, 4);
    CHECK_EQ(made.size(), 9u); // open again
    made[8]->now = Link::State::Open;
    c.state();
    CHECK(c.news(id, sign));
    CHECK_EQ(id, 4);
    CHECK_EQ(made.size(), 10u);
    CHECK(made[9]->closed);
    c.dismiss(5);
    CHECK(made[4]->closed);
    for (auto& m : made) m->now = Link::State::Closed;
    CHECK(c.state() == Link::State::Closed); // everybody has gone
    int left = 0;
    while (c.news(id, sign)) left += sign == Crowd::Left;
    CHECK_EQ(left, 7);

    // A guest knows only the host. One who finds nobody is alone.
    std::shared_ptr<FakeLink> host;
    auto join = [&](bool waits, Link*) { return CHECK(!waits), host = std::make_shared<FakeLink>(); };
    Crowd guest(false, join);
    host->now = Link::State::Open;
    CHECK(guest.state() == Link::State::Open);
    CHECK(guest.news(id, sign));
    CHECK_EQ(id, 0);
    CHECK(guest.aim(5));
    CHECK(say(guest, "hi"));
    CHECK_EQ(host->out, "hi");
    guest.close();
    CHECK(host->closed);
    Crowd nobody(false, join);
    host->close();
    CHECK(nobody.state() == Link::State::Closed);
    CHECK(Crowd(true, nullptr).state() == Link::State::Closed);
}

// The same as a game sees it
static void testSeveral() {
    Asm a;
    const u32 data = a.space(128), hi = a.string("hi");
    a.address(A::S0, data);
    a.set(A::P0, 0);
    a.set(A::P1, 0x8309);
    a.call("vStreamOpen");
    a.mov(A::S1, A::R0);
    a.call("vStreamReady", A::S1, 0x300);
    a.store(A::R0, A::S0, 0);
    auto from = [&](u32 size, u32 room, u32 place) { // structure at 32, data at 48
        a.set(A::G0, size), a.store(A::G0, A::S0, 32);
        a.set(A::G0, 77), a.store(A::G0, A::S0, 40);
        a.mov(A::P0, A::S1);
        a.op(A::Add, A::P1, A::S0, 48);
        a.set(A::P2, room);
        a.op(A::Add, A::P3, A::S0, 32);
        a.call("vStreamFrom");
        a.store(A::R0, A::S0, place);
        for (u32 i = 0; i < 2; i++) a.load(A::G0, A::S0, 36 + i * 4), a.store(A::G0, A::S0, place + 4 + i * 4);
    };
    from(12, 8, 64); // who has come
    from(12, 8, 76); // what they say
    from(8, 8, 88);  // the same without news
    a.set(A::G0, 8), a.store(A::G0, A::S0, 32);
    for (u32 i = 0; i < 2; i++) { // an answer to number 1, then to nobody
        a.set(A::G0, i ? 6 : 1), a.store(A::G0, A::S0, 36);
        a.mov(A::P0, A::S1);
        a.address(A::P1, hi);
        a.set(A::P2, 2);
        a.op(A::Add, A::P3, A::S0, 32);
        a.call("vStreamTo");
        a.store(A::R0, A::S0, 4 + i * 4);
    }
    a.set(A::G0, 12), a.store(A::G0, A::S0, 32); // hang up
    a.set(A::G0, 1), a.store(A::G0, A::S0, 36);
    a.set(A::G0, 2), a.store(A::G0, A::S0, 40);
    a.mov(A::P0, A::S1);
    a.set(A::P1, 0), a.set(A::P2, 0);
    a.op(A::Add, A::P3, A::S0, 32);
    a.call("vStreamTo");
    a.store(A::R0, A::S0, 12);
    from(12, 0, 100); // it has left
    a.word(0x46);
    const auto exe = std::make_shared<Executable>(a.build());
    const u32 at = Memory::kGuard + ((u32(exe->code.size()) + 0xFFF) & ~0xFFFu) + data;
    std::vector<std::shared_ptr<FakeLink>> made;
    MachineConfig c;
    c.link = [&](bool, Link*) { return made.push_back(std::make_shared<FakeLink>()), made.back(); };
    Machine m(exe, c);
    auto run = [&] { return m.run(1000); };
    auto word = [&](u32 byte) { return m.memory().r32(at + byte); };
    run();
    CHECK_EQ(made.size(), 1u);
    CHECK_EQ(word(0), 0u);
    made[0]->now = Link::State::Open;
    run();
    CHECK_EQ(word(0), 0x201u); // may write, and somebody has come
    CHECK_EQ(word(64), 0u);
    CHECK_EQ(word(68), 1u);
    CHECK_EQ(word(72), 1u);
    CHECK_EQ(word(76), 0u); // now it waits for what they say
    made[0]->in = "abc";
    const Bytes state = m.saveState();
    run();
    CHECK_EQ(word(76), 3u);
    CHECK_EQ(word(80), 1u);
    CHECK_EQ(word(84), 0u);
    made[0]->in = "de";
    CHECK(run() == Machine::Stop::Ended);
    CHECK_EQ(word(88), 2u);
    CHECK_EQ(word(92), 1u);
    CHECK_EQ(word(96), 77u); // behind the end of the shorter structure
    CHECK_EQ(word(4), 2u);
    CHECK_EQ(made[0]->out, "hi");
    CHECK_EQ(word(8), ~0u);
    CHECK_EQ(word(12), 0u);
    CHECK(made[0]->closed);
    CHECK_EQ(word(104), 1u);
    CHECK_EQ(word(108), 2u);

    m.loadState(state); // the others are gone, and nothing hangs
    CHECK(run() == Machine::Stop::Ended);
    CHECK_EQ(word(76), 0u);
    CHECK_EQ(word(80), ~0u);
}

// Eight machines play a round of Treasure Rush. All of them must see the same.
static void testTreasure() {
    struct Cable : FakeLink {
        Cable* other = nullptr;
        bool send(const u8* from, size_t size) override { return other->in.append(from, from + size), true; }
        void close() override {
            closed = true, now = State::Closed;
            if (other) other->now = State::Closed;
        }
    };
    const auto exe = std::make_shared<Executable>(buildTreasure());
    // The variables are the first data of the game, see treasure.cpp.
    const u32 at = Memory::kGuard + ((u32(exe->code.size()) + 0xFFF) & ~0xFFFu), field = at + 96;
    std::shared_ptr<Cable> door;
    std::vector<std::shared_ptr<Cable>> cables;
    std::vector<std::unique_ptr<Machine>> phones;
    u32 now = 0;
    for (int i = 0; i < 8; i++) {
        MachineConfig c;
        c.clock = [&] { return now; };
        c.link = [&](bool waits, Link*) -> std::shared_ptr<Link> {
            auto made = std::make_shared<Cable>();
            cables.push_back(made);
            if (waits) return door = made;
            made->other = door.get(), door->other = made.get();
            made->now = door->now = Link::State::Open;
            return made;
        };
        phones.push_back(std::make_unique<Machine>(exe, c));
    }
    auto word = [&](int phone, u32 byte) { return s32(phones[size_t(phone)]->memory().r32(field + byte)); };
    auto points = [&](int phone, int player) { return word(phone, 16 + u32(player) * 12 + 8); };
    auto step = [&](int phone, u32 buttons) {
        Input in;
        in.buttons = buttons;
        phones[size_t(phone)]->setInput(in);
        phones[size_t(phone)]->run(100000);
    };
    auto frames = [&](int n, const std::function<u32(int)>& buttons) {
        for (; n > 0; n--) {
            now += 35;
            for (int i = 0; i < 8; i++)
                if (phones[size_t(i)]) step(i, buttons(i));
        }
    };
    auto idle = [](int) { return 0u; };
    frames(3, idle);
    frames(3, [](int i) { return i ? u32(BtnDown) : 0u; });
    for (int i = 0; i < 8; i++) { // one after the other, so that the numbers are known
        frames(3, [&](int k) { return k == i ? u32(BtnFire) : 0u; });
        frames(3, idle);
    }
    for (int i = 0; i < 8; i++) {
        CHECK_EQ(word(i, 0), i);
        for (int k = 0; k < 8; k++) CHECK_EQ(points(i, k), 0);
    }

    // Number 5 runs for the treasure, the others stand still.
    auto run = [&](int i) {
        if (i != 5) return 0u;
        const s32 x = word(5, 4) - word(5, 16 + 5 * 12), y = word(5, 8) - word(5, 16 + 5 * 12 + 4);
        return u32((x > 5 ? BtnRight : x < -5 ? BtnLeft : 0) | (y > 5 ? BtnDown : y < -5 ? BtnUp : 0));
    };
    for (int n = 0; n < 2000 && word(0, 12) < 0; n++) frames(1, run);
    frames(2, idle);
    for (int i = 0; i < 8; i++) {
        CHECK_EQ(word(i, 12), 5);
        CHECK_EQ(points(i, 5), 10);
    }
    CHECK(phones[5]->screen().pixels != phones[4]->screen().pixels); // "You win!"

    phones[3] = nullptr; // leaves
    frames(120, idle);   // and another round begins
    for (int i = 0; i < 8; i++) {
        if (i == 3) continue;
        CHECK_EQ(word(i, 12), -1);
        for (int k = 0; k < 8; k++) CHECK_EQ(points(i, k), k == 3 ? -1 : 0);
    }
    phones[0] = nullptr; // without the host, all are back at the title
    frames(80, idle);
    for (int i = 1; i < 8; i++)
        if (i != 3) CHECK(phones[size_t(i)]->screen().pixels == phones[1]->screen().pixels);
}

struct FakeServer : FakeLink {
    u32 toAddress = 0, toPort = 0;
    std::string lines;
    bool asked = false, answered = false;
    void sender(u32& a, u32& p) override { a = 0x01020304, p = 99; }
    void aim(u32 a, u32 p) override { toAddress = a, toPort = p; }
    void setHeaders(const std::string& s) override { lines = s; }
    void finish() override { asked = true; }
    bool answer(u32& code, u32& length) override { return answered ? code = 200, length = 5, true : false; }
    std::string headers() override { return "A: b\r\n"; }
};

// The examples of the manual: a web request, and datagrams
static void testOnline() {
    Asm a;
    const u32 data = a.space(96), url = a.string("http://foo.com/x"), headers = a.string("X: 1");
    a.address(A::S0, data);
    a.set(A::P0, 3);
    a.mov(A::P1, A::S0);
    a.call("vGetCaps");
    a.address(A::P0, url);
    a.set(A::P1, 0x10308); // POST
    a.call("vStreamOpen");
    a.mov(A::S1, A::R0);
    a.set(A::P0, 12), a.store(A::P0, A::S0, 32);
    a.set(A::P0, 0), a.store(A::P0, A::S0, 36);
    a.address(A::P0, headers), a.store(A::P0, A::S0, 40);
    a.mov(A::P0, A::S1);
    a.address(A::P1, url);
    a.set(A::P2, 4);
    a.op(A::Add, A::P3, A::S0, 32);
    a.call("vStreamTo");
    a.store(A::R0, A::S0, 4);
    a.set(A::P0, 1), a.store(A::P0, A::S0, 36); // now for the result
    a.mov(A::P0, A::S1);
    a.set(A::P1, 0), a.set(A::P2, 0);
    a.op(A::Add, A::P3, A::S0, 32);
    a.call("vStreamFrom");
    a.store(A::R0, A::S0, 8);
    a.set(A::P0, 0), a.store(A::P0, A::S0, 36); // and the headers
    a.mov(A::P0, A::S1);
    a.op(A::Add, A::P1, A::S0, 64);
    a.set(A::P2, 5);
    a.op(A::Add, A::P3, A::S0, 32);
    a.call("vStreamFrom");
    a.store(A::R0, A::S0, 12);
    a.mov(A::P0, A::S1);
    a.op(A::Add, A::P1, A::S0, 72);
    a.set(A::P2, 8);
    a.call("vStreamRead");
    a.store(A::R0, A::S0, 16);
    a.call("vStreamClose", A::S1);

    a.set(A::P0, 0);
    a.set(A::P1, 0x04D28302); // UDP at port 1234, from anybody
    a.call("vStreamOpen");
    a.mov(A::S1, A::R0);
    a.mov(A::P0, A::S1);
    a.op(A::Add, A::P1, A::S0, 80);
    a.set(A::P2, 8);
    a.op(A::Add, A::P3, A::S0, 48);
    a.call("vStreamFrom");
    a.store(A::R0, A::S0, 20);
    a.mov(A::P0, A::S1);
    a.address(A::P1, url);
    a.set(A::P2, 3);
    a.op(A::Add, A::P3, A::S0, 48);
    a.call("vStreamTo");
    a.store(A::R0, A::S0, 24);
    a.word(0x46);
    const auto exe = std::make_shared<Executable>(a.build());
    const u32 at = Memory::kGuard + ((u32(exe->code.size()) + 0xFFF) & ~0xFFFu) + data;

    std::vector<OnlineRequest> requests;
    std::vector<std::shared_ptr<FakeServer>> servers = {std::make_shared<FakeServer>(), std::make_shared<FakeServer>()};
    MachineConfig c;
    c.online = [&](const OnlineRequest& r) { return requests.push_back(r), servers.at(requests.size() - 1); };
    Machine m(exe, c);
    auto run = [&] { return m.run(2000); };
    auto word = [&](u32 i) { return m.memory().r32(at + i * 4); };
    run();
    CHECK_EQ(word(0) >> 16, 0x87u); // files, TCP, UDP and the web
    CHECK_EQ(requests.size(), 1u);
    CHECK(requests[0].kind == OnlineRequest::Web && requests[0].method == OnlineRequest::Post && !requests[0].noData);
    CHECK_EQ(requests[0].name, "http://foo.com/x");
    FakeServer& web = *servers[0];
    web.now = Link::State::Open;
    run();
    CHECK_EQ(web.lines, "X: 1");
    CHECK_EQ(web.out, "http");
    CHECK_EQ(word(1), 4u);
    CHECK(web.asked);
    CHECK_EQ(word(2), 0u);
    CHECK_EQ(word(10), at - data + headers); // not there yet: still the old structure
    web.answered = true;
    web.in = "hello";
    run();
    CHECK_EQ(word(2), 0u);
    CHECK_EQ(word(10), 200u);
    CHECK_EQ(word(11), 5u);
    CHECK_EQ(word(3), 4u);
    CHECK_EQ(word(16), rd32(reinterpret_cast<const u8*>("A: b")));
    CHECK_EQ(word(17), 0u);
    CHECK_EQ(word(4), 5u);
    CHECK(web.closed);

    CHECK_EQ(requests.size(), 2u);
    CHECK(requests[1].kind == OnlineRequest::Udp && requests[1].waits);
    CHECK_EQ(int(requests[1].port), 1234);
    CHECK_EQ(requests[1].name, "");
    servers[1]->now = Link::State::Open;
    run();
    servers[1]->in = "abc";
    CHECK(run() == Machine::Stop::Ended);
    CHECK_EQ(word(5), 3u);
    CHECK_EQ(word(13), 0x01020304u);
    CHECK_EQ(word(14), 99u);
    CHECK_EQ(servers[1]->toAddress, 0x01020304u); // the answer goes back
    CHECK_EQ(servers[1]->toPort, 99u);
    CHECK_EQ(word(6), 3u);

    // Without a network: every call fails, and the game goes on
    c.online = nullptr;
    Machine alone(exe, c);
    CHECK(alone.run(2000) == Machine::Stop::Ended);
    CHECK_EQ(alone.memory().r32(at) >> 16, 1u);
    for (u32 i : {1u, 2u, 3u, 4u, 5u, 6u}) CHECK_EQ(alone.memory().r32(at + i * 4), ~0u);

    // A state saved while the game waits, loaded when the server is gone
    requests.clear();
    servers = {std::make_shared<FakeServer>(), std::make_shared<FakeServer>()};
    servers[0]->now = Link::State::Open;
    c.online = [&](const OnlineRequest& r) { return requests.push_back(r), servers.at(requests.size() - 1); };
    Machine first(exe, c);
    first.run(2000);
    const Bytes state = first.saveState();
    c.online = nullptr;
    Machine second(exe, c);
    second.loadState(state);
    CHECK(second.run(2000) == Machine::Stop::Ended);
    CHECK_EQ(second.memory().r32(at + 8), ~0u);
}

// Settings and flags are at the end of a state. Whatever is written over them,
// loading either refuses it or leaves something that can go on.
static void testDamagedStates() {
    Archive odd(true, Bytes{190, 0, 1});
    bool flags[3];
    for (bool& f : flags) odd.io(f);
    u8 raw[3];
    std::memcpy(raw, flags, 3);
    CHECK(raw[0] == 1 && raw[1] == 0 && raw[2] == 1);

    Asm a;
    a.label("again");
    a.call("vFlipScreen", 0u);
    a.jump("again");
    Rig r(a.build());
    CHECK(r.play(100));
    const Bytes state = r.m->saveState();
    int loaded = 0;
    for (size_t i = 1; i <= 1400; i++) {
        Bytes bad = state;
        bad[bad.size() - i] = 190;
        try {
            r.m->loadState(bad);
            loaded++;
        } catch (const Error&) {
        }
        try {
            r.m->run(50);
        } catch (const Error&) {
        }
    }
    CHECK(loaded > 100);
    r.m->loadState(state);
    CHECK(r.play(100));
}

static void testDamagedGames() {
    const Bytes demo = buildDemo();
    u32 seed = 12345;
    auto random = [&] { return seed = seed * 1664525 + 1013904223, seed >> 8; };
    int ran = 0;
    for (int round = 0; round < 600; round++) {
        Bytes bad = demo;
        for (u32 n = 1 + random() % 6; n; n--) bad[random() % bad.size()] = u8(random());
        try {
            Rig r(bad);
            for (int i = 0; i < 12; i++) {
                if (r.m->run(20000) == Machine::Stop::Ended) break;
                r.now += 33;
                loudness(r.m->audio(), 64);
            }
            ran++;
        } catch (const Error&) {
        } catch (const std::bad_alloc&) {
        }
    }
    CHECK(ran > 100);
}

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"arithmetic", testArithmetic}, {"control flow", testControlFlow}, {"memory and heap", testMemoryAndHeap},
        {"strings", testStrings}, {"end of program", testTasksEndProgram}, {"missing function", testMissingFunction},
        {"loader", testLoader}, {"cipher", testCipher}, {"zip", testZip}, {"png", testPng}, {"audio", testAudio},
        {"demo game", testDemoGame}, {"save files", testSaveFiles}, {"bluetooth", testBluetooth}, {"pen", testPen}, {"wide text", testWideText}, {"texts", testTexts}, {"crowd", testCrowd}, {"several players", testSeveral}, {"treasure", testTreasure}, {"online", testOnline}, {"damaged states", testDamagedStates}, {"damaged games", testDamagedGames},
    };
    return runTests(tests);
}
