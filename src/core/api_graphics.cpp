// mophun API: drawing, sprites, tile maps and text.
#include <algorithm>

#include "machine.h"

namespace mpx {

void Machine::vClearScreen() { screen_.clear(color(arg(0))); }
void Machine::vSetForeColor() { fore_ = arg(0); }
void Machine::vSetBackColor() { back_ = arg(0); }
void Machine::vFrameTickCount() { ret(frames_); }

void Machine::vFlipScreen() {
    shown_ = screen_.pixels;
    gl_.clearDepth(); // some games never do
    frames_++;
    frameDone_ = true;
    for (auto& s : streams_)
        if (s.second.dirty) flush(s.second);
    ret(0);
    cpu_.stop();
}

void Machine::vSetPaletteEntry() { screen_.palette[arg(0) & 255] = fromRgb555(arg(1)); }
void Machine::vGetPaletteEntry() { ret(toRgb555(screen_.palette[arg(0) & 255])); }

void Machine::vSetPalette() {
    u32 from = arg(0), start = arg(1) & 255, count = std::min(arg(2) & 0xFFFF, 256u);
    for (u32 i = 0; i < count; i++) screen_.palette[(start + i) & 255] = fromRgb555(mem_.r16(from + i * 2));
}

void Machine::vFindRGBIndex() {
    Color want = fromRgb555(arg(0));
    int best = 0, bestDist = 1 << 30;
    for (int i = 0; i < 256; i++) {
        int dist = 0;
        for (int sh = 0; sh < 24; sh += 8) {
            int d = int((want >> sh) & 255) - int((screen_.palette[i] >> sh) & 255);
            dist += d * d;
        }
        if (dist < bestDist) bestDist = dist, best = i;
    }
    ret(u32(best));
}

void Machine::vSetTransferMode() {
    u32 old = transfer_;
    transfer_ = arg(0);
    ret(old);
}

void Machine::vSetClipWindow() { screen_.setClip(arg16(0), arg16(1), arg16(2), arg16(3)); }
void Machine::vFillRect() { screen_.fillRect(arg16(0), arg16(1), arg16(2), arg16(3), color(fore_)); }
void Machine::vDrawLine() { screen_.line(arg16(0), arg16(1), arg16(2), arg16(3), color(fore_)); }
void Machine::vPlot() { screen_.put(arg16(0), arg16(1), color(fore_)); }
void Machine::vGetPixel() { ret(toRgb555(screen_.get(arg16(0), arg16(1)))); }

void Machine::vDrawFlatPolygon() {
    s16 v[6];
    for (u32 i = 0; i < 6; i++) v[i] = s16(mem_.r16(arg(0) + i * 2));
    screen_.triangle(v[0], v[1], v[2], v[3], v[4], v[5], color(fore_));
}

// Copies 8-bit pixels between memory and the screen. A surface is described by
// { pointer (0 = screen), x, y, stride }.
void Machine::vCopyRect() {
    struct Surface {
        u32 ptr;
        int x, y, stride;
    };
    auto read = [&](u32 a) {
        Surface s{mem_.r32(a), s16(mem_.r16(a + 4)), s16(mem_.r16(a + 6)), s16(mem_.r16(a + 8))};
        return s;
    };
    Surface to = read(arg(0)), from = read(arg(1));
    int w = int(arg(2) & 0xFFFF), h = int(arg(3) & 0xFFFF);
    if (w > 4096 || h > 4096) return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            u32 v = from.ptr ? mem_.r8(from.ptr + u32((from.y + y) * from.stride + from.x + x))
                             : toRgb332(screen_.get(from.x + x, from.y + y));
            if (to.ptr) mem_.w8(to.ptr + u32((to.y + y) * to.stride + to.x + x), v);
            else screen_.put(to.x + x, to.y + y, fromRgb332(v));
        }
}

// ---------------------------------------------------------------- sprites

