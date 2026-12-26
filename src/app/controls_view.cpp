#include "controls_view.h"

#include <algorithm>
#include <cmath>

namespace mpx {

namespace {
constexpr Color kBack = 0xFF14161D, kPanel = 0xFF1E212B, kButton = 0xFF2A2F3D, kHover = 0xFF46506A, kText = 0xFFF1F3F9, kDim = 0xFF9AA3B8,
                kAccent = 0xFFFF7A2A, kLit = 0xFFFFB070, kInk = 0xFF1A0D04, kDark = 0xFF0C0D12;
constexpr float kScale = 0.7f;
constexpr int kPhoneX = 12, kPhoneY = 36, kLeft = 182, kRight = ControlsView::kWidth - 12;

FontRequest font(int pixels) {
    FontRequest f;
    f.pixels = pixels;
    return f;
}
int widthOf(const std::string& t, int pixels = 11) { return textWidth(decodeUtf8(t), builtinFont(), font(pixels)); }
void write(Screen& s, int x, int y, const std::string& t, Color c, int pixels = 11) { s.text(x, y, decodeUtf8(t), builtinFont(), font(pixels), c); }
void centred(Screen& s, int x0, int y0, int x1, int y1, const std::string& t, Color c) {
    write(s, (x0 + x1 + 2 - widthOf(t)) / 2, (y0 + y1 + 1 - builtinFont().lineHeight(font(11))) / 2 + 1, t, c);
}
// A box with its corner pixels taken off
void box(Screen& s, int x0, int y0, int x1, int y1, Color c) {
    s.fillRect(x0 + 1, y0, x1 - 1, y1, c);
    s.fillRect(x0, y0 + 1, x1, y1 - 1, c);
}
void arrow(Screen& s, u32 button, int x, int y, Color c) {
    const int r = 4;
    if (button == BtnUp) s.triangle(x - r, y + 2, x + r, y + 2, x, y - 2, c);
    if (button == BtnDown) s.triangle(x - r, y - 2, x + r, y - 2, x, y + 2, c);
    if (button == BtnLeft) s.triangle(x + 2, y - r, x + 2, y + r, x - 2, y, c);
    if (button == BtnRight) s.triangle(x - 2, y - r, x - 2, y + r, x + 2, y, c);
}
} // namespace

void ControlsView::open() {
    chosen_ = -1;
    listening_ = done_ = askReset_ = false;
    message_.clear();
}

void ControlsView::back() {
    if (listening_) listening_ = false;
    else done_ = true;
}

bool ControlsView::press(int code, bool pad) {
    if (!listening_ || chosen_ < 0) return false;
    listening_ = false;
    const int before = (pad ? pads_ : keys_).add(size_t(chosen_), code);
    if (before >= 0) message_ = (pad ? std::string(padName(code)) : keyName_(code)) + " was moved here from \"" + actions()[size_t(before)].label + "\"";
    return true;
}

void ControlsView::click(int x, int y) {
    move(x, y);
    const std::vector<Hot> hots = hots_;
    for (auto h = hots.rbegin(); h != hots.rend(); ++h)
        if (over(h->x0, h->y0, h->x1, h->y1)) return h->run();
    listening_ = askReset_ = false;
}

int ControlsView::button(Screen& s, const std::string& label, int x, int y, bool primary, std::function<void()> run) {
    const int w = widthOf(label) + 16, x1 = x + w - 1, y1 = y + 18;
    const bool hot = over(x, y, x1, y1);
    box(s, x, y, x1, y1, primary ? hot ? kLit : kAccent : hot ? kHover : kButton);
    centred(s, x, y, x1, y1, label, primary ? kInk : kText);
    hots_.push_back({x, y, x1, y1, std::move(run)});
    return w;
}

int ControlsView::chips(Screen& s, Bindings& b, int y, bool pad) {
    const Codes codes = b.codes(size_t(chosen_));
    if (codes.empty()) write(s, kLeft, y + 5, "None", kDim);
    int x = kLeft;
    for (int code : codes) {
        const std::string name = pad ? padName(code) : keyName_(code);
        const int w = std::min(widthOf(name) + 26, kRight - kLeft);
        if (x > kLeft && x + w > kRight) x = kLeft, y += 21;
        const int x1 = x + w - 1;
        const bool hot = over(x, y, x1, y + 17);
        box(s, x, y, x1, y + 17, hot ? kHover : kButton);
        write(s, x + 7, y + 5, name, kText);
        for (int side : {-1, 1}) s.line(x1 - 10, y + 9 - 3 * side, x1 - 4, y + 9 + 3 * side, hot ? kLit : kDim);
        hots_.push_back({x, y, x1, y + 17, [this, &b, code] { b.remove(size_t(chosen_), code), listening_ = false; }});
        x += w + 5;
    }
    return y + 18;
}

void ControlsView::draw(Screen& s, const std::set<int>& down, const std::set<int>& pads, const Picture* game) {
    hots_.clear();
    s.clear(kBack);
    write(s, 12, 9, "Controls", kAccent, 18);
    int x = kRight - (widthOf("Done") + 16) + 1;
    button(s, "Done", x, 9, true, [this] { listening_ = false, done_ = true; });
    const std::string reset = askReset_ ? "Really reset?" : "Reset all";
    button(s, reset, x - 6 - widthOf(reset) - 16, 9, false, [this] {
        if (askReset_) keys_.reset(), pads_.reset(), message_ = "All keys are back to how they were at first";
        askReset_ = !askReset_;
        listening_ = false;
    });

    // The phone
    auto spot = [](const Spot& p, int& x0, int& y0, int& x1, int& y1) {
        x0 = kPhoneX + int(std::lround(p.x * kScale));
        y0 = kPhoneY + int(std::lround(p.y * kScale));
        x1 = kPhoneX + int(std::lround((p.x + p.w) * kScale)) - 1;
        y1 = kPhoneY + int(std::lround((p.y + p.h) * kScale)) - 1;
    };
    int x0, y0, x1, y1;
    spot({0, 0, kPhoneWidth, kPhoneHeight}, x0, y0, x1, y1);
    for (int i = 0, inset[] = {9, 6, 4, 3, 2, 2, 1, 1, 1, 0}; i < 10; i++) s.fillRect(x0 + inset[i], y0 + i, x1 - inset[i], y1 - i, kPanel);
    spot(kPhoneScreen, x0, y0, x1, y1);
    box(s, x0, y0, x1, y1, kDark);
    if (game && game->width > 0 && game->height > 0) {
        const double k = std::min(double(x1 - x0 - 3) / game->width, double(y1 - y0 - 3) / game->height);
        const int w = int(game->width * k), h = int(game->height * k), px = (x0 + x1 + 1 - w) / 2, py = (y0 + y1 + 1 - h) / 2;
        for (int v = 0; v < h; v++)
            for (int u = 0; u < w; u++) s.put(px + u, py + v, game->pixels[size_t(int(v / k)) * size_t(game->width) + size_t(int(u / k))]);
    } else {
        centred(s, x0, y0, x1, y1, "Mophoenix", kAccent);
    }

    std::set<int> pressed;
    if (!listening_) {
        for (int k : down) pressed.insert(keys_.owner(k));
        for (int k : pads) pressed.insert(pads_.owner(k));
    }
    for (int i = 0; i < int(actions().size()); i++) {
        const Action& a = actions()[size_t(i)];
        spot(a.spot, x0, y0, x1, y1);
        const bool lit = pressed.count(i) != 0, chosen = i == chosen_;
        const Color ink = lit || chosen ? kInk : kText;
        box(s, x0, y0, x1, y1, lit ? kLit : chosen ? kAccent : over(x0, y0, x1, y1) ? kHover : kButton);
        if (a.button & (BtnUp | BtnDown | BtnLeft | BtnRight)) arrow(s, a.button, (x0 + x1) / 2, (y0 + y1) / 2, ink);
        else centred(s, x0, y0, x1, y1, a.button == BtnFire2 ? "F2" : a.face, ink);
        hots_.push_back({x0, y0, x1, y1, [this, i] { chosen_ = i, listening_ = true, askReset_ = false; }});
    }

    // The panel beside it
    int y = kPhoneY;
    if (chosen_ < 0) {
        write(s, kLeft, y, "Pick a button", kText, 18);
        y += 28;
        for (const char* line : {"Click a button on the phone,", "then press the key or gamepad", "button that should work it.", "",
                                 "To test your setup, press any", "key: its button lights up."})
            write(s, kLeft, y, line, kDim), y += 12;
    } else {
        write(s, kLeft, y, actions()[size_t(chosen_)].label, kText, 18);
        y += 25;
        if (listening_) {
            box(s, kLeft, y, kRight, y + 31, kAccent);
            write(s, kLeft + 8, y + 6, "Press a key or button...", kInk);
            write(s, kLeft + 8, y + 18, "Esc: cancel", kInk);
            hots_.push_back({kLeft, y, kRight, y + 31, [this] { listening_ = false; }});
            y += 40;
        } else {
            button(s, "Add a key or button", kLeft, y, true, [this] { listening_ = true; });
            y += 28;
        }
        write(s, kLeft, y, "Keyboard", kDim);
        y = chips(s, keys_, y + 12, false) + 8;
        write(s, kLeft, y, "Gamepad", kDim);
        chips(s, pads_, y + 12, true);
    }
    y = kHeight - 70;
    for (const char* line : {"While playing:", "F5 save state, F8 load state", "F11 full screen, F12 screenshot", "P pause, Tab fast, Esc library"})
        write(s, kLeft, y, line, kDim), y += 12;
}

} // namespace mpx
