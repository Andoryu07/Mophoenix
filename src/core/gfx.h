// The phone's display: a 32-bit frame buffer with a 256 entry palette.
#pragma once
#include "util.h"

namespace mpx {

using Color = u32; // 0xFFRRGGBB

inline Color rgb(u32 r, u32 g, u32 b) { return 0xFF000000u | (r << 16) | (g << 8) | b; }
Color fromRgb555(u32 v);
Color fromRgb565(u32 v);
Color fromRgb332(u32 v);
u32 toRgb555(Color c);
u32 toRgb332(Color c);

enum PixelFormat : u8 {
    Mono = 0,
    Gray4 = 1,
    Gray16 = 2,
    Pal2 = 3,
    Pal4 = 4,
    Pal16 = 5,
    Pal256 = 6,
    Rgb332 = 7,
    Rgb565 = 8,
    Rgb555 = 9,
    Rgb888 = 10,
    Argb8888 = 11,
    Rgb444 = 12,
    Argb4444 = 13,
    Argb1555 = 14,
};

int bitsPerPixel(int format); // 0 when unknown

struct Glyph {
    int width = 0, height = 0; // of the bitmap
    int left = 0, top = 0;     // bitmap position relative to the pen and line top
    int advance = 0;
    Bytes bits; // one byte per pixel
};

struct FontRequest {
    int pixels = 11;
    bool bold = false, italic = false, underline = false, mono = false;
    bool operator==(const FontRequest& o) const {
        return pixels == o.pixels && bold == o.bold && italic == o.italic && underline == o.underline && mono == o.mono;
    }
};

// System text. The host may supply native fonts; the core has a built-in one.
struct FontSource {
    virtual ~FontSource() = default;
    virtual int lineHeight(const FontRequest& font) = 0;
    virtual const Glyph& glyph(const FontRequest& font, u32 codepoint) = 0;
};
FontSource& builtinFont();

struct Blit {
    const u8* pixels = nullptr;
    size_t size = 0;
    int format = Rgb332;
    int width = 0, height = 0;
    int paletteOffset = 0;
    bool transparent = false; // skip pixels with value 0
    bool flipX = false, flipY = false;
};

class Screen {
public:
    Screen(int width, int height);

    const int width, height;
    std::vector<Color> pixels;
    Color palette[256];

    void resetClip();
    // Right and bottom edges are inclusive, as in the mophun API.
    void setClip(int x0, int y0, int x1, int y1);

    void put(int x, int y, Color c) {
        if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1) pixels[size_t(y) * width + x] = c;
    }
    Color get(int x, int y) const {
        return x >= 0 && x < width && y >= 0 && y < height ? pixels[size_t(y) * width + x] : 0xFF000000u;
    }
    void clear(Color c);
    void fillRect(int x0, int y0, int x1, int y1, Color c);
    void line(int x0, int y0, int x1, int y1, Color c);
    void triangle(int x0, int y0, int x1, int y1, int x2, int y2, Color c);
    void blit(int x, int y, const Blit& b);
    void text(int x, int y, const std::vector<u32>& s, FontSource& src, const FontRequest& font, Color c);
    void state(Archive& ar);

    int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0; // half-open clip rectangle
};

int textWidth(const std::vector<u32>& s, FontSource& src, const FontRequest& font);

} // namespace mpx
