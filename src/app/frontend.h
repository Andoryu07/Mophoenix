// The whole interface: library, player bars, menus and the controls screen.
// It looks like the display of a phone and is the same on every system. The
// host shows the result and passes on what the user does.
#pragma once
#include <chrono>
#include <map>
#include <memory>

#include "bindings.h"
#include "painter.h"
#include "session.h"
#include "settings.h"

namespace mpx {

// What a key means to the interface, next to its code for the game.
enum class Nav {
    None, Up, Down, Left, Right, Enter, Esc, Delete, Insert, Home, End, PageUp, PageDown, F2, F3, F5, F8, F11, F12,
    Reserved, // may not be used for a phone button
    P, Pause, Tab,
    Digit0, Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9,
};

struct Host {
    virtual ~Host() = default;
    // From any thread
    virtual void gameChanged() = 0;
    virtual void vibrate(int ms) = 0;
    // From the interface
    virtual void refresh() = 0; // draw again soon
    virtual void setTitle(const std::string& title) = 0;
    virtual void connect(Session* session) = 0; // sound; null before the session goes away
    virtual std::string keyName(int code) = 0;
    virtual bool browse() = 0; // asks for games and calls add(); false when the system cannot
    virtual void openFolder(const std::string& path) = 0;
    virtual void showFile(const std::string& path) = 0;
    virtual void openPage(const std::string& url) = 0;
    virtual void copy(const std::string& text) = 0; // to the clipboard
    virtual std::string copied() = 0;               // from there; only when the player says so
    virtual bool fullscreen() const = 0;
    virtual void setFullscreen(bool on) = 0;
    virtual void quit() = 0; // Esc in the library
    virtual bool hasSystemMusic() const { return false; }
    virtual void musicChanged() {}
    virtual bool battery(int& percent, bool& charging) { return false; }
};

class Frontend {
public:
    Frontend(Host& host, const std::string& root, std::vector<Codes> keys, std::string version);
    ~Frontend();

    // What to show: the canvas, over the game's picture where it is transparent.
    struct Frame {
        const Screen* canvas = nullptr;
        bool hasGame = false;
        Picture game;
        Box area;           // of the game, in canvas pixels
        Color surround = 0; // around the picture
        int scaling = 0;    // 0 whole multiples, 1 fill, 2 fill and smooth
    };
    const Frame& draw(int width, int height);
    static constexpr int kMinWidth = 300, kMinHeight = 220;

    void keyDown(int code, Nav nav, bool repeat);
    void keyUp(int code);
    void releaseKeys();
    void setPads(const std::set<int>& pads, bool connected);
    void placeGame(double x, double y, double w, double h) { place_ = {x, y, w, h}; } // where the host shows it, in canvas pixels
    void mouseMove(int x, int y);
    void press(int x, int y); // the left button goes down, for phones with a pen
    void release();
    void click(int x, int y);
    void rightClick(int x, int y);
    void doubleClick(int x, int y);
    void wheel(int steps); // positive is up
    void setMinimised(bool on) { minimised_ = on, sync(); }
    void tick(); // often

    void add(const std::vector<std::string>& files, bool start);
    void play(const std::string& id);
    void leaveGame();
    void toast(const std::string& s);
    void problem(const std::string& s);

    Library& library() { return library_; }
    Settings& settings() { return settings_; }
    Session* session() { return session_.get(); }
    const Theme& theme() const;

    // For tests
    enum class View { Library, Game, Controls };
    View view() const { return view_; }
    int selected() const { return selected_; }
    bool menuOpen() const { return !menus_.empty(); }
    bool dialogOpen() const { return dialog_ != nullptr; }
    bool listening() const { return listening_; }
    Connection::Step connection() const { return step_; }
    int players() const { return players_; }
    bool reaching() const { return reaching_ != nullptr; }
    const Bindings& keys() const { return keys_; }
    const Bindings& pads() const { return padKeys_; }

private:
    using Action0 = std::function<void()>;
    struct Item {
        Icon icon;
        std::string label, value;
        bool more = false, ticked = false;
        Action0 run;
    };
    struct Menu {
        std::string title;
        std::function<std::vector<Item>()> items;
        int selected = 0, first = 0;
        bool players = false; // closing it gives up the search
    };
    struct Dialog {
        Icon icon;
        std::string title, text, yes, no;
        Action0 run, refuse;
        std::shared_ptr<Online> about; // the connection in question
        bool sudden = false;           // comes in the middle of a game
    };
    struct Hot {
        Box box;
        Action0 left, right;
    };
    struct Softkey {
        std::string key, label;
        Action0 run;
        bool enabled = true;
    };
    struct Thumb {
        bool loaded = false, exists = false;
        Picture tiny, full; // tiny for the list
    };