// Sprite header: palette offset, format, centre x/y, width, height, pixels.
void Machine::drawSprite(int x, int y, u32 a, bool keyed) {
    if (!a) return;
    Blit b;
    b.paletteOffset = int(mem_.r8(a));
    b.format = int(mem_.r8(a + 1));
    int cx = s16(mem_.r16(a + 2)), cy = s16(mem_.r16(a + 4));
    b.width = int(mem_.r16(a + 6));
    b.height = int(mem_.r16(a + 8));
    int bpp = bitsPerPixel(b.format);
    if (!bpp || !b.width || !b.height || b.width > 2048 || b.height > 2048) return;
    b.size = (size_t(b.width) * b.height * bpp + 7) / 8;
    b.pixels = mem_.ptr(a + 10, u32(b.size));
    if (!b.pixels) return;
    b.transparent = keyed || (transfer_ & 1) || (keyedRgb332_ && b.format == Rgb332);
    b.flipX = transfer_ & 2;
    b.flipY = transfer_ & 4;
    screen_.blit(x - cx, y - cy, b);
}

void Machine::drawSprites() {
    for (const Sprite& s : sprites_) drawSprite(s.x, s.y, s.addr, true);
}

void Machine::vDrawObject() { drawSprite(arg16(0), arg16(1), arg(2), false); }

void Machine::vDrawTile() {
    u32 mode = arg(1);
    Blit b;
    b.format = int(mode & 7);
    b.width = b.height = 8;
    b.size = size_t(8) * bitsPerPixel(b.format);
    b.pixels = mem_.ptr(arg(0), u32(b.size));
    if (!b.pixels) return;
    b.paletteOffset = int((mode >> 8) & 255);
    b.transparent = (mode & 8) != 0;
    screen_.blit(arg16(2), arg16(3), b);
}

void Machine::vSpriteInit() {
    sprites_.assign(arg(0) & 255, Sprite());
    ret(1);
}
void Machine::vSpriteDispose() { sprites_.clear(); }
void Machine::vSpriteClear() { std::fill(sprites_.begin(), sprites_.end(), Sprite()); }

void Machine::vSpriteSet() {
    u32 slot = arg(0) & 255;
    if (slot < sprites_.size()) sprites_[slot] = {arg(1), arg16(2), arg16(3)};
}

void Machine::vUpdateSprite() { drawSprites(); }

s32 Machine::collide(int x, int y, int w, int h, u32 from, u32 to) const {
    for (u32 i = from; i <= to && i < sprites_.size(); i++) {
        const Sprite& s = sprites_[i];
        if (!s.addr) continue;
        int sw = int(mem_.r16(s.addr + 6)), sh = int(mem_.r16(s.addr + 8));
        if (x < s.x + sw && x + w > s.x && y < s.y + sh && y + h > s.y) return s32(i);
    }
    return -1;
}

void Machine::vSpriteCollision() {
    u32 slot = arg(0) & 255;
    if (slot >= sprites_.size() || !sprites_[slot].addr) return ret(~0u);
    const Sprite& s = sprites_[slot];
    ret(u32(collide(s.x, s.y, int(mem_.r16(s.addr + 6)), int(mem_.r16(s.addr + 8)), arg(1) & 255, arg(2) & 255)));
}

void Machine::vSpriteBoxCollision() {
    u32 r = arg(0);
    ret(u32(collide(s16(mem_.r16(r)), s16(mem_.r16(r + 2)), int(mem_.r16(r + 4)), int(mem_.r16(r + 6)), arg(1) & 255,
                    arg(2) & 255)));
}

// ------------------------------------------------------------------- maps

// The header may live on the caller's stack, so it is copied here and not
// looked at again until the game says that it changed.
void Machine::readMap(u32 a) {
    map_ = Map();
    if (!mem_.valid(a, 24)) return;
    map_.flags = u8(mem_.r8(a));
    map_.format = u8(mem_.r8(a + 1));
    map_.width = u8(mem_.r8(a + 2));
    map_.height = u8(mem_.r8(a + 3));
    map_.speed = u8(mem_.r8(a + 4));
    map_.xPan = s16(mem_.r16(a + 8));
    map_.yPan = s16(mem_.r16(a + 10));
    map_.x = s16(mem_.r16(a + 12));
    map_.y = s16(mem_.r16(a + 14));
    map_.cells = mem_.r32(a + 16);
    map_.tiles = mem_.r32(a + 20);
    map_.valid = map_.width && map_.height && map_.cells && map_.tiles;
}

