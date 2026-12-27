// Tests of the interface: a made-up host presses keys and clicks. With a
// folder as argument, pictures of the screens are written there.
#include <filesystem>
#include <functional>
#include <thread>

#include "asm.h"
#include "check.h"
#include "demo.h"
#include "frontend.h"
#include "png.h"
#include "web_server.h" // last: some systems make macros of names like htonl

using namespace mpx;
using A = Asm;

static const char* const kHome = "test-ui";
static std::string g_pictures;

namespace {
struct FakeHost : Host {
    std::string title, opened, clipboard;
    Session* session = nullptr;
    bool full = false, quitted = false, canBrowse = false;
    int browsed = 0;
    void gameChanged() override {}
    void vibrate(int) override {}
    void refresh() override {}
    void setTitle(const std::string& t) override { title = t; }
    void connect(Session* s) override { session = s; }
    std::string keyName(int code) override { return code == 13 ? "Enter" : code >= 'A' && code <= 'Z' ? std::string(1, char(code)) : "Key " + std::to_string(code); }
    bool browse() override { return browsed++, canBrowse; }
    void openFolder(const std::string& p) override { opened = p; }
    void showFile(const std::string& p) override { opened = p; }
    void openPage(const std::string& p) override { opened = p; }
    void copy(const std::string& s) override { clipboard = s; }
    std::string copied() override { return clipboard; }
    bool fullscreen() const override { return full; }
    void setFullscreen(bool on) override { full = on; }
    void quit() override { quitted = true; }
    bool hasSystemMusic() const override { return true; }
    bool battery(int& percent, bool& charging) override { return percent = 80, charging = false, true; }
};

std::vector<Codes> keyboard() {
    std::vector<Codes> d(actions().size());
    d[0] = {1001}, d[1] = {1002}, d[2] = {1003}, d[3] = {1004}, d[4] = {13, ' ', 'Z'};
    for (int i = 1; i <= 9; i++) d[size_t(6 + i)] = {'0' + i};
    return d;
}

struct Fixture {
    FakeHost host;
    std::unique_ptr<Frontend> ui;
    int w = 402, h = 360;
    explicit Fixture(bool fresh = true, const std::string& home = kHome) {
        if (fresh) {
            std::filesystem::remove_all(home);
            makeDirs(home);
            Settings s(home + "/settings.ini");
            s.set("paddlesAdded", 1), s.set("treasureAdded", 1); // most tests want just one game
            s.set("sameComputer", 1);
        }
        if (!fileExists(home + "/settings.ini")) throw Error("The tests need their settings."); // they must not reach out
        ui = std::make_unique<Frontend>(host, home, keyboard(), "1.2.3");
    }
    void addGame(const char* name, const Bytes& data) { ui->library().addFile(name, data), draw(); }
    const Frontend::Frame& draw() {
        const Frontend::Frame& f = ui->draw(w, h);
        if (f.hasGame) { // where shot() puts it
            const int k = std::max(1, std::min(f.area.w / f.game.width, f.area.h / f.game.height)), gw = f.game.width * k, gh = f.game.height * k;
            ui->placeGame(f.area.x + (f.area.w - gw) / 2, f.area.y + (f.area.h - gh) / 2, gw, gh);
        }
        return f;
    }
    void key(Nav nav, int code = 5000) { draw(), ui->keyDown(code, nav, false), ui->keyUp(code), draw(); }
    void click(int x, int y) { draw(), ui->mouseMove(x, y), ui->click(x, y), draw(); }
    void shot(const std::string& name) {
        const Frontend::Frame& f = draw();
        if (g_pictures.empty()) return;
        std::vector<Color> px = f.canvas->pixels;
        if (f.hasGame) { // as a host does it
            const int k = std::max(1, std::min(f.area.w / f.game.width, f.area.h / f.game.height));
            const int x0 = f.area.x + (f.area.w - f.game.width * k) / 2, y0 = f.area.y + (f.area.h - f.game.height * k) / 2;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    Color& c = px[size_t(y * w + x)];
                    const int u = x - x0, v = y - y0;
                    if (c >> 24) continue;
                    c = u >= 0 && v >= 0 && u < f.game.width * k && v < f.game.height * k ? f.game.pixels[size_t(v / k * f.game.width + u / k)] : f.surround;
                }
        }
        const Bytes b = encodePng(px.data(), w, h, 2);
        writeFile(g_pictures + "/" + name + ".png", b.data(), b.size());
    }
};

