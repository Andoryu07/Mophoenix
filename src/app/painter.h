// Draws the interface in the four shades of a phone's display.
#pragma once
#include "art.h"
#include "library.h"

namespace mpx {

struct Theme {
    const char* name;
    Color back, soft, mid, ink; // from the backlight to a dark pixel
    bool night;                 // light on dark
};
extern const std::vector<Theme> kThemes;

struct Box {
    int x = 0, y = 0, w = 0, h = 0;
    int right() const { return x + w - 1; } // inclusive, like the drawing calls
    int bottom() const { return y + h - 1; }
    bool has(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    Box inset(int n) const { return {x + n, y + n, w - 2 * n, h - 2 * n}; }
};

// Scaled down by averaging, or up by whole pixels.
Picture resize(const Picture& p, int width, int height);
// The largest size with the picture's shape inside the space. Only enlarges by whole multiples.
void fitInside(const Picture& p, int width, int height, int& w, int& h);

class Painter {
public:
    Painter(Screen& s, const Theme& t) : s(s), t(t) {}
    Screen& s;
    const Theme& t;

    void fill(const Box& b, Color c) { if (b.w > 0 && b.h > 0) s.fillRect(b.x, b.y, b.right(), b.bottom(), c); }
    void frame(const Box& b, Color c);              // one pixel wide
    void soften(const Box& b, Color outside);       // takes the corner pixels off
    void hatch(const Box& b, Color a, Color c);     // checkerboard
    void dots(int x0, int y0, int x1, int y1, Color c); // dotted line, straight only
    void popup(const Box& b, const std::string& title); // framed, with a hard shadow
    void icon(int x, int y, Icon i, Color c, int zoom = 1);
    // Cuts the text off with dots when it is wider than `room`. Returns its width.
    int text(int x, int y, const std::string& str, Color c, bool bold = false, int room = 1 << 20, int zoom = 1);
    void centred(const Box& b, const std::string& str, Color c, bool bold = false);
    static int width(const std::string& str, bool bold = false, int zoom = 1);
    static std::vector<std::string> wrap(const std::string& str, int width, bool bold = false);
    // A key with its name on it. Returns the width.
    int keycap(int x, int y, const std::string& name, bool pressed);
    static int keycapWidth(const std::string& name) { return width(name) + 7; }
    void picture(int x, int y, const Picture& p);
    void lcdPicture(int x, int y, const Picture& p); // in the four shades
};

} // namespace mpx