u32 Machine::mapCell(u32 x, u32 y, bool attribute) const {
    x &= 255;
    y &= 255;
    if (!map_.valid || x >= map_.width || y >= map_.height || (attribute && !map_.flags)) return 0;
    return map_.cells + (y * map_.width + x) * (map_.flags ? 2 : 1) + attribute;
}

void Machine::vMapInit() {
    readMap(arg(0));
    ret(1);
}
void Machine::vMapDispose() { map_ = Map(); }
void Machine::vMapSetXY() {
    map_.x = arg16(0);
    map_.y = arg16(1);
}
void Machine::vMapGetTile() { ret(mem_.r8(mapCell(arg(0), arg(1), false))); }
void Machine::vMapGetAttribute() { ret(mem_.r8(mapCell(arg(0), arg(1), true))); }
void Machine::vMapSetTile() { mem_.w8(mapCell(arg(0), arg(1), false), arg(2)); }
void Machine::vMapSetAttribute() { mem_.w8(mapCell(arg(0), arg(1), true), arg(2)); }

void Machine::drawMap() {
    if (!map_.valid) return;
    const int bpp = bitsPerPixel(map_.format);
    if (!bpp) return;
    const u32 tileSize = u32(8 * bpp);
    // For small palettes the attribute's high bits choose colours, otherwise
    // they mark tiles that animate.
    const bool banked = map_.format >= Pal2 && map_.format <= Pal16;
    auto floorDiv = [](int a) { return a >= 0 ? a / 8 : -((7 - a) / 8); };
    const int firstX = floorDiv(map_.x), firstY = floorDiv(map_.y);
    const int startX = map_.xPan - (map_.x - firstX * 8), startY = map_.yPan - (map_.y - firstY * 8);

    // The map only covers the area right of and below its pan position.
    const int clipX = screen_.cx0, clipY = screen_.cy0;
    screen_.cx0 = std::max(clipX, int(map_.xPan));
    screen_.cy0 = std::max(clipY, int(map_.yPan));
    for (int ty = firstY, y = startY; y < screen_.cy1 && ty < map_.height; ty++, y += 8) {
        if (ty < 0) continue;
        for (int tx = firstX, x = startX; x < screen_.cx1 && tx < map_.width; tx++, x += 8) {
            if (tx < 0) continue;
            u32 cell = mapCell(u32(tx), u32(ty), false);
            u32 tile = mem_.r8(cell);
            if (!tile--) continue;
            u32 attr = map_.flags ? mem_.r8(cell + 1) : 0;
            if (!banked) {
                if (attr & 0x40) tile += map_.frame & 1;
                else if (attr & 0x80) tile += map_.frame & 3;
            }
            Blit b;
            b.format = map_.format;
            b.width = b.height = 8;
            b.size = tileSize;
            b.pixels = mem_.ptr(map_.tiles + tile * tileSize, tileSize);
            if (!b.pixels) continue;
            b.paletteOffset = banked ? int(attr & 0xF0) : 0;
            b.transparent = attr & 1;
            screen_.blit(x, y, b);
        }
    }
    screen_.cx0 = clipX;
    screen_.cy0 = clipY;
    if (map_.speed && ++map_.passed > map_.speed) {
        map_.frame = (map_.frame + 1) & 3;
        map_.passed = 0;
    }
}

void Machine::vUpdateMap() { drawMap(); }
void Machine::vUpdateSpriteMap() {
    drawMap();
    drawSprites();
}

// ------------------------------------------------------------------- text

std::vector<u32> Machine::text(u32 a, bool wide) const {
    std::vector<u32> s;
    while (a && s.size() < 4096) {
        u32 c = wide ? mem_.r16(a) : mem_.r8(a);
        if (!c) break;
        if (c != 0xFEFF) s.push_back(c);
        a += wide ? 2 : 1;
    }
    return s;
}

std::string Machine::cstr(u32 a) const {
    std::string s;
    while (a && s.size() < 65536) {
        u32 c = mem_.r8(a++);
        if (!c) break;
        s += char(c);
    }
    return s;
}