Bytes smallGame(const char* title) { // differs by the title, so each has its own id
    Asm a;
    a.word(0x46);
    Bytes b = a.build();
    for (const char* p = title; *p; p++) b.push_back(u8(*p));
    return b;
}
} // namespace

static void testFont() {
    const FontRequest f;
    FontRequest bold;
    bold.bold = true;
    const Glyph& unknown = uiFont().glyph(f, 0x4E00);
    const Bytes question = uiFont().glyph(f, '?').bits;
    CHECK(unknown.bits == question);
    for (u32 c = 33; c < 127; c++) {
        const Glyph g = uiFont().glyph(f, c);
        CHECK(g.width > 0 && g.advance > g.width - 1);
        CHECK(g.top >= 0 && g.top + g.height <= 12);
        CHECK(c == '?' || g.bits != question);
        CHECK_EQ(uiFont().glyph(bold, c).advance > g.advance, true);
    }
    for (u32 c : decodeUtf8("ěščřžýáíéúůďťňÄÖÜßçñøåłŐűąęЖдйёїґ“”…×"))
        CHECK(uiFont().glyph(f, c).bits != question);
    CHECK(uiFont().glyph(f, 0x159).bits != uiFont().glyph(f, 'r').bits);
    setUiFontFallback([](u32 cp, int, Glyph& g) {
        if (cp != 0x4E00) return false;
        g.width = 3, g.height = 1, g.advance = 4, g.bits = {1, 1, 1};
        return true;
    });
    CHECK_EQ(uiFont().glyph(f, 0x4E00).advance, 4);
    setUiFontFallback(nullptr);
    CHECK_EQ(Painter::wrap("one two three", Painter::width("one two")).size(), size_t(2));
    CHECK_EQ(Painter::wrap("a\n\nb", 100).size(), size_t(3));
}

static void testLibrary() {
    Fixture t;
    CHECK_EQ(t.ui->library().games().size(), size_t(1));
    t.shot("library-first");
    t.addGame("Moon.mpn", buildScene3D());
    t.addGame("Very long name of a game that does not fit anywhere [T310].mpn", smallGame("a"));
    for (int i = 0; i < 20; i++) t.addGame(("Game " + std::to_string(i + 10) + ".mpn").c_str(), smallGame(std::to_string(i).c_str()));
    CHECK_EQ(t.ui->library().games().size(), size_t(23));
    t.key(Nav::Home);
    CHECK_EQ(t.ui->selected(), 0);
    t.key(Nav::Up);
    CHECK_EQ(t.ui->selected(), 0);
    t.key(Nav::Down);
    t.click(60, 14 + 26 * 3 + 10); // the fourth row; the first click only picks it
    CHECK_EQ(t.ui->selected(), 3);
    CHECK(!t.host.session);
    t.key(Nav::End);
    CHECK_EQ(t.ui->selected(), 22);
    t.shot("library-many");
    t.ui->wheel(100);
    t.click(60, 20);
    CHECK_EQ(t.ui->selected(), 0);

    t.key(Nav::Delete);
    CHECK(t.ui->dialogOpen());
    t.shot("remove");
    t.key(Nav::Esc);
    CHECK_EQ(t.ui->library().games().size(), size_t(23));
    t.key(Nav::Delete);
    t.key(Nav::Enter);
    CHECK_EQ(t.ui->library().games().size(), size_t(22));
    CHECK(!t.ui->dialogOpen());

    t.key(Nav::Insert); // cannot browse here, so it explains itself
    CHECK_EQ(t.host.browsed, 1);
    CHECK(t.ui->dialogOpen());
    t.key(Nav::Enter);
    CHECK(!t.ui->dialogOpen());
    t.ui->add({"missing.mpn"}, true);
    CHECK(t.ui->dialogOpen());
    t.shot("problem");
    t.key(Nav::Esc);
    CHECK(!t.host.quitted);
    t.key(Nav::Esc);
    CHECK(t.host.quitted);
    while (!t.ui->library().games().empty()) t.key(Nav::Delete), t.key(Nav::Enter);
    t.shot("library-empty");
}

