// Tests of the parts shared by the desktop programs. They work in a folder
// named "test-home" inside the current one.
#include <chrono>
#include <filesystem>
#include <functional>

#include "asm.h"
#include "check.h"
#include "demo.h"
#include "library.h"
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

int main() {
    std::filesystem::remove_all(kHome);
    makeDirs(kHome);
    const std::pair<const char*, void (*)()> tests[] = {
        {"settings", testSettings}, {"library", testLibrary}, {"session", testSession},
        {"release without frames", testReleaseWithoutFrames}, {"crash", testCrash},
    };
    return runTests(tests);
}
