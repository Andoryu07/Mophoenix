#include "painter.h"

#include <algorithm>

namespace mpx {

const std::vector<Theme> kThemes = {
    {"Green", 0xFFC3D19B, 0xFFA6B77E, 0xFF55653F, 0xFF1E2A1B, false},
    {"Ice blue", 0xFFBFDCE6, 0xFF9BBFCD, 0xFF436779, 0xFF0F2635, false},
    {"Amber", 0xFFF0B548, 0xFFD6962F, 0xFF7A480C, 0xFF2C1703, false},
    {"Silver", 0xFFD5D7D0, 0xFFB4B7AE, 0xFF5F635C, 0xFF1A1C19, false},
    {"Night", 0xFF151C17, 0xFF2B372D, 0xFF82A083, 0xFFCDE8BC, true},
};

static int luma(Color c) { return int(((c >> 16) & 255) * 77 + ((c >> 8) & 255) * 150 + (c & 255) * 29) >> 8; }

Picture resize(const Picture& p, int width, int height) {
    Picture out;
    out.width = std::max(1, width);
    out.height = std::max(1, height);
    out.pixels.resize(size_t(out.width) * size_t(out.height));
    for (int y = 0; y < out.height; y++)
        for (int x = 0; x < out.width; x++) {
            const int x0 = int(s64(x) * p.width / out.width), x1 = std::max(x0 + 1, int(s64(x + 1) * p.width / out.width));
            const int y0 = int(s64(y) * p.height / out.height), y1 = std::max(y0 + 1, int(s64(y + 1) * p.height / out.height));
            u32 r = 0, g = 0, b = 0;
            for (int v = y0; v < y1; v++)
                for (int u = x0; u < x1; u++) {
                    const Color c = p.pixels[size_t(v) * size_t(p.width) + size_t(u)];
                    r += (c >> 16) & 255, g += (c >> 8) & 255, b += c & 255;
                }
            const u32 n = u32((x1 - x0) * (y1 - y0));
            out.pixels[size_t(y) * size_t(out.width) + size_t(x)] = rgb(r / n, g / n, b / n);
        }
    return out;
}

void fitInside(const Picture& p, int width, int height, int& w, int& h) {
    const int whole = std::min(width / p.width, height / p.height);
    if (whole >= 1) {
        w = p.width * whole, h = p.height * whole;
        return;
    }
    w = std::max(1, width), h = std::max(1, int(s64(p.height) * width / p.width));
    if (h > height) h = std::max(1, height), w = std::max(1, int(s64(p.width) * height / p.height));
}

void Painter::frame(const Box& b, Color c) {
    if (b.w <= 0 || b.h <= 0) return;
    fill({b.x, b.y, b.w, 1}, c);
    fill({b.x, b.bottom(), b.w, 1}, c);
    fill({b.x, b.y, 1, b.h}, c);
    fill({b.right(), b.y, 1, b.h}, c);
}

void Painter::soften(const Box& b, Color outside) {
    for (int x : {b.x, b.right()})
        for (int y : {b.y, b.bottom()}) s.put(x, y, outside);
}

void Painter::hatch(const Box& b, Color a, Color c) {
    for (int y = b.y; y <= b.bottom(); y++)
        for (int x = b.x; x <= b.right(); x++) s.put(x, y, (x + y) & 1 ? a : c);
}

void Painter::dots(int x0, int y0, int x1, int y1, Color c) {
    for (int x = x0, y = y0; x <= x1 && y <= y1; x += x1 > x0 ? 2 : 0, y += x1 > x0 ? 0 : 2) {
        s.put(x, y, c);
        if (x0 == x1 && y0 == y1) break;
    }
}

void Painter::popup(const Box& b, const std::string& title) {
    fill({b.x + 3, b.y + 3, b.w, b.h}, t.night ? t.soft : t.mid);
    fill(b, t.back);
    frame(b, t.ink);
    fill({b.x, b.y, b.w, 14}, t.ink);
    text(b.x + 6, b.y + 1, title, t.back, true, b.w - 12);
}

void Painter::icon(int x, int y, Icon i, Color c, int zoom) {
    const Glyph& g = mpx::icon(i);
    for (int v = 0; v < g.height; v++)
        for (int u = 0; u < g.width; u++)
            if (g.bits[size_t(v) * size_t(g.width) + size_t(u)]) fill({x + u * zoom, y + v * zoom, zoom, zoom}, c);
}

static FontRequest request(bool bold, int zoom) {
    FontRequest f;
    f.pixels = zoom > 1 ? 20 : 11;
    f.bold = bold;
    return f;
}

int Painter::width(const std::string& str, bool bold, int zoom) { return textWidth(decodeUtf8(str), uiFont(), request(bold, zoom)); }

int Painter::text(int x, int y, const std::string& str, Color c, bool bold, int room, int zoom) {
    const FontRequest f = request(bold, zoom);
    std::vector<u32> u = decodeUtf8(str);
    int w = textWidth(u, uiFont(), f);
    if (w > room) {
        while (!u.empty() && (w > room || u.back() == ' ')) {
            if (u.back() == 0x2026) u.pop_back();
            if (!u.empty()) u.pop_back();
            u.push_back(0x2026);
            w = textWidth(u, uiFont(), f);
            if (u.size() == 1) break;
        }
    }
    s.text(x, y, u, uiFont(), f, c);
    return w;
}

void Painter::centred(const Box& b, const std::string& str, Color c, bool bold) {
    // The capitals sit in rows 3 to 9 of a line, and the last column of a text is a gap.
    text(b.x + (b.w - std::min(b.w, width(str, bold)) + 1) / 2, b.y + (b.h - 7) / 2 - 3, str, c, bold, b.w);
}

std::vector<std::string> Painter::wrap(const std::string& str, int room, bool bold) {
    std::vector<std::string> lines(1);
    size_t i = 0;
    while (i < str.size()) {
        if (str[i] == '\n') {
            lines.emplace_back();
            i++;
            continue;
        }
        size_t end = str.find_first_of(" \n", i);
        if (end == std::string::npos) end = str.size();
        std::string word = str.substr(i, end - i);
        while (width(word, bold) > room && word.size() > 1) { // too long for any line
            size_t n = word.size() - 1;
            while (n > 1 && (width(word.substr(0, n), bold) > room || (u8(word[n]) & 0xC0) == 0x80)) n--;
            if (lines.back().empty()) lines.pop_back();
            lines.push_back(word.substr(0, n));
            word.erase(0, n);
            lines.emplace_back();
        }
        std::string& line = lines.back();
        if (!line.empty() && width(line + " " + word, bold) > room) lines.push_back(word);
        else line += (line.empty() ? "" : " ") + word;
        i = end + (end < str.size() && str[end] == ' ');
    }
    return lines;
}

int Painter::keycap(int x, int y, const std::string& name, bool pressed) {
    const Box b = {x, y, keycapWidth(name), 12};
    fill(b, pressed ? t.ink : t.back);
    frame(b, t.ink);
    if (!pressed) fill({b.x + 1, b.bottom() - 1, b.w - 2, 1}, t.soft);
    soften(b, t.back);
    text(x + 4, y - 1, name, pressed ? t.back : t.ink);
    return b.w;
}

void Painter::picture(int x, int y, const Picture& p) {
    for (int v = 0; v < p.height; v++)
        for (int u = 0; u < p.width; u++) s.put(x + u, y + v, p.pixels[size_t(v) * size_t(p.width) + size_t(u)] | 0xFF000000u);
}

void Painter::lcdPicture(int x, int y, const Picture& p) {
    static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    // Use the whole range: many games are dark.
    int count[256] = {}, low = 0, high = 255;
    for (Color c : p.pixels) count[luma(c)]++;
    const int spare = int(p.pixels.size()) / 50;
    for (int n = count[0]; n <= spare && low < 255; n += count[low]) low++;
    for (int n = count[255]; n <= spare && high > 0; n += count[high]) high--;
    if (high - low < 24) low = 0, high = 255;
    Color shades[4] = {t.ink, t.mid, t.soft, t.back};
    if (t.night) std::swap(shades[0], shades[3]), std::swap(shades[1], shades[2]);
    for (int v = 0; v < p.height; v++)
        for (int u = 0; u < p.width; u++) {
            const int l = clampv((luma(p.pixels[size_t(v) * size_t(p.width) + size_t(u)]) - low) * 255 / (high - low), 0, 255);
            s.put(x + u, y + v, shades[clampv((l * 48 / 255 + bayer[v & 3][u & 3]) / 16, 0, 3)]);
        }
}

} // namespace mpx