static void testMenus() {
    Fixture t;
    t.key(Nav::F3);
    CHECK(t.ui->menuOpen());
    t.shot("menu");
    t.key(Nav::Digit1); // backlight
    t.key(Nav::Down);
    t.shot("menu-backlight");
    t.key(Nav::Enter);
    CHECK_EQ(std::string(t.ui->theme().name), std::string("Ice blue"));
    CHECK(t.ui->menuOpen()); // back in the menu it came from
    t.key(Nav::Esc);
    CHECK(!t.ui->menuOpen());
    t.click(20, 6); // the volume in the status bar
    CHECK(t.ui->menuOpen());
    t.key(Nav::Digit1);
    CHECK_EQ(t.ui->settings().get("volume", 80), 0);
    CHECK(!t.ui->menuOpen());
    t.key(Nav::F3);
    t.click(5, 100); // beside it
    CHECK(!t.ui->menuOpen());
    t.draw(), t.ui->rightClick(60, 30);
    CHECK(t.ui->menuOpen());
    t.shot("menu-game");
    t.key(Nav::Digit2);
    CHECK(t.host.opened.find("Star Catcher") != std::string::npos);
    t.key(Nav::F3);
    t.key(Nav::Up); // from the first to the last: about
    t.key(Nav::Enter);
    CHECK(t.ui->dialogOpen());
    t.shot("about");
    t.key(Nav::Enter);
    CHECK(t.host.opened.find("https://") == 0);
}

