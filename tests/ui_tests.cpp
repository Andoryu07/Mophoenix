// Tests of the interface: a made-up host presses keys and clicks. With a
// folder as argument, pictures of the screens are written there.
#include <filesystem>
#include <thread>

#include "asm.h"
#include "check.h"
#include "demo.h"
#include "frontend.h"
#include "png.h"

using namespace mpx;

static const char* const kHome = "test-ui";
static std::string g_pictures;

namespace {
struct FakeHost : Host {
    std::string title, opened;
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
    explicit Fixture(bool fresh = true) {
        if (fresh) std::filesystem::remove_all(kHome);
        ui = std::make_unique<Frontend>(host, kHome, keyboard(), "1.2.3");
    }
    void addGame(const char* name, const Bytes& data) { ui->library().addFile(name, data), draw(); }
    const Frontend::Frame& draw() { return ui->draw(w, h); }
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

int main(int argc, char** argv) {
    if (argc > 1) g_pictures = argv[1];
    const std::pair<const char*, void (*)()> tests[] = {
        {"font", testFont}, {"library", testLibrary}, {"menus", testMenus}, {"game", testGame}, {"controls", testControls}, {"sizes", testSizes},
    };
    return runTests(tests);
}
