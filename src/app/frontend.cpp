#include "frontend.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <utility>

#include "demo.h"
#include "png.h"

namespace mpx {

namespace {
constexpr int kStatusHeight = 14, kSoftHeight = 17, kRow = 26, kItem = 15;
constexpr char kPage[] = "https://github.com/Andoryu07/Mophoenix";
#ifdef _WIN32
constexpr char kSystem[] = "Windows";
#else
constexpr char kSystem[] = "Linux";
#endif

std::tm localTime() {
    const std::time_t now = std::time(nullptr);
    std::tm t = {};
#ifdef _WIN32
    localtime_s(&t, &now);
#else
    localtime_r(&now, &t);
#endif
    return t;
}
std::string format(const char* pattern) {
    const std::tm t = localTime();
    char b[40];
    return std::string(b, std::strftime(b, sizeof b, pattern, &t));
}
} // namespace

Frontend::Frontend(Host& host, const std::string& root, std::vector<Codes> keys, std::string version)
    : host_(host), version_(std::move(version)), library_(root), settings_(root + "/settings.ini"), keys_(settings_, "key.", std::move(keys)),
      padKeys_(settings_, "pad.", padDefaults()) {
    if (!settings_.get("demoAdded", 0)) {
        settings_.set("demoAdded", 1);
        try {
            library_.addFile("Star Catcher.mpn", buildDemo());
        } catch (const Error&) {
        }
    }
    if (!settings_.get("paddlesAdded", 0)) {
        settings_.set("paddlesAdded", 1);
        try {
            library_.addFile("Twin Paddles.mpn", buildPaddles());
        } catch (const Error&) {
        }
    }
    if (!settings_.get("treasureAdded", 0)) {
        settings_.set("treasureAdded", 1);
        try {
            library_.addFile("Treasure Rush.mpn", buildTreasure());
        } catch (const Error&) {
        }
    }
}

Frontend::~Frontend() { leaveGame(); }

const Theme& Frontend::theme() const { return kThemes[size_t(clampv(settings_.get("backlight", 0), 0, int(kThemes.size()) - 1))]; }

int Frontend::deviceFor(const Game& g) const { return clampv(settings_.get("device." + g.id, g.device), 0, int(kDevices.size()) - 1); }

const Game* Frontend::current() const {
    const auto& games = library_.games();
    return selected_ >= 0 && selected_ < int(games.size()) ? &games[size_t(selected_)] : nullptr;
}

Frontend::Thumb& Frontend::thumb(const Game& g) {
    Thumb& t = thumbs_[g.id];
    if (!t.loaded) {
        t.loaded = true;
        t.exists = library_.loadPicture(g, t.full);
        if (t.exists) {
            // The middle of the picture, as a square
            const int side = std::min(t.full.width, t.full.height), x0 = (t.full.width - side) / 2, y0 = (t.full.height - side) / 2;
            Picture square{side, side, {}};
            for (int y = 0; y < side; y++) {
                const auto row = t.full.pixels.begin() + ptrdiff_t(y0 + y) * t.full.width + x0;
                square.pixels.insert(square.pixels.end(), row, row + side);
            }
            t.tiny = resize(square, 20, 20);
        }
    }
    return t;
}

// ----------------------------------------------------------------- drawing

const Frontend::Frame& Frontend::draw(int width, int height) {
    width = std::max(width, 120), height = std::max(height, 90);
    if (!canvas_ || canvas_->width != width || canvas_->height != height) canvas_ = std::make_unique<Screen>(width, height);
    const Theme& t = theme();
    Screen& s = *canvas_;
    Painter p(s, t);
    s.resetClip();
    s.clear(t.back);
    hots_.clear();
    const bool front = dialog_ || !menus_.empty(), modal = front || (view_ == View::Game && waiting()), bare = view_ == View::Game && host_.fullscreen();
    covered_ = modal;
    frame_.canvas = &s;
    frame_.hasGame = view_ == View::Game && session_;
    const Box area = bare ? Box{0, 0, width, height} : Box{0, kStatusHeight, width, height - kStatusHeight - kSoftHeight};
    if (!bare) drawStatus(p);
    if (view_ == View::Library) drawLibrary(p, area);
    else if (view_ == View::Game) drawGame(p, area);
    else drawControls(p, area);
    if (modal) {
        covered_ = false;
        hots_.clear();
        const int bottom = height - kSoftHeight;
        if (dialog_) drawDialog(p, bottom);
        else if (front) drawMenu(p, bottom);
        else drawWaiting(p, bottom);
    }
    if (!bare || modal) drawSoftkeys(p);
    if (!modal && std::chrono::steady_clock::now() < toastUntil_) {
        const int w = std::min(width - 12, Painter::width(toast_) + 16);
        const Box b = {(width - w) / 2, height - kSoftHeight - 22, w, 16};
        p.fill(b.inset(-1), t.back);
        p.fill(b, t.ink);
        p.text(b.x + 8, b.y + 1, toast_, t.back, false, w - 16);
    }
    return frame_;
}

void Frontend::drawStatus(Painter& p) {
    const Theme& t = p.t;
    p.fill({0, 0, p.s.width, kStatusHeight}, t.ink);
    // The volume, like the bars of a phone's signal
    const Box volume = {0, 0, 40, kStatusHeight};
    p.icon(4, 2, Icon::Speaker, t.back);
    const int bars = (settings_.get("volume", 80) + 19) / 20;
    for (int i = 0; i < 5; i++) p.fill({14 + i * 4, 10 - i * 2, 3, i * 2 + 1}, i < bars ? t.back : t.mid);
    hot(volume, [this] {
        choices("Volume", {"Off", "20%", "40%", "60%", "80%", "100%"}, (settings_.get("volume", 80) + 10) / 20, [this](int i) {
            settings_.set("volume", i * 20);
            if (session_) session_->audio().volume = i * 20;
        });
    });
    int left = 40;
    if (padConnected_) p.icon(left + 2, 4, Icon::Gamepad, t.back), left += 21;
    if (together()) p.icon(left + 2, 2, Icon::Bluetooth, t.back), left += 13;
    if (players_ > 1) p.text(left, 1, std::to_string(players_ + 1), t.back), left += 10; // all of them, with this one
    if (online_) p.icon(left + 2, 2, Icon::Globe, t.back), left += 15;

    int right = p.s.width - 4;
    clock_ = format("%H:%M");
    right -= Painter::width(clock_);
    p.text(right, 1, clock_, t.back);
    int percent = 0;
    bool charging = false;
    if (host_.battery(percent, charging)) {
        right -= 22;
        p.frame({right, 3, 15, 8}, t.back);
        p.fill({right + 15, 5, 2, 4}, t.back);
        const int n = clampv((percent + 12) / 25, 0, 4);
        for (int i = 0; i < n; i++) p.fill({right + 2 + i * 3, 5, 2, 4}, t.back);
        if (charging) right -= 7, p.text(right, 1, "+", t.back);
    }
    const std::string title = view_ == View::Controls ? "Controls" : session_ ? session_->game().title : "Mophoenix";
    const int side = std::max(left, p.s.width - right) + 6;
    p.centred({side, 0, p.s.width - 2 * side, kStatusHeight}, title, t.back, true);
}

void Frontend::drawSoftkeys(Painter& p) {
    const Theme& t = p.t;
    const int w = p.s.width, top = p.s.height - kSoftHeight;
    p.fill({0, top, w, kSoftHeight}, t.back);
    p.fill({0, top, w, 1}, t.ink);
    const std::vector<Softkey> keys = softkeys();
    auto widthOf = [](const Softkey& k) { return (k.key.empty() ? 6 : Painter::keycapWidth(k.key) + 4) + Painter::width(k.label) + 4; };
    int total = 0;
    for (const Softkey& k : keys) total += widthOf(k);
    const int gap = keys.size() > 1 ? clampv((w - 6 - total) / int(keys.size() - 1), 0, 10) : 0;
    int x = 3;
    for (size_t i = 0; i < keys.size(); i++) {
        const Softkey& k = keys[i];
        const int kw = widthOf(k);
        if (i && i + 1 == keys.size()) x = std::max(x, w - 3 - kw); // the last one is the right softkey
        const Box b = {x, top + 1, kw, kSoftHeight - 1};
        const bool hovered = k.enabled && over(b);
        if (hovered) p.fill(b, t.ink);
        const Color c = hovered ? t.back : k.enabled ? t.ink : t.mid;
        int tx = x + 4;
        if (!k.key.empty()) {
            if (k.enabled) tx = x + 2 + p.keycap(x + 2, top + 3, k.key, false) + 3;
            else {
                p.frame({x + 2, top + 3, Painter::keycapWidth(k.key), 12}, t.soft);
                p.text(x + 6, top + 2, k.key, c);
                tx = x + 2 + Painter::keycapWidth(k.key) + 3;
            }
        }
        p.text(tx, top + 2, k.label, c);
        if (k.enabled) hot(b, k.run);
        x += kw + gap;
    }
}

std::vector<Frontend::Softkey> Frontend::softkeys() {
    if (dialog_) {
        std::vector<Softkey> v;
        if (!dialog_->yes.empty()) v.push_back({"Enter", dialog_->yes, [this] { answer(true); }});
        v.push_back({"Esc", dialog_->no, [this] { answer(false); }});
        return v;
    }
    if (view_ == View::Game && waiting() && menus_.empty()) return {{"Esc", "Cancel", [this] { giveUp(); }}};
    if (!menus_.empty())
        return {{"Enter", "Select", [this] { chooseItem(menus_.back().selected); }}, {"Esc", menus_.size() > 1 ? "Back" : "Close", [this] { back(); }}};
    if (view_ == View::Controls)
        return {{"F3", "Next button", [this] { chooseButton((chosen_ + 1) % int(actions().size())); }},
                {"F8", "Reset all", [this] { askReset(); }},
                {"Esc", listening_ ? "Cancel" : "Done", [this] { listening_ ? void(listening_ = false) : closeControls(); }}};
    if (view_ == View::Game) {
        const Session::Status status = session_->status();
        if (status != Session::Status::Running)
            return {{"Enter", "Play again", [this] { play(std::string(session_->game().id)); }}, {"Esc", "Library", [this] { leaveGame(); }},
                    {"F3", "Menu", [this] { mainMenu(); }}};
        return {{"Esc", "Library", [this] { leaveGame(); }},
                {"P", userPaused_ ? "Resume" : "Pause", [this] { togglePause(); }},
                {"F5", "Save", [this] { saveState(false); }, !together()},
                {"F8", "Load", [this] { saveState(true); }, !together() && session_->hasState()},
                {"F2", "Keys", [this] { openControls(); }},
                {"F3", "Menu", [this] { mainMenu(); }}};
    }
    return {{"Enter", "Play", [this] { if (const Game* g = current()) play(std::string(g->id)); }, current() != nullptr},
            {"Ins", "Add", [this] { addGames(); }},
            {"Del", "Remove", [this] { askRemove(); }, current() != nullptr},
            {"F2", "Keys", [this] { openControls(); }},
            {"F3", "Menu", [this] { mainMenu(); }}};
}

void Frontend::drawLibrary(Painter& p, const Box& area) {
    const Theme& t = p.t;
    const auto& games = library_.games();
    if (games.empty()) {
        const int cy = area.y + area.h / 2;
        p.icon((area.w - 54) / 2, cy - 50, Icon::Phoenix, t.ink, 2);
        p.centred({area.x, cy + 4, area.w, 14}, "No games yet", t.ink, true);
        p.centred({area.x, cy + 20, area.w, 12}, "Drop .mpn, .zip, .sis or .cab files here", t.mid);
        hot(area, [this] { addGames(); });
        return;
    }
    const int listWidth = clampv(area.w * 54 / 100, 150, std::max(150, area.w - 122));
    rows_ = std::max(1, (area.h - 2) / kRow);
    first_ = clampv(first_, 0, std::max(0, int(games.size()) - rows_));
    const bool bar = int(games.size()) > rows_;
    const int rowWidth = listWidth - (bar ? 8 : 0);
    int y = area.y + 1;
    for (int i = first_; i < int(games.size()) && i < first_ + rows_; i++, y += kRow) {
        const Game& g = games[size_t(i)];
        const Box row = {area.x, y, rowWidth, kRow};
        const bool active = i == selected_, hovered = over(row);
        if (active) p.fill(row, t.ink);
        else if (hovered) p.fill(row, t.soft);
        const Color c = active ? t.back : t.ink, dim = active ? t.soft : t.mid;
        const Box pic = {row.x + 4, y + 2, 22, 22};
        p.frame(pic, c);
        const Thumb& th = thumb(g);
        if (!th.exists) {
            p.fill(pic.inset(1), active ? t.ink : t.back);
            p.icon(pic.x + 5, pic.y + 5, g.uses3D ? Icon::Cube : Icon::Joystick, c);
        } else if (active) {
            p.picture(pic.x + 1, pic.y + 1, th.tiny); // only the chosen game is in colour
        } else {
            p.lcdPicture(pic.x + 1, pic.y + 1, th.tiny);
        }
        const int tx = pic.right() + 7, room = row.right() - tx - 4;
        const std::string& second = g.version != g.title ? g.version : kDevices[size_t(deviceFor(g))].name;
        p.text(tx, y + 1, g.title, c, true, room);
        p.text(tx, y + 12, second, dim, false, room);
        if (!active && i + 1 != selected_) p.dots(tx, row.bottom(), row.right() - 4, row.bottom(), t.soft);
        hot(row, [this, i] {
            if (i != selected_) select(i);
            else if (const Game* chosen = current()) play(std::string(chosen->id));
        }, [this, i] { select(i), gameMenu(); });
    }
    if (bar) {
        const Box track = {listWidth - 7, area.y + 3, 5, area.h - 6};
        p.frame(track, t.mid);
        const int h = std::max(8, track.h * rows_ / int(games.size())), span = int(games.size()) - rows_;
        p.fill({track.x, track.y + (track.h - h) * first_ / span, 5, h}, t.ink);
    }
    const int left = area.y + area.h - y;
    if (left >= 36 && games.size() < 4) {
        p.icon(area.x + 9, y + 12, Icon::Plus, t.mid);
        int ty = y + 6;
        for (const std::string& line : Painter::wrap("Drop .mpn, .zip, .sis or .cab files here to add games", rowWidth - 40)) p.text(area.x + 33, ty, line, t.mid), ty += 11;
        hot({area.x, y, rowWidth, 36}, [this] { addGames(); });
    }
    p.fill({listWidth, area.y, 1, area.h}, t.ink);
    drawDetails(p, {listWidth + 1, area.y, area.w - listWidth - 1, area.h});
}

void Frontend::drawDetails(Painter& p, const Box& area) {
    const Theme& t = p.t;
    const Game* g = current();
    if (!g) return;
    p.hatch(area, t.back, t.soft);
    const DeviceProfile& d = kDevices[size_t(deviceFor(*g))];
    std::vector<std::string> title = Painter::wrap(g->title, area.w - 12, true);
    if (title.size() > 2) title.resize(2);
    const bool saved = fileExists(library_.stateFile(*g));
    const int textHeight = int(title.size()) * 12 + 24 + (saved ? 13 : 0) + 8;
    const Box label = {area.x, area.y + area.h - textHeight, area.w, textHeight};

    const int roomW = area.w - 20, roomH = area.h - textHeight - 20;
    const Thumb& th = thumb(*g);
    int w = std::min(roomW, 101), h = std::min(roomH, 80);
    if (th.exists && roomW > 8 && roomH > 8) fitInside(th.full, roomW, roomH, w, h);
    if (w > 8 && h > 8) {
        const Box pic = {area.x + (area.w - w) / 2, area.y + (label.y - area.y - h) / 2, w, h};
        const Box edge = pic.inset(-2);
        p.fill({edge.x + 3, edge.y + 3, edge.w, edge.h}, t.night ? t.soft : t.mid);
        p.fill(edge, t.ink);
        if (th.exists) {
            if (w == th.full.width && h == th.full.height) p.picture(pic.x, pic.y, th.full);
            else p.picture(pic.x, pic.y, resize(th.full, w, h));
        } else {
            p.fill(pic, t.back);
            p.icon(pic.x + (w - 27) / 2, pic.y + h / 2 - 19, Icon::Phoenix, t.ink);
            p.centred({pic.x, pic.y + h / 2 + 8, w, 12}, "Not played yet", t.mid);
        }
        if (over(edge)) {
            const Box play = {pic.x + w / 2 - 13, pic.y + h / 2 - 11, 26, 22};
            p.fill(play.inset(-1), t.back);
            p.fill(play, t.ink);
            p.icon(play.x + 9, play.y + 7, Icon::Play, t.back);
        }
        hot(edge, [this, id = g->id] { play(id); }, [this] { gameMenu(); });
    }

    p.fill(label, t.back);
    p.fill({label.x, label.y, label.w, 1}, t.ink);
    int y = label.y + 3;
    const int x = label.x + 8, room = label.w - 12;
    for (const std::string& line : title) p.text(x, y, line, t.ink, true, room), y += 12;
    p.text(x, y, d.name, t.mid, false, room), y += 11;
    p.text(x, y, std::to_string(d.width) + " × " + std::to_string(d.height) + (g->uses3D ? ", 3D" : ""), t.mid, false, room), y += 13;
    if (saved) p.icon(x, y, Icon::Disk, t.ink), p.text(x + 15, y - 1, "Saved state", t.ink, false, room - 15);
}

void Frontend::drawGame(Painter& p, const Box& area) {
    const Theme& t = p.t;
    p.fill(area, 0); // the host's picture shows through
    frame_.game = session_->picture();
    frame_.area = area;
    frame_.surround = host_.fullscreen() ? 0xFF000000 : t.night ? 0xFF0B0F0C : t.ink;
    frame_.scaling = settings_.get("scale", 0);
    const Session::Status status = session_->status();
    const int cy = area.y + area.h / 2;
    if (status != Session::Status::Running) {
        const bool failed = status == Session::Status::Failed;
        const int w = std::min(230, area.w - 16);
        std::vector<std::string> lines = Painter::wrap(failed ? session_->error() + "\n\nYou can report this in the menu." : "Enter plays it again, Esc goes back to the library.", w - 16);
        if (lines.size() > 9) lines.resize(9);
        const int h = 14 + 10 + int(lines.size()) * 12;
        const Box b = {(area.w - w) / 2, cy - h / 2, w, h};
        p.popup(b, failed ? "The game stopped working" : "The game has ended");
        int y = b.y + 18;
        for (const std::string& line : lines) p.text(b.x + 8, y, line, t.ink, false, w - 16), y += 12;
    } else if (userPaused_ && !covered_) {
        const Box b = {area.w / 2 - 34, cy - 11, 68, 22};
        p.fill(b.inset(-1), t.back);
        p.fill(b, t.ink);
        p.fill({b.x + 9, b.y + 7, 3, 9}, t.back);
        p.fill({b.x + 14, b.y + 7, 3, 9}, t.back);
        p.text(b.x + 23, b.y + 4, "Paused", t.back, true);
    }
}

// ---------------------------------------------------------------- controls

void Frontend::drawPhone(Painter& p, const Box& area) {
    const Theme& t = p.t;
    const float k = std::min(float(area.w) / (kPhoneWidth + 4), float(area.h - 8) / kPhoneHeight);
    const int left = area.x + int((float(area.w) - kPhoneWidth * k) / 2), top = area.y + 8;
    auto place = [&](const Spot& q) {
        const int x0 = left + int(std::lround(q.x * k)), y0 = top + int(std::lround(q.y * k));
        return Box{x0, y0, left + int(std::lround((q.x + q.w) * k)) - x0, top + int(std::lround((q.y + q.h) * k)) - y0};
    };
    const Box body = place({0, 0, kPhoneWidth, kPhoneHeight});
    p.fill({body.right() - 22, body.y - 7, 9, 9}, t.ink); // antenna
    p.fill({body.right() - 20, body.y - 5, 5, 7}, t.soft);
    static const int cut[] = {7, 5, 3, 2, 2, 1, 1};
    auto round = [&](const Box& b, Color c) {
        for (int i = 0; i < 7; i++) p.fill({b.x + cut[i], b.y + i, b.w - 2 * cut[i], b.h - 2 * i}, c);
        p.fill({b.x, b.y + 7, b.w, b.h - 14}, c);
    };
    round({body.x + 3, body.y + 3, body.w, body.h}, t.night ? t.soft : t.mid);
    round(body, t.ink);
    round(body.inset(1), t.soft);

    const Box screen = place(kPhoneScreen);
    p.fill(screen, t.ink);
    p.fill(screen.inset(2), t.back);
    const Box inner = screen.inset(3);
    if (session_) {
        const Picture picture = session_->picture();
        int w = 0, h = 0;
        fitInside(picture, inner.w, inner.h, w, h);
        p.lcdPicture(inner.x + (inner.w - w) / 2, inner.y + (inner.h - h) / 2, resize(picture, w, h));
    } else {
        p.icon(inner.x + (inner.w - 27) / 2, inner.y + (inner.h - 23) / 2, Icon::Phoenix, t.ink);
    }

    std::set<int> pressed;
    if (!listening_) {
        for (int c : down_) pressed.insert(keys_.owner(c));
        for (int c : pads_) pressed.insert(padKeys_.owner(c));
    }
    const std::pair<u32, Icon> arrows[] = {{BtnUp, Icon::Up}, {BtnDown, Icon::Down}, {BtnLeft, Icon::Left}, {BtnRight, Icon::Right}};
    for (int i = 0; i < int(actions().size()); i++) {
        const Action& a = actions()[size_t(i)];
        const Box b = place(a.spot);
        const bool lit = pressed.count(i) != 0, chosen = i == chosen_;
        p.fill(b, lit || chosen ? t.ink : over(b) ? t.mid : t.back);
        p.frame(b, t.ink);
        p.soften(b, t.soft);
        if (lit) p.frame(b.inset(2), t.back);
        const Color ink = lit || chosen || over(b) ? t.back : t.ink;
        bool arrow = false;
        for (auto& r : arrows)
            if (a.button == r.first) {
                const Glyph& g = icon(r.second);
                p.icon(b.x + (b.w - g.width) / 2, b.y + (b.h - g.height) / 2, r.second, ink);
                arrow = true;
            }
        const std::string face = a.button == BtnFire2 && b.w < 38 ? "2nd" : a.button == BtnSelect && b.w < 26 ? "M" : a.face;
        if (!arrow) p.centred(b, face, ink, true);
        hot(b, [this, i] { chooseButton(i); });
    }
}

int Frontend::drawKeys(Painter& p, Bindings& b, int left, int y, int right, bool pad) {
    const Theme& t = p.t;
    const Codes codes = b.codes(size_t(chosen_));
    if (codes.empty()) p.text(left, y + 1, "None", t.mid);
    int x = left;
    for (int code : codes) {
        const std::string name = pad ? padName(code) : host_.keyName(code);
        const int cap = std::min(Painter::keycapWidth(name), right - left - 14), w = cap + 13;
        if (x > left && x + w > right) x = left, y += 16;
        const Box all = {x, y, w, 14};
        const bool hovered = over(all);
        p.keycap(x, y + 1, name, hovered);
        for (int i = 0; i < 5; i++)
            for (int v : {i, 4 - i}) p.s.put(x + cap + 3 + i, y + 5 + v, hovered ? t.ink : t.mid);
        hot(all, [this, &b, code] { b.remove(size_t(chosen_), code), listening_ = false; });
        x += w + 4;
    }
    return y + 14;
}

void Frontend::drawControls(Painter& p, const Box& area) {
    const Theme& t = p.t;
    const int phoneWidth = std::min(area.w * 46 / 100, int(float(area.h - 14) * kPhoneWidth / kPhoneHeight) + 12);
    drawPhone(p, {area.x + 8, area.y + 4, phoneWidth, area.h - 10});
    const int left = area.x + phoneWidth + 22, right = area.x + area.w - 8, room = right - left;
    int y = area.y + 6;
    auto paragraph = [&](const std::string& s, Color c) {
        for (const std::string& line : Painter::wrap(s, room)) p.text(left, y, line, c, false, room), y += 12;
    };
    if (chosen_ < 0) {
        const int zoom = Painter::width("Pick a button", true, 2) <= room ? 2 : 1;
        p.text(left, y, "Pick a button", t.ink, true, room, zoom);
        y += 12 * zoom + 4;
        paragraph("Click a button on the phone. Then press the key or gamepad button that should work it.", t.ink);
        y += 6;
        paragraph("To test your setup, press any key: its button turns dark.", t.ink);
    } else {
        const std::string label = actions()[size_t(chosen_)].label;
        const int zoom = Painter::width(label, true, 2) <= room ? 2 : 1;
        p.text(left, y, label, t.ink, true, room, zoom);
        y += 12 * zoom + 4;
        const std::string prompt = listening_ ? "Press a key or gamepad button" : "Add a key";
        const std::vector<std::string> lines = Painter::wrap(prompt, room - 14, true);
        const Box b = {left, y, listening_ ? room : Painter::width(prompt, true) + 28, int(lines.size()) * 12 + 5};
        p.fill(b, listening_ || over(b) ? t.ink : t.back);
        p.frame(b, t.ink);
        p.soften(b, t.back);
        const Color c = listening_ || over(b) ? t.back : t.ink;
        if (!listening_) p.icon(b.x + 5, b.y + 4, Icon::Plus, c);
        for (size_t i = 0; i < lines.size(); i++) p.text(b.x + (listening_ ? 7 : 20), b.y + 2 + int(i) * 12, lines[i], c, true);
        hot(b, [this] { listening_ = !listening_; });
        y += b.h + 8;
        p.icon(left, y + 1, Icon::Keys, t.ink);
        p.text(left + 16, y, "Keyboard", t.ink, true);
        y = drawKeys(p, keys_, left, y + 14, right, false) + 7;
        p.icon(left, y + 2, Icon::Gamepad, t.ink);
        p.text(left + 22, y, "Gamepad", t.ink, true);
        y = drawKeys(p, padKeys_, left, y + 14, right, true) + 6;
    }
    const std::pair<const char*, const char*> help[] = {{"F11", "Full screen"}, {"F12", "Screenshot"}, {"Tab", "Fast forward"}, {"P", "Pause"}};
    int hy = area.y + area.h - 4 - 4 * 14;
    if (hy - y < 16) return;
    p.dots(left, hy - 17, right, hy - 17, t.ink);
    p.text(left, hy - 14, "While playing", t.mid);
    for (auto& h : help) {
        p.keycap(left, hy, h.first, false);
        p.text(left + 34, hy - 1, h.second, t.ink, false, room - 34);
        hy += 14;
    }
}

void Frontend::openControls() {
    if (view_ == View::Controls) return;
    before_ = view_;
    view_ = View::Controls;
    chosen_ = -1;
    listening_ = false;
    down_.clear();
    sync();
}

void Frontend::closeControls() {
    view_ = session_ ? before_ : View::Library;
    listening_ = false;
    down_.clear();
    sync();
}

void Frontend::chooseButton(int index) {
    chosen_ = index;
    listening_ = true;
    redraw();
}

void Frontend::bind(Bindings& to, int code, const std::string& name) {
    const int before = to.add(size_t(chosen_), code);
    if (before >= 0) toast(name + " was moved here from “" + actions()[size_t(before)].label + "”");
    listening_ = false;
    down_.clear(); // shows only on the next press
    redraw();
}

void Frontend::controlsKey(int code, Nav nav) {
    switch (nav) {
    case Nav::Esc:
        if (listening_) listening_ = false;
        else closeControls();
        break;
    case Nav::F2: closeControls(); break;
    case Nav::F3: chooseButton((chosen_ + 1) % int(actions().size())); break;
    case Nav::F8: askReset(); break;
    case Nav::F5: case Nav::F11: case Nav::F12: case Nav::Reserved:
        if (listening_) toast("This key has another job. Pick a different one");
        break;
    default:
        if (listening_) bind(keys_, code, host_.keyName(code));
        else down_.insert(code);
    }
    redraw();
}

void Frontend::askReset() {
    listening_ = false;
    ask({Icon::Keys, "Reset all keys?", "All keys and gamepad buttons go back to how they were at first.", "Reset", "Cancel", [this] {
             keys_.reset();
             padKeys_.reset();
             toast("All keys were reset");
         }});
}

// ------------------------------------------------------- menus and dialogs

void Frontend::drawMenu(Painter& p, int bottom) {
    const Theme& t = p.t;
    Menu& m = menus_.back();
    const std::vector<Item> items = m.items();
    m.selected = clampv(m.selected, 0, std::max(0, int(items.size()) - (m.players ? 2 : 1))); // the last line there only says that it searches
    int w = Painter::width(m.title, true) + 12;
    for (const Item& i : items) w = std::max(w, 56 + Painter::width(i.label) + (i.value.empty() ? 0 : Painter::width(i.value) + 10));
    if (m.players) w = std::max(w, 150); // steady while it searches
    w = std::min(w, p.s.width - 14);
    const int visible = std::min(int(items.size()), std::max(1, (bottom - 14 - 26) / kItem));
    if (m.selected < m.first) m.first = m.selected;
    if (m.selected >= m.first + visible) m.first = m.selected - visible + 1;
    m.first = clampv(m.first, 0, int(items.size()) - visible);
    const Box b = {p.s.width - w - 6, bottom - 6 - (16 + visible * kItem), w, 16 + visible * kItem};
    p.popup(b, m.title);
    if (visible < int(items.size())) {
        if (m.first > 0) p.icon(b.right() - 20, b.y + 5, Icon::Up, t.back);
        if (m.first + visible < int(items.size())) p.icon(b.right() - 11, b.y + 5, Icon::Down, t.back);
    }
    for (int n = 0; n < visible; n++) {
        const int i = m.first + n;
        const Item& item = items[size_t(i)];
        const Box row = {b.x + 1, b.y + 15 + n * kItem, b.w - 2, kItem};
        const bool active = i == m.selected;
        if (active) p.fill(row, t.ink);
        const Color c = active ? t.back : t.ink;
        if (i < 10 && items.size() <= 10) p.text(row.x + 5, row.y + 1, std::to_string((i + 1) % 10), active ? t.soft : t.mid);
        const Icon shown = item.ticked ? Icon::Tick : item.icon;
        if (shown != Icon::Count) {
            const Glyph& g = icon(shown);
            p.icon(row.x + 15 + (13 - std::min(13, g.width)) / 2, row.y + (kItem - g.height) / 2, shown, c);
        }
        int right = row.right() - 6;
        if (item.more && item.run) p.icon(right - 3, row.y + 4, Icon::Right, c), right -= 9;
        if (!item.value.empty()) {
            const int vw = Painter::width(item.value);
            p.text(right - vw + 1, row.y + 1, item.value, active ? t.soft : t.mid);
            right -= vw + 6;
        }
        p.text(row.x + 33, row.y + 1, item.label, c, false, right - row.x - 33);
        hot(row, [this, i] { chooseItem(i); });
    }
}

void Frontend::drawDialog(Painter& p, int bottom) {
    const Theme& t = p.t;
    const int w = std::min(236, p.s.width - 16);
    const Glyph& g = icon(dialog_->icon);
    const int textLeft = g.width + 18;
    std::vector<std::string> lines = Painter::wrap(dialog_->text, w - textLeft - 8);
    const size_t most = size_t(std::max(1, (bottom - 60) / 12));
    if (lines.size() > most) lines.resize(most);
    const int h = 14 + 12 + std::max(int(lines.size()) * 12, g.height);
    const Box b = {(p.s.width - w) / 2, std::max(4, (bottom - h) / 2), w, h};
    p.popup(b, dialog_->title);
    p.icon(b.x + 9, b.y + 21, dialog_->icon, t.ink);
    int y = b.y + 19;
    for (const std::string& line : lines) p.text(b.x + textLeft, y, line, t.ink, false, w - textLeft - 6), y += 12;
    hot(b, nullptr);
}

void Frontend::drawWaiting(Painter& p, int bottom) {
    const Theme& t = p.t;
    const int w = std::min(236, p.s.width - 16);
    const bool joining = step_ == Connection::Step::Connecting, near = settings_.get("sameComputer", 0) != 0;
    const bool visitors = reaching_ && reaching_->waits();
    const std::string text = visitors ? "Others can connect to this computer at port " + std::to_string(reaching_->port()) + " now."
                             : reaching_ ? "Connecting to " + reaching_->place() + "."
                             : joining ? "Connecting to “" + connection_->partner() + "”."
                                     : "Your friend starts this game " + std::string(near ? "in a second Mophoenix window" : "on the same network") +
                                           ", chooses to join and picks “" + computerName() + "” from the list.";
    const std::vector<std::string> lines = Painter::wrap(text, w - 34);
    const int h = 14 + 12 + std::max(int(lines.size()) * 12, 11);
    const Box b = {(p.s.width - w) / 2, std::max(4, (bottom - h) / 2), w, h};
    p.popup(b, (joining || (reaching_ && !visitors) ? "Connecting" : "Waiting for a player") + std::string(size_t(dots()), '.'));
    p.icon(b.x + 10, b.y + 21, reaching_ ? Icon::Globe : Icon::Bluetooth, t.ink);
    int y = b.y + 19;
    for (const std::string& line : lines) p.text(b.x + 27, y, line, t.ink, false, w - 32), y += 12;
    hot(b, nullptr);
}

void Frontend::openMenu(std::string title, std::function<std::vector<Item>()> items) {
    menus_.push_back({std::move(title), std::move(items)});
    const std::vector<Item> now = menus_.back().items();
    for (size_t i = 0; i < now.size(); i++)
        if (now[i].ticked) menus_.back().selected = int(i);
    sync();
}

void Frontend::back() {
    if (!menus_.empty()) menus_.pop_back();
    sync();
}

void Frontend::chooseItem(int index) {
    if (menus_.empty()) return;
    menus_.back().selected = index;
    const std::vector<Item> items = menus_.back().items();
    if (index < 0 || index >= int(items.size())) return;
    const Action0 run = items[size_t(index)].run;
    if (!items[size_t(index)].more) back(); // a choice returns to the menu it came from
    if (run) run();
    sync();
}

void Frontend::menuKey(Nav nav) {
    Menu& m = menus_.back();
    const std::vector<Item> items = m.items();
    const int count = int(items.size());
    switch (nav) {
    case Nav::Up: m.selected = (m.selected + count - 1) % count; break;
    case Nav::Down: m.selected = (m.selected + 1) % count; break;
    case Nav::Home: case Nav::PageUp: m.selected = 0; break;
    case Nav::End: case Nav::PageDown: m.selected = count - 1; break;
    case Nav::Right:
        if (items[size_t(m.selected)].more) chooseItem(m.selected);
        break;
    case Nav::Enter: chooseItem(m.selected); break;
    case Nav::Esc: case Nav::Left: back(); break;
    case Nav::F3: closeMenus(); break;
    default:
        if (nav >= Nav::Digit0 && nav <= Nav::Digit9 && count <= 10) {
            const int digit = int(nav) - int(Nav::Digit0), i = digit ? digit - 1 : 9;
            if (i < count) chooseItem(i);
        }
    }
    redraw();
}

void Frontend::choices(const std::string& title, const std::vector<std::string>& labels, int current, std::function<void(int)> chosen) {
    openMenu(title, [labels, current, chosen] {
        std::vector<Item> v;
        for (size_t i = 0; i < labels.size(); i++) {
            const size_t tab = labels[i].find('\t');
            Item item{Icon::Count, labels[i].substr(0, tab), tab == std::string::npos ? "" : labels[i].substr(tab + 1), false, int(i) == current, nullptr};
            item.run = [chosen, i] { chosen(int(i)); };
            v.push_back(std::move(item));
        }
        return v;
    });
}

void Frontend::mainMenu() {
    openMenu(session_ ? "Menu" : "Mophoenix", [this] {
        std::vector<Item> v;
        if (session_) {
            const Game g = session_->game();
            const int fps = settings_.get("fps." + g.id, 30);
            v.push_back({Icon::Phone, "Phone model", kDevices[size_t(deviceFor(g))].name, true, false, [this, g] {
                             std::vector<std::string> names;
                             for (const DeviceProfile& d : kDevices) names.push_back(std::string(d.name) + "\t" + std::to_string(d.width) + "×" + std::to_string(d.height));
                             choices("Phone (restarts the game)", names, deviceFor(g), [this, g](int i) {
                                 settings_.set("device." + g.id, i);
                                 play(g.id);
                             });
                         }});
            v.push_back({Icon::Speed, "Speed limit", std::to_string(fps) + " fps", true, false, [this, g, fps] {
                             static const int rates[] = {15, 20, 30, 60};
                             int now = 2;
                             for (int i = 0; i < 4; i++)
                                 if (rates[i] == fps) now = i;
                             choices("Pictures per second", {"15", "20", "30", "60"}, now, [this, g](int i) {
                                 settings_.set("fps." + g.id, rates[i]);
                                 if (session_) session_->setMaxFps(rates[i]);
                             });
                         }});
            v.push_back({Icon::Camera, "Take screenshot", "F12", false, false, [this] { screenshot(); }});
        }
        static const char* const sizes[] = {"Sharp", "Fill", "Fill, smooth"};
        const int scale = clampv(settings_.get("scale", 0), 0, 2), volume = settings_.get("volume", 80);
        v.push_back({Icon::Light, "Backlight", theme().name, true, false, [this] {
                         std::vector<std::string> names;
                         for (const Theme& t : kThemes) names.push_back(t.name);
                         choices("Backlight", names, int(&theme() - kThemes.data()), [this](int i) { settings_.set("backlight", i); });
                     }});
        v.push_back({Icon::Size, "Picture size", sizes[scale], true, false, [this, scale] {
                         choices("Picture size", {"Sharp, whole multiples", "Fill the window", "Fill the window, smooth"}, scale, [this](int i) { settings_.set("scale", i); });
                     }});
        v.push_back({Icon::Speaker, "Volume", volume ? std::to_string(volume) + "%" : "Off", true, false, [this, volume] {
                         choices("Volume", {"Off", "20%", "40%", "60%", "80%", "100%"}, (volume + 10) / 20, [this](int i) {
                             settings_.set("volume", i * 20);
                             if (session_) session_->audio().volume = i * 20;
                         });
                     }});
        if (host_.hasSystemMusic()) {
            const int music = settings_.get("systemMusic", 0) ? 1 : 0;
            v.push_back({Icon::Note, "Music", music ? "Windows" : "Phone chip", true, false, [this, music] {
                             choices("Music", {"Phone sound chip", "Windows synthesizer"}, music, [this](int i) {
                                 settings_.set("systemMusic", i);
                                 host_.musicChanged();
                             });
                         }});
        }
        if (!session_) {
            const int near = settings_.get("sameComputer", 0) ? 1 : 0;
            v.push_back({Icon::Bluetooth, "Play together", near ? "This computer" : "Same network", true, false, [this, near] {
                             choices("Find players on", {"The same network", "This computer only"}, near, [this](int i) { settings_.set("sameComputer", i); });
                         }});
            v.push_back({Icon::Globe, "Online", settings_.get("online", 1) ? "Asks first" : "Off", true, false, [this] { onlineMenu(); }});
        }
        v.push_back({Icon::Full, "Full screen", "F11", false, false, [this] { toggleFullscreen(); }});
        if (!session_) v.push_back({Icon::Folder, "Open games folder", "", false, false, [this] { host_.openFolder(library_.gamesDir()); }});
        if (session_ && (!lastText_.empty() || session_->texts().listens())) v.push_back({Icon::Letter, "Text messages", "", true, false, [this] { textMenu(); }}); // no room for both
        else v.push_back({Icon::Folder, "Open screenshots", "", false, false, [this] { host_.openFolder(library_.screenshotDir()); }});
        if (session_) v.push_back({Icon::Warning, "Report a problem", "", false, false, [this] { askReport(); }});
        else v.push_back({Icon::Info, "About", "", false, false, [this] { about(); }});
        return v;
    });
}

void Frontend::gameMenu() {
    const Game* g = current();
    if (!g) return;
    openMenu(g->title, [this] {
        std::vector<Item> v;
        const Game* found = current();
        if (!found) return v;
        const Game game = *found;
        v.push_back({Icon::Play, "Play", "", false, false, [this, game] { play(game.id); }});
        v.push_back({Icon::Folder, "Show in folder", "", false, false, [this, game] { host_.showFile(game.path); }});
        v.push_back({Icon::Trash, "Remove", "Del", false, false, [this] { askRemove(); }});
        return v;
    });
}

void Frontend::ask(Dialog d) {
    menus_.clear();
    dialog_ = std::make_unique<Dialog>(std::move(d));
    sync();
}

void Frontend::answer(bool yes) {
    if (!dialog_ || (yes && dialog_->yes.empty())) yes = false;
    // Someone in the middle of a game presses keys without having read this.
    if (dialog_ && dialog_->sudden && std::chrono::steady_clock::now() - askedAt_ < std::chrono::milliseconds(700)) return;
    const Action0 run = !dialog_ ? nullptr : yes ? dialog_->run : dialog_->refuse;
    dialog_.reset();
    if (run) run();
    sync();
}

void Frontend::about() {
    ask({Icon::Phoenix, "Mophoenix " + version_,
         "Plays games made for mophun, the mobile game platform of the early 2000s.\n\nFree software under the GNU GPL 3. Comes without games and without any warranty.",
         "Project page", "Close", [this] { host_.openPage(kPage); }});
}

void Frontend::problem(const std::string& s) { ask({Icon::Warning, "That did not work", s, "", "Close", nullptr}); }

void Frontend::toast(const std::string& s) {
    toast_ = s;
    toastUntil_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
    redraw();
}

// ----------------------------------------------------------------- library

void Frontend::select(int index) {
    const int count = int(library_.games().size());
    selected_ = clampv(index, 0, std::max(0, count - 1));
    if (selected_ < first_) first_ = selected_;
    if (selected_ >= first_ + rows_) first_ = selected_ - rows_ + 1;
    redraw();
}

void Frontend::libraryKey(Nav nav, bool repeat) {
    switch (nav) {
    case Nav::Up: select(selected_ - 1); break;
    case Nav::Down: select(selected_ + 1); break;
    case Nav::PageUp: select(selected_ - rows_); break;
    case Nav::PageDown: select(selected_ + rows_); break;
    case Nav::Home: select(0); break;
    case Nav::End: select(int(library_.games().size())); break;
    case Nav::Enter:
        if (const Game* g = current(); g && !repeat) play(std::string(g->id));
        break;
    case Nav::Right: case Nav::F2: case Nav::F3: case Nav::Insert: case Nav::Delete: case Nav::Esc:
        if (repeat) break;
        if (nav == Nav::Right) gameMenu();
        if (nav == Nav::F2) openControls();
        if (nav == Nav::F3) mainMenu();
        if (nav == Nav::Insert) addGames();
        if (nav == Nav::Delete) askRemove();
        if (nav == Nav::Esc) host_.fullscreen() ? host_.setFullscreen(false) : host_.quit();
        break;
    default: break;
    }
}

void Frontend::addGames() {
    if (!host_.browse())
        ask({Icon::Plus, "Add games", "Drag .mpn files, or .zip, .sis or .cab files with games inside, from your file manager and drop them on this window.", "", "Close", nullptr});
}

void Frontend::add(const std::vector<std::string>& files, bool start) {
    if (session_) leaveGame();
    menus_.clear();
    dialog_.reset();
    view_ = View::Library;
    std::string first, errors;
    int added = 0;
    for (const std::string& f : files) {
        try {
            const std::string id = library_.add(f);
            if (first.empty()) first = id;
            added++;
        } catch (const std::exception& e) {
            errors += (errors.empty() ? "" : "\n\n") + std::string(e.what());
        }
    }
    for (size_t i = 0; i < library_.games().size(); i++)
        if (library_.games()[i].id == first) select(int(i));
    if (start && !first.empty()) play(first);
    else if (added) toast(added == 1 ? "Game added" : std::to_string(added) + " games added");
    if (!errors.empty()) problem(errors);
    redraw();
}

void Frontend::askRemove() {
    const Game* g = current();
    if (!g) return;
    ask({Icon::Trash, "Remove this game?", g->title + "\n\nThe copy in the library is deleted. Your saves are kept.", "Remove", "Keep", [this, id = g->id] {
             try {
                 library_.remove(id);
                 toast("Game removed");
             } catch (const std::exception& e) {
                 problem(e.what());
             }
             select(selected_);
         }});
}

// ------------------------------------------------------------------ player

void Frontend::play(const std::string& id) {
    leaveGame();
    const Game* found = library_.find(id);
    if (!found) return;
    const Game g = *found;
    menus_.clear();
    dialog_.reset();
    for (size_t i = 0; i < library_.games().size(); i++)
        if (library_.games()[i].id == id) select(int(i));
    try {
        Session::Options o;
        o.device = deviceFor(g);
        o.maxFps = std::max(1, settings_.get("fps." + g.id, 30));
        o.reach = settings_.get("sameComputer", 0) ? Connection::Reach::ThisComputer : Connection::Reach::Network;
        o.playerName = computerName();
        o.online = settings_.get("online", 1) != 0;
        o.version = version_;
        if (Bytes list; readFile(serversFile(), list)) o.servers = ServerList(std::string(list.begin(), list.end()));
        o.changed = [this] { host_.gameChanged(); };
        o.vibrate = [this](int ms) { host_.vibrate(ms); };
        session_ = std::make_unique<Session>(library_, g, o);
    } catch (const std::exception& e) {
        problem(e.what());
        return;
    }
    session_->audio().volume = settings_.get("volume", 80);
    host_.connect(session_.get());
    view_ = View::Game;
    userPaused_ = false;
    down_.clear();
    host_.setTitle(g.title);
    sync();
}

void Frontend::leaveGame() {
    if (!session_) return;
    host_.connect(nullptr);
    host_.vibrate(0);
    if (session_->status() == Session::Status::Running) {
        const Picture p = session_->picture();
        const bool blank = std::all_of(p.pixels.begin(), p.pixels.end(), [&](Color c) { return c == p.pixels[0]; });
        if (!blank) library_.storePicture(session_->game(), p), thumbs_.erase(session_->game().id);
    }
    session_.reset();
    connection_.reset();
    seen_.clear();
    players_ = 0;
    reaching_.reset();
    online_ = false;
    lastText_.clear();
    textHint_ = false;
    step_ = Connection::Step::Closed;
    view_ = View::Library;
    down_.clear();
    pen_ = false;
    host_.setTitle("");
    redraw();
}

void Frontend::sync() {
    if (session_) {
        const bool playing = view_ == View::Game && menus_.empty() && !dialog_;
        const bool pause = userPaused_ || minimised_ || !playing;
        Input in;
        bool fast = false;
        if (playing) {
            keys_.apply(down_, in);
            padKeys_.apply(pads_, in);
            if (pen_) in.buttons |= BtnPen;
            fast = !together() && ((down_.count(tabKey_) && keys_.owner(tabKey_) < 0) || (pads_.count(PadRT) && padKeys_.owner(PadRT) < 0));
        }
        in.penX = penX_, in.penY = penY_;
        session_->setInput(in);
        session_->setFast(fast);
        if (session_->paused() != pause && session_->status() == Session::Status::Running) session_->setPaused(pause);
    }
    redraw();
}

void Frontend::togglePause() {
    if (session_ && session_->status() == Session::Status::Running) userPaused_ = !userPaused_;
    sync();
}

int Frontend::dots() const { return 1 + int(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() / 400 % 3); }

// Shows what the game's connections to other players need or say.
void Frontend::watchConnection() {
    using Step = Connection::Step;
    std::vector<std::pair<std::shared_ptr<Connection>, Step>> now;
    if (session_)
        for (auto& c : session_->connections()) now.push_back({c, c->step()});
    // The one in front is still looking for its partner; the game waits for it.
    std::shared_ptr<Connection> front;
    int players = 0;
    for (auto& c : now) {
        const bool looking = c.second != Step::Open && c.second != Step::Closed;
        if (c.second == Step::Open) players++;
        if (looking ? !c.first->quiet() : c.second == Step::Open && (!front || front->step() == Step::Open)) front = c.first;
    }
    bool changed = players != players_;
    players_ = players;
    for (auto& c : now) {
        const auto old = std::find_if(seen_.begin(), seen_.end(), [&](const auto& o) { return o.first == c.first; });
        if (old != seen_.end() && old->second == c.second) continue;
        changed = true;
        const std::string name = "“" + c.first->partner() + "”";
        if (c.second == Step::Open) toast(players > 1 || c.first->quiet() ? name + " has joined" : "Playing with " + name);
        if (c.second != Step::Closed) continue;
        if (c.first->left()) toast(players ? name + " has left" : "The other player has left");
        if (!c.first->problem().empty() && !c.first->quiet()) toast(c.first->problem());
        session_->forget(c.first);
    }
    const bool fresh = front != connection_;
    seen_ = std::move(now);
    connection_ = front;
    step_ = front ? front->step() : Step::Closed;
    if (step_ == Step::Searching) {
        const bool open = std::any_of(menus_.begin(), menus_.end(), [](const Menu& m) { return m.players; });
        if (fresh) choosePlayer();
        else if (!open) giveUp();
    }
    if (changed || fresh) sync();
    if ((waiting() || step_ == Step::Searching) && dots() != shownDots_) shownDots_ = dots(), redraw();
}

void Frontend::choosePlayer() {
    openMenu("Players nearby", [this] {
        std::vector<Item> v;
        if (!connection_) return std::vector<Item>{{Icon::Bluetooth, "Nobody", "", true, false, nullptr}};
        for (const Player& p : connection_->players())
            v.push_back({Icon::Phone, p.name, p.game == session_->game().title ? "" : p.game, false, false, [this, id = p.id] {
                             if (connection_) connection_->join(id);
                         }});
        v.push_back({Icon::Bluetooth, "Searching" + std::string(size_t(dots()), '.'), "", true, false, nullptr});
        return v;
    });
    menus_.back().players = true;
}

// The same for connections over the internet.
void Frontend::watchOnline() {
    using Step = Online::Step;
    if (dialog_ && dialog_->about && dialog_->about->step() != Step::Asking) dialog_.reset(), sync();
    if (!session_) return;
    if (view_ == View::Game && !dialog_ && menus_.empty())
        if (const auto o = session_->onlineIn({Step::Asking})) askOnline(o);
    // Most connections take no time at all, so only show those that do.
    const auto now = std::chrono::steady_clock::now();
    auto slow = session_->onlineIn({Step::Looking, Step::Connecting, Step::Waiting});
    if (!slow) calmSince_ = now;
    if (slow && now - calmSince_ < std::chrono::milliseconds(400)) slow = nullptr;
    const bool online = session_->onlineIn({Step::Open}) != nullptr;
    if (slow != reaching_ || online != online_) reaching_ = slow, online_ = online, redraw();
    if (reaching_ && dots() != shownDots_) shownDots_ = dots(), redraw();
    const std::string problem = session_->onlineProblem();
    if (!problem.empty()) toast(problem);
}

void Frontend::askOnline(const std::shared_ptr<Online>& o) {
    std::string text;
    if (o->waits()) text = "This game wants to let others on the network connect to this computer, at port " + std::to_string(o->port()) + ".";
    else if (o->place()[0] == ':') text = "This game wants to exchange messages with other computers, at port " + std::to_string(o->port()) + ".";
    else text = "This game wants to connect to\n" + o->place() + (o->instead().empty() ? "" : "\n(your list says so instead of " + o->instead() + ")");
    askedAt_ = std::chrono::steady_clock::now();
    ask({Icon::Globe, "Go online?", text + "\n\nThe connection is not encrypted. Your answer counts until you leave the game.", "Allow", "No",
         [this, o] { if (session_) session_->answerOnline(o->place(), true); },
         [this, o] { if (session_) session_->answerOnline(o->place(), false); }, o, true});
}

void Frontend::watchTexts() {
    if (!session_ || session_->status() != Session::Status::Running || view_ != View::Game || dialog_ || !menus_.empty()) return;
    Texts& texts = session_->texts();
    if (Texts::Message m; texts.asking(m)) {
        lastText_ = m.copy;
        if (m.text.size() > 400) {
            size_t n = 400;
            while (n && (u8(m.text[n]) & 0xC0) == 0x80) n--;
            m.text = m.text.substr(0, n) + "...";
        }
        askedAt_ = std::chrono::steady_clock::now();
        ask({Icon::Letter, "Text message", "Mophoenix never really sends it. What should the game believe?\n\nTo " + m.number + ":\n" + m.text, "It was sent", "It failed",
             [this] { if (session_) session_->texts().answer(true); },
             [this] { if (session_) session_->texts().answer(false); }, nullptr, true});
    } else if (texts.hungry() > 400) {
        askedAt_ = std::chrono::steady_clock::now();
        ask({Icon::Letter, "Waiting for a text message", "The game goes on when it gets a message from another player. Copy the text they gave you, then choose Paste.", "Paste", "Stop waiting",
             [this] { giveText(); },
             [this] { if (session_) session_->texts().stopWaiting(); }, nullptr, true});
    } else if (texts.listens() && !textHint_) {
        textHint_ = true;
        toast("This game can get text messages, see the menu");
    }
}

void Frontend::textMenu() {
    openMenu("Text messages", [this] {
        std::vector<Item> v;
        if (!lastText_.empty()) v.push_back({Icon::Letter, "Copy what the game sent", "", false, false, [this] { host_.copy(lastText_), toast("Copied"); }});
        if (session_ && session_->texts().listens()) v.push_back({Icon::Down, "Paste one for the game", "", false, false, [this] { giveText(); }});
        return v;
    });
}

void Frontend::giveText() {
    if (!session_) return;
    if (session_->texts().give(host_.copied())) return toast("The game has a new message");
    problem("What you copied is not a message for this game. Copy all of it, from the first letter to the last.");
}

void Frontend::onlineMenu() {
    openMenu("Online games", [this] {
        const bool on = settings_.get("online", 1) != 0;
        std::vector<Item> v;
        v.push_back({Icon::Count, "Ask before connecting", "", false, on, [this] { settings_.set("online", 1); }});
        v.push_back({Icon::Count, "Never connect", "", false, !on, [this] { settings_.set("online", 0); }});
        v.push_back({Icon::Folder, "Replacement servers", "servers.txt", false, false, [this] {
                         const std::string example = ServerList::kExample;
                         if (!fileExists(serversFile())) writeFile(serversFile(), reinterpret_cast<const u8*>(example.data()), example.size());
                         host_.showFile(serversFile());
                     }});
        return v;
    });
}

void Frontend::giveUp() {
    if (reaching_) {
        reaching_->close();
        watchOnline();
        return sync();
    }
    if (connection_) connection_->close();
    watchConnection();
    sync();
}

void Frontend::saveState(bool load) {
    if (!session_) return;
    if (together()) return toast("Not possible while playing together");
    try {
        if (load) session_->loadState();
        else session_->saveState();
        toast(load ? "State loaded" : "State saved");
    } catch (const std::exception& e) {
        toast(e.what());
    }
}

void Frontend::screenshot() {
    if (!session_) return;
    const Picture p = session_->picture();
    const Bytes png = encodePng(p.pixels.data(), p.width, p.height, 3);
    const std::string file = library_.screenshotDir() + "/" + safeFileName(session_->game().title + format(" %Y-%m-%d %H-%M-%S")) + ".png";
    toast(writeFile(file, png.data(), png.size()) ? "Screenshot saved" : "The screenshot could not be saved");
}

void Frontend::askReport() {
    ask({Icon::Warning, "Report a problem",
         "Mophoenix saves two files: one with details about this game and what went wrong, and the picture you see now. The game itself is not in them.\n\nNothing is sent.", "Save", "Cancel",
         [this] { saveReport(); }});
}

void Frontend::saveReport() {
    if (!session_) return;
    const std::string stem = library_.reportDir() + "/" + safeFileName(session_->game().title + format(" %Y-%m-%d %H-%M-%S"));
    const std::string text = "Mophoenix " + version_ + ", " + kSystem + "\n" + session_->report() + "\nWhat did you do, and what did you expect?\n\n";
    const Picture p = session_->picture();
    const Bytes png = encodePng(p.pixels.data(), p.width, p.height, 2);
    if (!writeFile(stem + ".txt", reinterpret_cast<const u8*>(text.data()), text.size()) || !writeFile(stem + ".png", png.data(), png.size()))
        return problem("The report could not be saved.");
    ask({Icon::Warning, "Report saved", "Look through the text first if you like. Then open the project page, which needs a GitHub account, and drop both files there. Please do not attach the game.",
         "Project page", "Close", [this] { host_.openPage(std::string(kPage) + "/issues/new"); }});
    host_.showFile(stem + ".txt");
}

void Frontend::toggleFullscreen() {
    host_.setFullscreen(!host_.fullscreen());
    if (host_.fullscreen() && view_ == View::Game) toast("Esc or F11 leaves full screen, F3 opens the menu");
    redraw();
}

void Frontend::gameKey(int code, Nav nav) {
    if (session_->status() != Session::Status::Running && nav == Nav::Enter) return play(std::string(session_->game().id));
    switch (nav) {
    case Nav::Esc: return host_.fullscreen() ? host_.setFullscreen(false) : leaveGame();
    case Nav::F2: return openControls();
    case Nav::F3: return mainMenu();
    case Nav::F5: return saveState(false);
    case Nav::F8: return saveState(true);
    case Nav::F12: return screenshot();
    case Nav::P: case Nav::Pause:
        if (keys_.owner(code) < 0) return togglePause();
        break;
    default: break;
    }
}

// ------------------------------------------------------------------- input

void Frontend::keyDown(int code, Nav nav, bool repeat) {
    if (dialog_) {
        if (repeat) return;
        if (nav == Nav::Enter && !dialog_->yes.empty()) answer(true);
        else if (nav == Nav::Enter || nav == Nav::Esc) answer(false);
        return;
    }
    if (!menus_.empty()) return menuKey(repeat && nav != Nav::Up && nav != Nav::Down ? Nav::None : nav);
    if (view_ == View::Controls) return repeat ? void() : controlsKey(code, nav);
    if (nav == Nav::F11) return repeat ? void() : toggleFullscreen();
    if (view_ == View::Game && waiting()) {
        if (nav == Nav::Esc && !repeat) giveUp();
        return;
    }
    if (view_ == View::Library) return libraryKey(nav, repeat);
    if (repeat) return;
    if (nav == Nav::Tab) tabKey_ = code;
    down_.insert(code);
    sync();
    gameKey(code, nav);
}

void Frontend::keyUp(int code) {
    if (down_.erase(code)) sync();
}

void Frontend::releaseKeys() {
    down_.clear();
    pen_ = false;
    sync();
}

void Frontend::setPads(const std::set<int>& pads, bool connected) {
    if (connected != padConnected_) padConnected_ = connected, redraw();
    if (pads == pads_) return;
    const std::set<int> before = std::exchange(pads_, pads);
    auto pressed = [&](int code) { return pads.count(code) && !before.count(code); };
    const bool front = dialog_ || !menus_.empty();
    if (front || view_ == View::Library) {
        const std::pair<int, Nav> keys[] = {{PadUp, Nav::Up}, {StickUp, Nav::Up}, {PadDown, Nav::Down}, {StickDown, Nav::Down}, {PadA, Nav::Enter},
                                            {PadB, front ? Nav::Esc : Nav::None}, {PadStart, Nav::F3}};
        for (auto& k : keys)
            if (pressed(k.first)) return keyDown(0, k.second, false);
        return;
    }
    if (view_ == View::Controls) {
        for (int code : pads)
            if (listening_ && !before.count(code)) bind(padKeys_, code, padName(code));
        return redraw();
    }
    sync();
    if (waiting()) return pressed(PadB) || pressed(PadBack) ? giveUp() : void();
    if (pressed(PadStart) && padKeys_.owner(PadStart) < 0) togglePause();
    if (pressed(PadBack) && padKeys_.owner(PadBack) < 0) leaveGame();
}

const Frontend::Hot* Frontend::hotAt(int x, int y) const {
    for (auto h = hots_.rbegin(); h != hots_.rend(); ++h)
        if (h->box.has(x, y)) return &*h;
    return nullptr;
}

// Is there a phone with a pen, and is this on its screen?
bool Frontend::touches(int x, int y) const {
    if (!session_ || view_ != View::Game || dialog_ || !menus_.empty() || waiting() || userPaused_ || hotAt(x, y)) return false;
    if (session_->status() != Session::Status::Running || !kDevices[size_t(deviceFor(session_->game()))].pen) return false;
    return x >= place_.x && y >= place_.y && x < place_.x + place_.w && y < place_.y + place_.h;
}

void Frontend::movePen(int x, int y) {
    if (place_.w <= 0 || place_.h <= 0 || frame_.game.width <= 0) return;
    penX_ = clampv(int(std::floor((x + 0.5 - place_.x) / place_.w * frame_.game.width)), 0, frame_.game.width - 1);
    penY_ = clampv(int(std::floor((y + 0.5 - place_.y) / place_.h * frame_.game.height)), 0, frame_.game.height - 1);
    sync();
}

void Frontend::press(int x, int y) {
    pen_ = touches(x, y);
    if (pen_) movePen(x, y);
}

void Frontend::release() {
    if (pen_) pen_ = false, sync();
}

void Frontend::mouseMove(int x, int y) {
    if (x == mouseX_ && y == mouseY_) return;
    if (pen_ && (x != -1 || y != -1)) movePen(x, y);
    mouseX_ = x, mouseY_ = y;
    if (!menus_.empty() && !dialog_) { // the bar follows the mouse
        Menu& m = menus_.back();
        const int count = int(m.items().size());
        for (size_t i = 0; i < hots_.size() && int(i) < count - m.first; i++)
            if (hots_[i].box.h == kItem && hots_[i].box.has(x, y)) m.selected = m.first + int(i);
    }
    redraw();
}

void Frontend::click(int x, int y) {
    mouseX_ = x, mouseY_ = y;
    if (const Hot* h = hotAt(x, y)) {
        const Action0 run = h->left;
        if (run) run();
    } else if (!menus_.empty()) {
        closeMenus();
    } else {
        listening_ = false;
    }
    redraw();
}

void Frontend::rightClick(int x, int y) {
    mouseX_ = x, mouseY_ = y;
    if (dialog_) return;
    if (!menus_.empty()) return back();
    const Hot* h = hotAt(x, y);
    const Action0 run = h ? h->right : nullptr;
    if (run) run();
    else if (!h && view_ != View::Controls) mainMenu();
    redraw();
}

void Frontend::doubleClick(int x, int y) {
    if (view_ == View::Game && menus_.empty() && !dialog_ && !hotAt(x, y) && !touches(x, y)) toggleFullscreen();
}

void Frontend::wheel(int steps) {
    if (!menus_.empty()) {
        for (int i = 0; i < std::abs(steps); i++) menuKey(steps > 0 ? Nav::Up : Nav::Down);
    } else if (view_ == View::Library && !dialog_) {
        first_ = clampv(first_ - steps, 0, std::max(0, int(library_.games().size()) - rows_));
        redraw();
    }
}

void Frontend::tick() {
    watchConnection();
    watchOnline();
    watchTexts();
    if (toastUntil_ != std::chrono::steady_clock::time_point{} && std::chrono::steady_clock::now() >= toastUntil_) toastUntil_ = {}, redraw();
    if (view_ != View::Game || !host_.fullscreen())
        if (clock_ != format("%H:%M")) redraw();
}

} // namespace mpx