void Machine::vSelectFont() {
    u32 size = arg(0), style = arg(1);
    FontRequest f;
    if (size & 0x80000000u) f.pixels = clampv(int(size & 0xFFFF), 6, 48);
    else if (size & 0x40000000u) f.pixels = clampv(int((size & 0xFFFF) * 4 / 3), 6, 48);
    else f.pixels = size == 1 ? 9 : size == 2 ? 15 : 11;
    f.italic = style & 1;
    f.bold = style & 2;
    f.underline = style & 4;
    f.mono = style & 8;
    font_ = f;
    ret(style);
}

void Machine::drawText(bool wide) {
    auto s = text(arg(2), wide);
    screen_.text(arg16(0), arg16(1), s, fontSource(), font_, color(fore_));
    ret(0);
}
void Machine::vTextOut() { drawText(false); }
void Machine::vTextOutU() { drawText(true); }

static u32 extent(int w, int h) { return (u32(h) << 16) | (u32(w) & 0xFFFF); }
void Machine::vTextExtent() { ret(extent(textWidth(text(arg(0), false), fontSource(), font_), fontSource().lineHeight(font_))); }
void Machine::vTextExtentU() { ret(extent(textWidth(text(arg(0), true), fontSource(), font_), fontSource().lineHeight(font_))); }
void Machine::vCharExtent() { ret(extent(textWidth({arg(0) & 0xFFFF}, fontSource(), font_), fontSource().lineHeight(font_))); }

void Machine::vSetActiveFont() {
    u32 old = printFont_;
    printFont_ = arg(0);
    ret(old);
}

// Text in the game's own bitmap font: glyph data, character table, bits per
// pixel, width, height, palette offset.
void Machine::vPrint() {
    int x = s16(arg(1)), y = s16(arg(2));
    auto s = text(arg(3), false);
    ret(0);
    if (!printFont_) {
        screen_.text(x, y, s, fontSource(), font_, color(fore_));
        return;
    }
    u32 data = mem_.r32(printFont_), table = mem_.r32(printFont_ + 4);
    u32 bpp = mem_.r8(printFont_ + 8);
    int w = int(mem_.r8(printFont_ + 9)), h = int(mem_.r8(printFont_ + 10));
    u32 pal = mem_.r8(printFont_ + 11);
    if (bpp != 1 && bpp != 2 && bpp != 4 && bpp != 8) return;
    const u32 size = (u32(w * h) * bpp + 7) / 8, mask = (1u << bpp) - 1;
    const bool opaque = !(arg(0) & 1);
    for (u32 c : s) {
        u32 glyph = mem_.r8(table + c);
        const u8* bits = glyph == 0xFF ? nullptr : mem_.ptr(data + glyph * size, size);
        for (int i = 0; bits && i < w * h; i++) {
            u32 bit = u32(i) * bpp, v = (bits[bit >> 3] >> (bit & 7)) & mask;
            if (!v && !opaque) continue;
            Color col = bpp == 1 ? color(v ? fore_ : back_) : screen_.palette[(pal + v) & 255];
            screen_.put(x + i % w, y + i / w, col);
        }
        x += w;
    }
}

// --------------------------------------------------------- message boxes

void Machine::openDialog(bool wide) {
    auto utf8 = [&](u32 a) {
        std::string s;
        for (u32 c : text(a, wide)) appendUtf8(s, c);
        return s;
    };
    u32 flags = arg(0);
    dialog_ = Dialog();
    dialog_.active = true;
    dialog_.question = (flags & 6) != 0;
    dialog_.text = utf8(arg(1));
    if (flags & 0x80) dialog_.title = utf8(mem_.r32(cpu_.reg[Cpu::SP]));
    dialog_.under = screen_.pixels;
    drawDialog();
    frameDone_ = true;
    cpu_.stop();
}

void Machine::vMsgBox() { openDialog(false); }
void Machine::vMsgBoxU() { openDialog(true); }

