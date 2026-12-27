// Tests of the parts shared by the desktop programs. They work in a folder
// named "test-home" inside the current one.
#include <chrono>
#include <filesystem>
#include <functional>

#include "asm.h"
#include "bindings.h"
#include "check.h"
#include "demo.h"
#include "library.h"
#include "pack.h"
#include "pack_installer.h"
#include "report.h"
#include "session.h"
#include "settings.h"

using namespace mpx;
using A = Asm;

static const char* const kHome = "test-home";

static bool waitFor(const std::function<bool()>& f) {
    for (int i = 0; i < 300; i++) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

static void testSettings() {
    const std::string file = std::string(kHome) + "/settings.ini";
    {
        Settings s(file);
        CHECK_EQ(s.get("volume", 80), 80);
        s.set("volume", 40);
        s.setList("keys", {1, 22, 333});
        s.set("gone", 1);
        s.erase("gone");
    }
    Settings s(file);
    CHECK_EQ(s.get("volume", 80), 40);
    CHECK_EQ(s.get("gone", 5), 5);
    CHECK(s.getList("keys", {}) == std::vector<int>({1, 22, 333}));
    CHECK(s.getList("other", {7}) == std::vector<int>({7}));
}

static void testLibrary() {
    Library lib(kHome);
    const Bytes demo = buildDemo();
    const std::string source = std::string(kHome) + "/My_Game_[T300]_\xC4\x8D.mpn";
    writeFile(source, demo.data(), demo.size());
    const std::string id = lib.add(source);
    CHECK_EQ(lib.games().size(), 1u);
    CHECK_EQ(lib.add(source), id); // the same game twice is one game
    CHECK_EQ(lib.games().size(), 1u);
    const Game g = *lib.find(id);
    CHECK_EQ(g.title, "Star Catcher");
    CHECK_EQ(g.version, "My Game \xC4\x8D");
    CHECK_EQ(g.device, 0);

    Bytes other = demo;
    other.push_back(0);
    lib.addFile("../../My_Game_[T300]_\xC4\x8D.mpn", other); // same name, other game
    CHECK_EQ(lib.games().size(), 2u);
    for (auto& game : lib.games()) CHECK(game.path.compare(0, lib.gamesDir().size(), lib.gamesDir()) == 0);

    // A packed game is added like any other.
    const Bytes packed = packGame(demo);
    const std::string packedFile = std::string(kHome) + "/Packed.mpn";
    writeFile(packedFile, packed.data(), packed.size());
    const std::string packedId = lib.add(packedFile);
    CHECK(lib.find(packedId) && lib.find(packedId)->title == "Star Catcher");
    lib.remove(packedId);
    CHECK_EQ(lib.games().size(), 2u);

    // Games in installers, also in one inside another.
    const Bytes text = {'h', 'i'}, extra = {1, 2, 3};
    const Bytes sis = makeSis({{0, "!:\\system\\apps\\x\\x.txt", {text}}, {0, "!:\\Mophun\\From Sis.mpn", {packed}}, {0, "!:\\Mophun\\level.mpc", {extra}}});
    Bytes inner = demo;
    inner.push_back(1);
    const Bytes cab = makeCab({{"0GAME.000", makeCeList({"From Cab.mpn", "x.sis"})}, {"FROMCA~1.001", inner}, {"0000000x.002", sis}});
    const std::string sisFile = std::string(kHome) + "/a.sis", cabFile = std::string(kHome) + "/b.CAB";
    writeFile(sisFile, sis.data(), sis.size());
    writeFile(cabFile, cab.data(), cab.size());
    const std::string fromSis = lib.add(sisFile);
    CHECK_EQ(fromSis, packedId);
    CHECK_EQ(lib.find(fromSis)->file, "From Sis.mpn");
    CHECK(fileExists(lib.gamesDir() + "/level.mpc"));
    lib.remove(fromSis);
    const std::string fromCab = lib.add(cabFile);
    CHECK_EQ(lib.find(fromCab)->file, "From Cab.mpn");
    CHECK(lib.find(fromSis) != nullptr); // the one inside
    lib.remove(fromCab);
    lib.remove(fromSis);
    CHECK_EQ(lib.games().size(), 2u);
    const Bytes empty = makeSis({{0, "!:\\x.txt", {text}}});
    writeFile(sisFile, empty.data(), empty.size());
    CHECK(fails([&] { lib.add(sisFile); }));

    const std::string junk = std::string(kHome) + "/junk.zip";
    writeFile(junk, demo.data() + 1, 300);
    CHECK(fails([&] { lib.add(junk); }));
    CHECK(fails([&] { lib.add("does not exist.mpn"); }));

    Picture p{2, 1, {1, 2}}, q;
    CHECK(!lib.loadPicture(g, q));
    lib.storePicture(g, p);
    CHECK(lib.loadPicture(g, q) && q.width == 2 && q.pixels == p.pixels);
    lib.remove(id);
    CHECK_EQ(lib.games().size(), 1u);
}

static void testSession() {
    Library lib(kHome);
    const Game g = *lib.find(lib.addFile("demo.mpn", buildDemo()));
    Session s(lib, g, {});
    CHECK(waitFor([&] { return s.picture().pixels[0] != s.picture().pixels.back(); }));
    const std::vector<Color> title = s.picture().pixels;
    Input fire;
    fire.buttons = BtnFire;
    s.setInput(fire); // shorter than a frame
    s.setInput({});
    CHECK(waitFor([&] { return s.picture().pixels != title; }));

    CHECK(!s.hasState());
    CHECK(fails([&] { s.loadState(); }));
    s.setPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    s.saveState();
    const std::vector<Color> then = s.picture().pixels;
    s.setPaused(false);
    CHECK(waitFor([&] { return s.picture().pixels != then; }));
    s.setPaused(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    s.loadState();
    CHECK(s.picture().pixels == then);
}

// Menus often wait without drawing, first for a press and then for the release.
static void testReleaseWithoutFrames() {
    Asm a;
    a.label("press");
    a.call("vGetButtonData");
    a.jumpIf(A::Eq, A::R0, A::ZERO, "press");
    a.label("release");
    a.call("vGetButtonData");
    a.jumpIf(A::Ne, A::R0, A::ZERO, "release");
    a.word(0x46);
    Library lib(kHome);
    const Game g = *lib.find(lib.addFile("wait.mpn", a.build()));
    Session s(lib, g, {});
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(s.status() == Session::Status::Running);
    Input up;
    up.buttons = BtnUp;
    s.setInput(up);
    s.setInput({});
    CHECK(waitFor([&] { return s.status() == Session::Status::Ended; }));
}

static void testBindings() {
    const std::string file = kHome + std::string("/keys.ini");
    std::vector<Codes> defaults(actions().size());
    defaults[0] = {10, 11};
    defaults[1] = {20};
    defaults[7] = {30}; // phone key 1
    {
        Settings settings(file);
        Bindings keys(settings, "key.", defaults), pads(settings, "pad.", padDefaults());
        Input in;
        keys.apply({10, 30, 99}, in);
        CHECK_EQ(in.buttons, u32(BtnUp));
        CHECK(in.keys == std::set<u32>{'1'});
        pads.apply({PadA, StickLeft, PadRB}, in);
        CHECK_EQ(in.buttons, u32(BtnUp | BtnFire | BtnLeft));
        CHECK_EQ(in.keys.count('#'), 1u);
        CHECK_EQ(keys.add(1, 10), 0); // moves over
        CHECK_EQ(keys.add(1, 10), -1);
        CHECK_EQ(keys.add(4, 50), -1);
        CHECK_EQ(keys.owner(10), 1);
        keys.remove(7, 30);
        pads.add(6, PadY);
    }
    Settings settings(file); // everything was kept
    Bindings keys(settings, "key.", defaults), pads(settings, "pad.", padDefaults());
    CHECK(keys.codes(0) == Codes{11});
    CHECK((keys.codes(1) == Codes{20, 10}));
    CHECK(keys.codes(4) == Codes{50});
    CHECK(keys.codes(7).empty());
    CHECK_EQ(pads.owner(PadY), 6);
    keys.reset();
    CHECK(keys.codes(0) == defaults[0] && keys.codes(4).empty());
    CHECK_EQ(pads.owner(PadY), 6); // a set of its own
}

static void testCrash() {
    Asm a;
    a.word(0xEE);
    Library lib(kHome);
    const Game g = *lib.find(lib.addFile("crash.mpn", a.build()));
    Session s(lib, g, {});
    CHECK(waitFor([&] { return s.status() == Session::Status::Failed; }));
    CHECK(s.error().find("0xEE") != std::string::npos);
    CHECK(fails([&] { s.saveState(); }));
}

static void testTexts() {
    Bytes all;
    for (int i = 0; i < 256; i++) all.push_back(u8(i));
    all.push_back(' ');
    for (const Bytes& b : {all, Bytes{' '}, Bytes{'\\', 'x', '4', '1'}, Bytes{}}) {
        CHECK(unreadable(readable(b)) == b);
        CHECK(unreadable("\xEF\xBB\xBF \r\n" + readable(b) + "\n ") == b);
    }
    CHECK(readable({'H', 'i', ' ', 0xE9, 10}) == "Hi \xC3\xA9\\x0A");
    CHECK(unreadable("\\x4") == (Bytes{'\\', 'x', '4'}));

    Texts t;
    Texts::Message m;
    u8 to[8] = {};
    const u8 hey[] = {'h', 'e', 'y'};
    CHECK(!t.asking(m) && !t.listens() && !t.hungry() && !t.give("A:one"));
    auto out = t.open("123", "A:", false);
    CHECK(!out->send(hey, 3) && !out->send(hey, 3));
    CHECK(t.asking(m) && m.number == "123" && m.text == "A:hey" && m.copy == "A:hey");
    t.answer(true);
    CHECK(!t.asking(m));
    CHECK(out->send(hey, 3) && !out->refused());
    CHECK(!t.asking(m)); // once is enough
    CHECK(!out->send(hey, 2));
    t.answer(false);
    CHECK(out->send(hey, 2) && out->refused());
    CHECK(out->send(to, 3000) == true && out->refused()); // much too long, so nobody is asked
    CHECK(!t.asking(m));
    CHECK(!out->send(hey, 3));
    out.reset(); // the game was left, or a state loaded
    CHECK(!t.asking(m));

    auto in = t.open("", "A:", true), other = t.open("", "B:", true);
    CHECK(t.listens() && !t.hungry() && !in->available());
    CHECK_EQ(in->receive(to, 8), size_t(0));
    CHECK(t.hungry() > 0);
    CHECK(!t.give("one") && !t.give("C:one") && !t.give("A:") && t.give(" A:one\n") && t.give("A:second") && t.give("B:x"));
    CHECK(!t.hungry()); // the game has not looked yet
    CHECK_EQ(in->available(), size_t(3));
    CHECK_EQ(in->receive(to, 8), size_t(3));
    CHECK(!t.hungry() && to[0] == 'o' && to[2] == 'e');
    CHECK_EQ(in->receive(to, 2), size_t(2)); // one message for each call
    CHECK_EQ(in->available(), size_t(0));
    in.reset();
    CHECK(t.give("A:later")); // kept until the game looks again
    in = t.open("", "A:", true);
    CHECK_EQ(in->receive(to, 8), size_t(5));
    CHECK_EQ(other->receive(to, 8), size_t(1));
    CHECK_EQ(in->receive(to, 8), size_t(0));
    t.stopWaiting();
    CHECK(!t.hungry());
    CHECK(in->state() == Link::State::Closed && other->state() == Link::State::Open);
    for (int i = 0; i < 20; i++) CHECK(t.give("B:x"));
    CHECK(!t.give("B:x")); // the inbox is full
}

// Games that play, end, crash, show nothing or lack something
static void testCheck() {
    Library lib(std::string(kHome) + "/checked");
    auto check = [&](const char* name, const Bytes& game) {
        const std::string id = lib.addFile(name, game);
        CheckOptions o;
        o.length = 30000;
        return checkGame(lib, *lib.find(id), o);
    };
    auto says = [](const Check& c, const char* s) {
        for (const std::string& r : c.remarks)
            if (r.find(s) != std::string::npos) return true;
        return false;
    };
    std::vector<Check> all;
    all.push_back(check("Star.mpn", buildDemo()));
    CHECK_EQ(int(all.back().verdict), int(Check::Good));
    CHECK(all.back().remarks.empty());
    CHECK_EQ(all.back().pictures.size(), size_t(4));
    CHECK(all.back().pictures[0].pixels != all.back().pictures[3].pixels);
    CHECK(all.back().frames > 500 && all.back().sound && !all.back().together);
    CHECK(checkGame(lib, *lib.find(lib.addFile("Star.mpn", buildDemo()))).details == checkGame(lib, *lib.find(lib.addFile("Star.mpn", buildDemo()))).details); // the same every time
    all.push_back(check("Paddles.mpn", buildPaddles()));
    CHECK_EQ(int(all.back().verdict), int(Check::Good));
    CHECK(all.back().together);

    Asm quits;
    quits.word(0x46);
    all.push_back(check("Quits.mpn", quits.build()));
    CHECK_EQ(int(all.back().verdict), int(Check::Bad));
    CHECK(says(all.back(), "Ends by itself"));
    Asm falls;
    falls.set(A::RA, 0xEE), falls.enter(0), falls.leave(0);
    all.push_back(check("Falls.mpn", falls.build()));
    CHECK_EQ(int(all.back().verdict), int(Check::Bad));
    CHECK(says(all.back(), "Stopped after 0 s: "));
    Asm waits;
    waits.label("on");
    waits.call("vNever<b>Heard");
    waits.call("vFlipScreen", 1u);
    waits.jump("on");
    waits.call("vNotUsed");
    all.push_back(check("Empty.mpn", waits.build()));
    CHECK_EQ(int(all.back().verdict), int(Check::Bad));
    CHECK(says(all.back(), "stays empty") && says(all.back(), "not implemented: vNever") && says(all.back(), "missing: vNotUsed"));
    CHECK_EQ(all.back().remarks.size(), size_t(3));

    const std::string folder = std::string(kHome) + "/checks";
    CHECK(writeChecks(folder, all, "1.2.3"));
    Bytes b;
    CHECK(readFile(folder + "/index.html", b));
    const std::string page(b.begin(), b.end());
    CHECK(page.find("3 broken") < page.find("2 plays"));
    CHECK(page.find("Falls") < page.find("Paddles"));
    CHECK(page.find("vNever&lt;b&gt;Heard") != std::string::npos && page.find("<b>Heard") == std::string::npos);
    CHECK(fileExists(folder + "/pictures/5-4.png"));
}

int main() {
    std::filesystem::remove_all(kHome);
    makeDirs(kHome);
    const std::pair<const char*, void (*)()> tests[] = {
        {"settings", testSettings}, {"library", testLibrary}, {"session", testSession},
        {"bindings", testBindings}, {"release without frames", testReleaseWithoutFrames}, {"crash", testCrash}, {"check", testCheck}, {"texts", testTexts},
    };
    return runTests(tests);
}