    void drawStatus(Painter& p);
    void drawSoftkeys(Painter& p);
    void drawLibrary(Painter& p, const Box& area);
    void drawDetails(Painter& p, const Box& area);
    void drawGame(Painter& p, const Box& area);
    void drawControls(Painter& p, const Box& area);
    void drawPhone(Painter& p, const Box& area);
    int drawKeys(Painter& p, Bindings& b, int x, int y, int right, bool pad);
    void drawMenu(Painter& p, int bottom);
    void drawDialog(Painter& p, int bottom);
    void drawWaiting(Painter& p, int bottom);
    std::vector<Softkey> softkeys();
    void hot(const Box& b, Action0 left, Action0 right = nullptr) { hots_.push_back({b, std::move(left), std::move(right)}); }
    bool over(const Box& b) const { return !covered_ && b.has(mouseX_, mouseY_); }
    const Hot* hotAt(int x, int y) const;
    bool touches(int x, int y) const;
    void movePen(int x, int y);

    void openMenu(std::string title, std::function<std::vector<Item>()> items);
    void closeMenus() { menus_.clear(), sync(); }
    void back();
    void chooseItem(int index);
    void menuKey(Nav nav);
    void mainMenu();
    void gameMenu();
    void choices(const std::string& title, const std::vector<std::string>& labels, int current, std::function<void(int)> chosen);
    void ask(Dialog d);
    void answer(bool yes);

    void libraryKey(Nav nav, bool repeat);
    void gameKey(int code, Nav nav);
    void select(int index);
    void openControls();
    void closeControls();
    void controlsKey(int code, Nav nav);
    void chooseButton(int index);
    void bind(Bindings& to, int code, const std::string& name);
    void askRemove();
    void askReset();
    void addGames();
    void about();
    void saveState(bool load);
    void screenshot();
    void askReport();
    void saveReport();
    void togglePause();
    void watchConnection();
    void choosePlayer();
    void watchOnline();
    void askOnline(const std::shared_ptr<Online>& o);
    void onlineMenu();
    void watchTexts();
    void textMenu();
    void giveText();
    std::string serversFile() const { return library_.root() + "/servers.txt"; }
    void giveUp();
    bool waiting() const { return reaching_ || step_ == Connection::Step::Waiting || step_ == Connection::Step::Connecting; }
    bool together() const { return players_ > 0; }
    int dots() const; // 1 to 3, by the time
    void toggleFullscreen();
    void sync(); // tells the game what it may hear and whether it runs
    int deviceFor(const Game& g) const;
    const Game* current() const;
    Thumb& thumb(const Game& g);
    void redraw() { host_.refresh(); }

    Host& host_;
    std::string version_;
    Library library_;
    Settings settings_;
    Bindings keys_, padKeys_;
    std::unique_ptr<Session> session_;
    std::unique_ptr<Screen> canvas_;
    Frame frame_;

    View view_ = View::Library, before_ = View::Library;
    std::vector<Menu> menus_;
    std::unique_ptr<Dialog> dialog_;
    std::vector<Hot> hots_;
    std::map<std::string, Thumb> thumbs_;
    int mouseX_ = -1, mouseY_ = -1;
    struct { double x, y, w, h; } place_ = {};
    bool pen_ = false;
    int penX_ = 0, penY_ = 0;
    bool covered_ = false; // something in front takes the mouse
    int selected_ = 0, first_ = 0, rows_ = 1;
    int chosen_ = -1;    // button picked in the controls screen
    int tabKey_ = 0;     // the code of Tab, which plays fast
    bool listening_ = false, userPaused_ = false, minimised_ = false, padConnected_ = false;
    std::set<int> down_, pads_;
    std::shared_ptr<Connection> connection_; // the one that matters most, of the running game
    std::vector<std::pair<std::shared_ptr<Connection>, Connection::Step>> seen_; // all of them
    int players_ = 0; // who are connected
    Connection::Step step_ = Connection::Step::Closed;
    int shownDots_ = 0;
    std::shared_ptr<Online> reaching_; // takes a while to connect, or waits
    std::chrono::steady_clock::time_point calmSince_{}, askedAt_{};
    bool online_ = false;
    std::string lastText_; // what the game wanted to send, to copy
    bool textHint_ = false;
    std::string toast_, clock_;
    std::chrono::steady_clock::time_point toastUntil_{};
};

} // namespace mpx