void Machine::drawDialog() {
    const int cx0 = screen_.cx0, cy0 = screen_.cy0, cx1 = screen_.cx1, cy1 = screen_.cy1;
    screen_.resetClip();
    FontSource& fs = fontSource();
    FontRequest font, bold;
    bold.bold = true;
    const int line = fs.lineHeight(font), pad = 4, w = screen_.width - 8;

    std::vector<std::vector<u32>> lines(1);
    std::vector<u32> word;
    auto flushWord = [&] {
        auto joined = lines.back();
        joined.insert(joined.end(), word.begin(), word.end());
        if (!lines.back().empty() && textWidth(joined, fs, font) > w - pad * 2) {
            if (!word.empty() && word[0] == ' ') word.erase(word.begin());
            lines.push_back(word);
        } else {
            lines.back() = joined;
        }
        word.clear();
    };
    for (u32 c : decodeUtf8(dialog_.text)) {
        if (c == ' ' || c == '\n') flushWord();
        if (c == '\n') lines.emplace_back();
        else if (c != '\r') word.push_back(c);
    }
    flushWord();

    const int titleH = dialog_.title.empty() ? 0 : line + 4;
    const int h = std::min(screen_.height - 8, titleH + int(lines.size()) * line + line + pad * 3);
    const int x = 4, y = (screen_.height - h) / 2;
    screen_.fillRect(x, y, x + w - 1, y + h - 1, rgb(20, 40, 90));
    screen_.fillRect(x + 1, y + 1, x + w - 2, y + h - 2, rgb(240, 243, 250));
    if (titleH) {
        screen_.fillRect(x + 1, y + 1, x + w - 2, y + titleH - 1, rgb(40, 80, 170));
        screen_.text(x + pad, y + 2, decodeUtf8(dialog_.title), fs, bold, rgb(255, 255, 255));
    }
    screen_.setClip(x, y, x + w - 1, y + h - line - pad * 2);
    for (size_t i = 0; i < lines.size(); i++)
        screen_.text(x + pad, y + titleH + pad + int(i) * line, lines[i], fs, font, rgb(20, 20, 30));
    screen_.resetClip();
    auto label = [&](const char* s, bool right) {
        auto t = decodeUtf8(s);
        int tw = textWidth(t, fs, bold);
        screen_.text(right ? x + w - pad - tw : x + pad, y + h - line - pad, t, fs, bold, rgb(40, 80, 170));
    };
    label(dialog_.question ? "Yes" : "OK", false);
    if (dialog_.question) label("No", true);
    shown_ = screen_.pixels;
    screen_.cx0 = cx0;
    screen_.cy0 = cy0;
    screen_.cx1 = cx1;
    screen_.cy1 = cy1;
}

void Machine::runDialog() {
    // Fire or the left soft key accepts; the right soft key declines. The key
    // that was down when the box opened has to be let go first.
    bool yes = (input_.buttons & BtnFire) != 0, no = (input_.buttons & (BtnSelect | BtnFire2)) != 0;
    if (!yes && !no) {
        dialog_.armed = true;
        return;
    }
    if (!dialog_.armed) return;
    screen_.pixels = dialog_.under;
    shown_ = screen_.pixels;
    dialog_ = Dialog();
    ret(yes ? 1 : 0);
}

const std::vector<Machine::Api>& Machine::graphicsApi() {
#define API(n) {#n, &Machine::n}
    static const std::vector<Api> list = {
        API(vClearScreen), API(vFlipScreen), API(vSetForeColor), API(vSetBackColor), API(vSetPaletteEntry),
        API(vGetPaletteEntry), API(vSetPalette), API(vFindRGBIndex), API(vSetTransferMode), API(vSetClipWindow),
        API(vFillRect), API(vDrawLine), API(vPlot), API(vGetPixel), API(vDrawFlatPolygon), API(vCopyRect),
        API(vUpdateMap), API(vUpdateSprite), API(vUpdateSpriteMap), API(vSpriteInit), API(vSpriteDispose),
        API(vSpriteClear), API(vSpriteSet), API(vDrawObject), API(vDrawTile), API(vSpriteCollision),
        API(vSpriteBoxCollision), API(vMapInit), {"vMapHeaderUpdate", &Machine::vMapInit}, API(vMapDispose),
        API(vMapSetXY), API(vMapGetTile), API(vMapSetTile), API(vMapGetAttribute), API(vMapSetAttribute),
        API(vSelectFont), API(vTextOut), API(vTextOutU), API(vTextExtent), API(vTextExtentU), API(vCharExtent),
        API(vSetActiveFont), API(vPrint), API(vFrameTickCount), API(vMsgBox), API(vMsgBoxU),
        {"vSetDisplayWindow", &Machine::returnZero}, {"vWaitVBL", &Machine::returnZero},
    };
#undef API
    return list;
}

} // namespace mpx