static void testGame() {
    Fixture t;
    t.key(Nav::Enter);
    CHECK(t.host.session != nullptr);
    CHECK_EQ(t.host.title, std::string("Star Catcher"));
    CHECK(t.draw().hasGame);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    CHECK(!t.host.session->paused());
    t.shot("game");
    t.key(Nav::P);
    CHECK(t.host.session->paused());
    t.shot("game-paused");
    t.key(Nav::F3); // pauses as well, and does not forget
    t.shot("game-menu");
    t.key(Nav::Esc);
    CHECK(t.host.session->paused());
    t.key(Nav::P);
    CHECK(!t.host.session->paused());
    t.key(Nav::F3);
    CHECK(t.host.session->paused());
    t.key(Nav::Digit1);
    t.shot("game-phones");
    t.key(Nav::Down);
    t.key(Nav::Enter); // another phone starts the game again
    CHECK(t.host.session && !t.host.session->paused());
    t.key(Nav::F5);
    CHECK(t.host.session->hasState());
    t.key(Nav::F11);
    CHECK(t.host.full);
    CHECK_EQ(t.draw().area.h, t.h);
    t.key(Nav::Esc);
    CHECK(!t.host.full && t.host.session);
    t.key(Nav::F12);
    CHECK(!std::filesystem::is_empty(t.ui->library().screenshotDir()));
    t.ui->setPads({PadStart}, true);
    CHECK(t.host.session->paused());
    t.ui->setPads({}, true);
    t.ui->setPads({PadBack}, true);
    CHECK(!t.host.session);
    t.shot("library-played");

    Asm broken;
    broken.word(0xEE);
    t.ui->play(t.ui->library().addFile("broken.mpn", broken.build()));
    for (int i = 0; i < 200 && t.host.session->status() == Session::Status::Running; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    t.shot("game-failed");
    t.key(Nav::Enter);
    CHECK(t.host.session);
    t.key(Nav::Esc);
    CHECK(!t.host.session);
}

static void testControls() {
    {
        Fixture t;
        t.key(Nav::F2);
        CHECK(t.ui->view() == Frontend::View::Controls);
        t.shot("controls");
        t.key(Nav::F3); // up
        t.key(Nav::F3); // down
        CHECK(t.ui->listening());
        t.shot("controls-waiting");
        t.key(Nav::F5); // has another job
        CHECK(t.ui->listening());
        t.key(Nav::None, 'K');
        CHECK(!t.ui->listening());
        CHECK_EQ(t.ui->keys().owner('K'), 1);
        t.key(Nav::None, 'L'); // only lights up
        CHECK_EQ(t.ui->keys().owner('L'), -1);
        t.key(Nav::F3);
        t.key(Nav::None, 'K'); // moves on to left
        CHECK_EQ(t.ui->keys().owner('K'), 2);
        t.ui->keyDown('K', Nav::None, false);
        t.shot("controls-pressed");
        t.ui->keyUp('K');
        t.key(Nav::F3);
        t.ui->setPads({PadY}, true);
        CHECK_EQ(t.ui->pads().owner(PadY), 3);
        t.ui->setPads({}, true);
        t.key(Nav::F3);
        t.key(Nav::Esc);
        CHECK(t.ui->view() == Frontend::View::Controls && !t.ui->listening());
        t.key(Nav::Esc);
        CHECK(t.ui->view() == Frontend::View::Library);
    }
    Fixture t(false); // they were kept
    CHECK_EQ(t.ui->keys().owner('K'), 2);
    t.key(Nav::F2);
    t.key(Nav::F8);
    t.key(Nav::Enter);
    CHECK_EQ(t.ui->keys().owner('K'), -1);
    CHECK_EQ(t.ui->pads().owner(PadY), -1);
}

// Every screen in every backlight, and in windows of all shapes
static void testSizes() {
    Fixture t;
    t.addGame("Moon.mpn", buildScene3D());
    for (int theme = 0; theme < int(kThemes.size()); theme++) {
        t.ui->settings().set("backlight", theme);
        t.shot("theme-" + std::to_string(theme));
    }
    const int sizes[][2] = {{Frontend::kMinWidth, Frontend::kMinHeight}, {120, 90}, {1000, 120}, {140, 900}, {960, 540}, {1, 1}};
    for (auto& s : sizes) {
        t.w = s[0], t.h = s[1];
        const std::string name = std::to_string(t.w) + "x" + std::to_string(t.h);
        const bool look = t.w >= 300 && t.h >= 200;
        if (look) t.shot("library-" + name);
        t.key(Nav::F3);
        if (look) t.shot("menu-" + name);
        t.key(Nav::Up), t.key(Nav::Enter);
        t.key(Nav::Esc);
        t.key(Nav::F2), t.key(Nav::F3);
        if (look) t.shot("controls-" + name);
        t.key(Nav::Esc), t.key(Nav::Esc);
        t.key(Nav::Enter);
        if (look) t.shot("game-" + name);
        t.key(Nav::Esc);
        CHECK(t.ui->view() == Frontend::View::Library);
        for (int i = 0; i < 40; i++) t.ui->mouseMove(i * t.w / 40, i * 7 % t.h), t.draw();
    }
}

// Two complete programs find each other and play.
static void testTogether() {
    Fixture one, two(true, std::string(kHome) + "-2");
    one.w = 402, two.w = 402;
    auto until = [&](const std::function<bool()>& f) {
        for (int i = 0; i < 500; i++) {
            one.ui->tick(), two.ui->tick();
            if (f()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };
    auto hold = [&](Fixture& f, int code, int ms) {
        f.ui->keyDown(code, code == 13 ? Nav::Enter : code == 1002 ? Nav::Down : Nav::None, false);
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        until([&] { return std::chrono::steady_clock::now() > end; });
        f.ui->keyUp(code);
    };
    using Step = Connection::Step;
    for (Fixture* f : {&one, &two}) {
        const std::string id = f->ui->library().addFile("Twin Paddles.mpn", buildPaddles());
        f->ui->play(id);
        CHECK_EQ(f->host.title, "Twin Paddles");
    }
    hold(one, 1002, 150), hold(one, 1002, 100); // down: "Find a player"
    hold(one, 13, 150);
    CHECK(until([&] { return one.ui->connection() == Step::Searching && one.ui->menuOpen(); }));
    one.shot("players-none");
    one.key(Nav::Esc);
    CHECK(until([&] { return one.ui->connection() == Step::Closed; }));
    CHECK(!one.ui->menuOpen());
    CHECK(one.ui->session() != nullptr); // the game goes on

    hold(two, 13, 150);
    CHECK(until([&] { return two.ui->connection() == Step::Waiting; }));
    two.shot("player-waiting");
    two.key(Nav::Esc);
    CHECK(until([&] { return two.ui->connection() == Step::Closed; }));
    CHECK(two.ui->session() != nullptr);
    hold(two, 1, 100);
    hold(two, 13, 150);
    CHECK(until([&] { return two.ui->connection() == Step::Waiting; }));
    hold(one, 13, 150);
    int place = -1; // in the list, which other tests may be in as well
    CHECK(until([&] {
        const auto all = one.ui->session()->connections();
        const auto c = all.empty() ? nullptr : all.back();
        const std::vector<Player> found = c ? c->players() : std::vector<Player>();
        for (size_t i = 0; i < found.size(); i++)
            if (found[i].game == "Twin Paddles") place = int(i);
        return place >= 0 && one.ui->menuOpen();
    }));
    one.key(Nav::End), one.key(Nav::Home); // never stops at the line below the players
    one.shot("players");
    for (int i = 0; i < place; i++) one.key(Nav::Down);
    one.key(Nav::Enter);
    CHECK(until([&] { return one.ui->connection() == Step::Open && two.ui->connection() == Step::Open; }));
    CHECK(!one.ui->menuOpen());
    hold(one, 1003, 400), hold(two, 1004, 300);
    one.shot("together-1"), two.shot("together-2");
    const std::vector<Color> before = one.ui->session()->picture().pixels;
    hold(two, 1004, 300);
    CHECK(one.ui->session()->picture().pixels != before);
    one.key(Nav::F5);
    CHECK(!one.ui->session()->hasState()); // would leave the other player behind
    two.ui->leaveGame();
    CHECK(until([&] { return one.ui->connection() == Step::Closed; }));
    CHECK(one.ui->session()->status() == Session::Status::Running);
    one.shot("player-left");
}

// A phone with a pen: the mouse draws on its screen.
static void testPen() {
    Asm a;
    a.label("loop");
    a.call("vGetButtonData");
    a.op(A::And, A::G0, A::R0, u32(BtnPen));
    a.jumpIf(A::Eq, A::G0, A::ZERO, "up");
    a.call("vGetPointerPos");
    a.mov(A::S1, A::R0);
    a.call("vSetForeColor", 0x8000001Fu);
    a.op(A::And, A::P0, A::S1, 0xFFFF);
    a.op(A::Shr, A::P1, A::S1, 16);
    a.call("vPlot");
    a.label("up");
    a.call("vFlipScreen", 1u);
    a.jump("loop");
    Fixture t;
    const std::string id = t.ui->library().addFile("Draw.mpn", a.build());
    auto dots = [&] {
        const Picture p = t.ui->session()->picture();
        std::vector<std::pair<int, int>> v;
        for (int y = 0; y < p.height; y++)
            for (int x = 0; x < p.width; x++)
                if (p.pixels[size_t(y * p.width + x)] != p.pixels.back()) v.push_back({x, y});
        return v;
    };
    using Dots = std::vector<std::pair<int, int>>;
    auto rest = [] { std::this_thread::sleep_for(std::chrono::milliseconds(200)); };
    for (int device : {2, 4}) {
        const bool pen = device == 4;
        t.ui->settings().set("device." + id, device);
        t.ui->play(id);
        const Frontend::Frame& f = t.draw();
        const int k = std::max(1, std::min(f.area.w / f.game.width, f.area.h / f.game.height));
        const int left = f.area.x + (f.area.w - f.game.width * k) / 2, top = f.area.y + (f.area.h - f.game.height * k) / 2;
        t.ui->press(left + 30 * k, top + 50 * k), rest();
        CHECK(waitFor([&] { return dots() == (pen ? Dots{{30, 50}} : Dots{}); }));
        t.ui->mouseMove(left - 20, top + 60 * k), rest(); // held, it stops at the edge
        CHECK(waitFor([&] { return dots() == (pen ? Dots{{30, 50}, {0, 60}} : Dots{}); }));
        t.ui->release(), t.ui->mouseMove(left + 9 * k, top + 9 * k), rest();
        CHECK_EQ(dots().size(), size_t(pen ? 2 : 0));
        t.ui->press(left - 5, top + 5), rest(); // beside the screen
        CHECK_EQ(dots().size(), size_t(pen ? 2 : 0));
        t.ui->doubleClick(left + 5, top + 5); // two quick taps
        CHECK_EQ(t.host.full, !pen);
        t.host.full = false;
        t.key(Nav::F3);
        t.ui->press(left + 5, top + 5);
        t.key(Nav::Esc), rest();
        CHECK_EQ(dots().size(), size_t(pen ? 2 : 0));
        t.ui->leaveGame();
    }
}

// Sends "Your turn", then waits for a message and shows a dot in the column
// that its first letter says, or in column 5 if there is none.
static Bytes textGame() {
    Asm a;
    const u32 buffer = a.space(160), to = a.string("+46707360278:duel"), from = a.string(":duel"), hello = a.string("Your turn");
    auto dot = [&](int row) {
        a.call("vSetForeColor", 0x8000001Fu);
        a.mov(A::P0, A::S2), a.set(A::P1, u32(row));
        a.call("vPlot");
        a.call("vFlipScreen", 1u);
    };
    a.address(A::P0, to), a.set(A::P1, 0x205), a.call("vStreamOpen"), a.mov(A::S1, A::R0);
    a.mov(A::P0, A::S1), a.address(A::P1, hello), a.set(A::P2, 9), a.call("vStreamWrite");
    a.op(A::Add, A::S2, A::R0, 1); // 10 when sent, 0 when not
    a.call("vStreamClose", A::S1);
    dot(1);
    a.address(A::P0, from), a.set(A::P1, 0x8105), a.call("vStreamOpen"), a.mov(A::S1, A::R0);
    a.mov(A::P0, A::S1), a.address(A::P1, buffer), a.set(A::P2, 160), a.call("vStreamRead");
    a.set(A::S2, 5);
    a.jumpIf(A::Eq, A::R0, A::ZERO, "none");
    a.address(A::G0, buffer), a.load(A::S2, A::G0);
    a.op(A::And, A::S2, A::S2, 0x3F);
    a.label("none");
    dot(2);
    a.label("on");
    a.call("vFlipScreen", 1u);
    a.jump("on");
    return a.build();
}

static void testTexts() {
    Fixture t;
    const std::string id = t.ui->library().addFile("Duel.mpn", textGame());
    auto until = [&](const std::function<bool()>& f) { return waitFor([&] { t.ui->tick(); return f(); }); };
    auto pause = [&](int ms) { waitFor([&] { t.ui->tick(); return false; }, ms); };
    auto dot = [&](int x, int y) {
        return until([&] {
            const Picture p = t.ui->session()->picture();
            return p.pixels[size_t(y * p.width + x)] != p.pixels.back();
        });
    };
    t.host.clipboard = "secret";
    t.ui->play(id);
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    t.shot("text-out");
    t.key(Nav::Enter);
    CHECK(t.ui->dialogOpen()); // a key pressed by chance
    pause(800);
    t.key(Nav::Enter);
    CHECK(!t.ui->dialogOpen());
    CHECK(dot(10, 1));
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    t.shot("text-in");
    CHECK(t.host.clipboard == "secret");
    pause(800);
    t.key(Nav::Enter); // that is no message
    CHECK(t.ui->dialogOpen());
    t.shot("text-wrong");
    t.key(Nav::Enter);
    CHECK(!t.ui->dialogOpen());
    CHECK(until([&] { return t.ui->dialogOpen(); })); // asks again
    pause(800);
    t.host.clipboard = "BEGIN:EGAMEmvm/duel:Go on\n";
    t.key(Nav::Enter);
    CHECK(!t.ui->dialogOpen());
    CHECK(dot('G' & 0x3F, 2));

    // Copied for a friend
    pause(2600);
    t.key(Nav::F3);
    t.shot("text-menu");
    for (int i = 0; i < 9 && t.ui->menuOpen(); i++) t.key(i < 8 ? Nav::Down : Nav::Enter);
    t.shot("text-choices");
    t.key(Nav::Enter);
    CHECK(t.host.clipboard == "BEGIN:EGAMEmvm/duel:Your turn");
    t.key(Nav::Esc);
    CHECK(!t.ui->menuOpen());
    t.ui->leaveGame();

    // The other answers: not sent, and no more waiting
    t.ui->play(id);
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    pause(800);
    t.key(Nav::Esc);
    CHECK(dot(0, 1));
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    pause(800);
    t.key(Nav::Esc);
    CHECK(dot(5, 2));
    CHECK(!t.ui->dialogOpen());
    t.ui->leaveGame();
    t.ui->play(id); // leaving in the middle of a question
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    t.ui->leaveGame();
    t.ui->play(t.ui->library().addFile("Quits.mpn", smallGame("x")));
    pause(300);
    CHECK(!t.ui->dialogOpen());
}

static void testReport() {
    Asm a;
    a.call("vNobodyKnowsThis");
    a.call("vFlipScreen", 1u);
    a.set(A::RA, 0xEE); // returns to nowhere
    a.enter(0);
    a.leave(0);
    Fixture t;
    t.ui->play(t.ui->library().addFile("Bad.mpn", a.build()));
    CHECK(waitFor([&] { return t.ui->session()->status() != Session::Status::Running; }));
    CHECK(t.ui->session()->status() == Session::Status::Failed);
    t.shot("failed");
    t.key(Nav::F3);
    t.shot("menu-failed");
    t.key(Nav::End), t.key(Nav::Enter);
    CHECK(t.ui->dialogOpen());
    t.shot("report");
    CHECK(std::filesystem::is_empty(std::string(kHome) + "/reports")); // not before the answer
    t.key(Nav::Enter);
    t.shot("report-saved");
    CHECK(t.ui->dialogOpen());
    Bytes b;
    CHECK(readFile(t.host.opened, b));
    const std::string text(b.begin(), b.end());
    if (!g_pictures.empty()) std::cout << text;
    for (const char* s : {"Mophoenix 1.2.3", "Game: Bad", "stopped working", "Error: ", "Phone: Sony Ericsson T610", "Functions missing and used: vNobodyKnowsThis", "Function not implemented"})
        CHECK(text.find(s) != std::string::npos);
    CHECK(text.find(computerName()) == std::string::npos);
    CHECK(fileExists(t.host.opened.substr(0, t.host.opened.size() - 4) + ".png"));
    t.key(Nav::Enter);
    CHECK(t.host.opened.find("/issues/new") != std::string::npos);
    CHECK(!t.ui->dialogOpen());
}

// Four complete programs, one host and three guests
static void testParty() {
    using Step = Connection::Step;
    std::vector<std::unique_ptr<Fixture>> all;
    for (int i = 0; i < 4; i++) {
        all.push_back(std::make_unique<Fixture>(true, std::string(kHome) + "-party" + std::to_string(i)));
        Frontend& ui = *all.back()->ui;
        ui.play(ui.library().addFile("Treasure Rush.mpn", buildTreasure()));
        CHECK_EQ(all.back()->host.title, "Treasure Rush");
    }
    Fixture& host = *all[0];
    auto until = [&](const std::function<bool()>& f, int ms = 8000) {
        return waitFor([&] {
            for (auto& x : all) x->ui->tick();
            return f();
        }, ms);
    };
    auto hold = [&](Fixture& f, int code, int ms) {
        f.ui->keyDown(code, code == 13 ? Nav::Enter : code == 1002 ? Nav::Down : Nav::None, false);
        until([] { return false; }, ms);
        f.ui->keyUp(code);
    };
    until([] { return false; }, 200);
    hold(host, 13, 150);
    CHECK(until([&] { return host.ui->connection() == Step::Waiting; }));
    for (int i = 1; i < 4; i++) {
        Fixture& g = *all[size_t(i)];
        hold(g, 1002, 150), hold(g, 13, 150);
        int place = -1;
        CHECK(until([&] {
            const auto c = g.ui->session()->connections();
            const std::vector<Player> found = c.empty() ? std::vector<Player>() : c.back()->players();
            for (size_t k = 0; k < found.size(); k++)
                if (found[k].game == "Treasure Rush") place = int(k);
            return place >= 0 && g.ui->menuOpen();
        }));
        for (int k = 0; k < place; k++) g.key(Nav::Down);
        g.key(Nav::Enter);
        CHECK(until([&] { return g.ui->connection() == Step::Open && host.ui->players() == i; }));
        // The game of the host goes on while there is room for more.
        CHECK(!host.ui->menuOpen() && host.ui->connection() == Step::Open);
        host.shot("party-joined-" + std::to_string(i));
    }
    for (auto& x : all) {
        const std::vector<Color> before = host.ui->session()->picture().pixels;
        hold(*x, 1001, 250), hold(*x, 1004, 250);
        CHECK(host.ui->session()->picture().pixels != before);
    }
    for (size_t i = 0; i < 4; i++) all[i]->shot("party-" + std::to_string(i));
    all[2]->ui->leaveGame();
    CHECK(until([&] { return host.ui->players() == 2; }));
    host.shot("party-left");
    CHECK(until([&] { return all[1]->ui->players() == 1; }));
    host.key(Nav::F5);
    CHECK(!host.ui->session()->hasState());
    host.ui->leaveGame();
    CHECK(until([&] { return all[1]->ui->players() == 0 && all[3]->ui->players() == 0; }));
    CHECK(all[1]->ui->session()->status() == Session::Status::Running);
}

// Asks for a web page again and again, and shows a frame after each.
static Bytes onlineGame(const std::string& address) {
    Asm a;
    const u32 url = a.string(address), result = a.bytes({16, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    a.label("again");
    a.address(A::P0, url);
    a.set(A::P1, 0x80108);
    a.call("vStreamOpen");
    a.mov(A::S0, A::R0);
    a.mov(A::P0, A::S0);
    a.set(A::P1, 0), a.set(A::P2, 0);
    a.address(A::P3, result);
    a.call("vStreamFrom");
    a.call("vStreamClose", A::S0);
    a.call("vFlipScreen", 0u);
    a.jump("again");
    return a.build();
}

static void testOnline() {
    const std::string page = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
    WebServer server(std::vector<std::string>(5, page));
    Socket quiet(SOCK_STREAM);
    const std::string nobody = "http://127.0.0.1:" + std::to_string(bindSomewhere(quiet)) + "/";
    Fixture t;
    const std::string game = t.ui->library().addFile("Scores.mpn", onlineGame(server.url("/top")));
    const std::string lost = t.ui->library().addFile("Lost.mpn", onlineGame(nobody));
    auto until = [&](const std::function<bool()>& f) { return waitFor([&] { t.ui->tick(); return f(); }); };
    auto pause = [&](int ms) { waitFor([&] { t.ui->tick(); return false; }, ms); };

    // Asks first. A key pressed by chance does not count, and "no" means no.
    t.ui->play(game);
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    t.shot("online-question");
    t.key(Nav::Enter);
    CHECK(t.ui->dialogOpen());
    pause(800);
    CHECK_EQ(int(server.calls), 0);
    t.key(Nav::Esc);
    CHECK(!t.ui->dialogOpen());
    pause(300);
    CHECK(!t.ui->dialogOpen()); // once is enough
    CHECK_EQ(int(server.calls), 0);

    // Another start, another question
    t.ui->play(game);
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    pause(800);
    t.key(Nav::Enter);
    CHECK(until([&] { return server.served >= 3; }));
    CHECK(!t.ui->dialogOpen());
    CHECK_EQ(server.request(0).substr(0, 18), "GET /top HTTP/1.1\r");
    t.ui->leaveGame();

    // Leaving during the question, then a server that is not there
    t.ui->play(lost);
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    t.ui->leaveGame();
    pause(50);
    CHECK(!t.ui->dialogOpen());
    t.ui->play(lost);
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    pause(800);
    t.key(Nav::Enter);
    pause(900);
    t.shot("online-connecting");
    if (t.ui->reaching()) t.key(Nav::Esc); // some systems know at once that nobody is there
    CHECK(t.ui->session() != nullptr);
    pause(2500);
    t.shot("online-nobody");
    t.ui->leaveGame();

    // Switched off, and the list of servers
    t.ui->settings().set("online", 0);
    const size_t calls = server.calls;
    t.ui->play(game);
    pause(300);
    CHECK(!t.ui->dialogOpen());
    CHECK_EQ(size_t(server.calls), calls);
    t.ui->leaveGame();
    t.key(Nav::F3);
    t.shot("online-menu-1");
    int row = 0; // of "Online" in the menu
    for (row = 0; row < 12 && t.host.opened.empty(); row++) {
        while (t.ui->menuOpen()) t.key(Nav::Esc);
        t.key(Nav::F3), t.key(Nav::Home);
        for (int i = 0; i < row; i++) t.key(Nav::Down);
        t.key(Nav::Right);
        t.key(Nav::Digit3);
        if (t.host.opened.find("servers.txt") == std::string::npos) t.host.opened.clear();
    }
    CHECK(fileExists(std::string(kHome) + "/servers.txt"));
    while (t.ui->menuOpen()) t.key(Nav::Esc);
    const std::string list = "127.0.0.1 = localhost:" + std::to_string(server.port) + "\n";
    writeFile(std::string(kHome) + "/servers.txt", reinterpret_cast<const u8*>(list.data()), list.size());
    t.ui->settings().set("online", 1);
    t.ui->play(lost);
    CHECK(until([&] { return t.ui->dialogOpen(); }));
    t.shot("online-replaced");
    pause(800);
    t.key(Nav::Enter);
    CHECK(until([&] { return server.calls > calls; }));
}

int main(int argc, char** argv) {
    if (argc > 1) g_pictures = argv[1];
    const std::pair<const char*, void (*)()> tests[] = {
        {"font", testFont}, {"library", testLibrary}, {"menus", testMenus}, {"game", testGame}, {"controls", testControls}, {"sizes", testSizes}, {"together", testTogether}, {"party", testParty}, {"pen", testPen}, {"report", testReport}, {"texts", testTexts}, {"online", testOnline},
    };
    return runTests(tests);
}
