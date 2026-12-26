"""Draws the icons and the setup's pictures, pixel by pixel. Needs Pillow.

Run it in the project's folder after changing it. The large bird and the
letters come from src/app/art.cpp.
"""
import re
from PIL import Image, ImageDraw

INK, MID, SOFT, LCD = "#1e2a1b", "#55653f", "#a6b77e", "#c3d19b"
EDGE, RED, SHINE, SHADE = "#3d0d0b", "#cf3a24", "#ef6f4c", "#96231a"

BIRDS = {
    32: ["#...........#", "##...###...##", "###...#...###", ".####.#.####.", ".###########.", "..#########..", "....#####....",
         ".....###.....", "....#.#.#....", "...#..#..#..."],
    24: ["#...#...#", "##.###.##", ".###.###.", ".#######.", "...###...", "..#.#.#.."],
    16: ["#..#..#", "##.#.##", ".#####.", "..#.#.."],
}


def stamp(image, rows, x, y, colour, zoom=1):
    d = ImageDraw.Draw(image)
    for v, row in enumerate(rows):
        for u, c in enumerate(row):
            if c == "#":
                d.rectangle((x + u * zoom, y + v * zoom, x + u * zoom + zoom - 1, y + v * zoom + zoom - 1), colour)


def handset(size):
    im = Image.new("RGBA", (size, size))
    d = ImageDraw.Draw(im)
    # body, antenna, display, rows of keys: the first is the joystick
    body, antenna, display, keys, pitch, width = {
        32: ((6, 3, 25, 31), (20, 0, 23, 4), (8, 6, 23, 18), (21, 24, 27), 5, 4),
        24: ((3, 2, 19, 23), (15, 0, 17, 3), (5, 4, 17, 13), (15, 18, 21), 4, 3),
        16: ((3, 1, 13, 15), (10, 0, 12, 2), (4, 3, 12, 8), (10, 12), 3, 1),
    }[size]
    d.rectangle(antenna, EDGE)
    d.rectangle(body, EDGE)
    x0, y0, x1, y1 = body
    d.rectangle((x0 + 1, y0 + 1, x1 - 1, y1 - 1), RED)
    d.line((x0 + 1, y0 + 1, x1 - 2, y0 + 1), SHINE)
    d.line((x0 + 1, y0 + 1, x0 + 1, y1 - 2), SHINE)
    d.line((x1 - 1, y0 + 2, x1 - 1, y1 - 1), SHADE)
    d.line((x0 + 2, y1 - 1, x1 - 1, y1 - 1), SHADE)
    for x in (x0, x1):
        for y in (y0, y1):
            im.putpixel((x, y), (0, 0, 0, 0))
    if size == 32:
        for x, y in ((x0 + 1, y0 + 1), (x1 - 1, y0 + 1), (x0 + 1, y1 - 1), (x1 - 1, y1 - 1)):
            d.point((x, y), EDGE)
    d.rectangle(display, LCD, INK)
    bird = BIRDS[size]
    a, b, c, e = display
    stamp(im, bird, a + (c - a + 1 - len(bird[0])) // 2, b + (e - b + 1 - len(bird)) // 2, INK)
    left = (x0 + x1 + 1 - (2 * pitch + width)) // 2
    for row, y in enumerate(keys):
        for i in range(3):
            x = left + i * pitch
            tall = 1 if size == 32 else 0
            d.rectangle((x, y, x + width - 1, y + tall), LCD if row == 0 and i == 1 else EDGE)
    return im


def page(size):
    """The icon of a .mpn file."""
    im = Image.new("RGBA", (size, size))
    d = ImageDraw.Draw(im)
    x0, y0, x1, y1, fold, band = {32: (4, 1, 27, 31, 7, 9), 24: (3, 0, 20, 23, 5, 5), 16: (2, 0, 13, 15, 4, 3)}[size]
    d.polygon([(x0, y0), (x1 - fold, y0), (x1, y0 + fold), (x1, y1), (x0, y1)], LCD, INK)
    d.polygon([(x1 - fold, y0), (x1, y0 + fold), (x1 - fold, y0 + fold)], SOFT, INK)
    d.rectangle((x0, y1 - band, x1, y1), RED, INK)
    bird = BIRDS[size]
    top = y0 + fold + 1 if size > 16 else y0 + fold + 2
    stamp(im, bird, (x0 + x1 + 1 - len(bird[0])) // 2, top + max(0, (y1 - band - top - len(bird)) // 2), INK)
    if size == 32:
        x = 8
        for letter in "MPN":
            stamp(im, letters[letter], x, y1 - band + 2, "#ffffff")
            x += 6
    return im


source = open("src/app/art.cpp", encoding="utf-8").read()
letters = {n: r.split("/") for n, r in re.findall(r'\{"(\w)", "([#./]+)"\}', source.split("kBold[]")[0])}
bold = dict(letters, M=re.search(r'\{"M", "([#./]+)"\}', source.split("kBold[]")[1]).group(1).split("/"))
drawing = re.search(r'\{"phoenix",(.*?)\}', source, re.S).group(1)
PHOENIX = "".join(re.findall(r'"([#./]+)"', drawing)).split("/")


def save_ico(path, draw):
    base = {s: draw(s) for s in (16, 24, 32)}
    sizes = {16: base[16], 24: base[24], 32: base[32]}
    for s, small, k in ((48, 24, 2), (64, 32, 2), (96, 32, 3), (128, 32, 4), (256, 32, 8)):
        sizes[s] = base[small].resize((small * k, small * k), Image.NEAREST)
    sizes[256].save(path, sizes=[(s, s) for s in sizes], append_images=[i for s, i in sizes.items() if s != 256])
    return sizes


def word(image, text, x, y, colour):
    for c in text:
        rows = bold[c]
        stamp(image, rows, x, y, colour)
        stamp(image, rows, x + 1, y, colour)
        x += max(map(len, rows)) + 2
    return x


def wizard():
    """The tall picture on the setup's first and last page, at half size."""
    im = Image.new("RGB", (82, 157), LCD)
    for y in range(157):
        for x in range(82):
            if (x + y) & 1:
                im.putpixel((x, y), tuple(int(SOFT[i:i + 2], 16) for i in (1, 3, 5)))
    d = ImageDraw.Draw(im)
    d.rectangle((0, 0, 81, 11), INK)
    for i in range(5):
        d.rectangle((4 + i * 4, 8 - i, 6 + i * 4, 8), LCD if i < 4 else MID)
    d.rectangle((62, 3, 74, 8), None, LCD)
    d.rectangle((75, 5, 76, 6), LCD)
    for x in (64, 67, 70):
        d.rectangle((x, 5, x + 1, 6), LCD)
    d.rectangle((14, 47, 73, 106), MID)
    d.rectangle((11, 44, 70, 103), LCD, INK)
    stamp(im, PHOENIX, 14, 52, INK, 2)
    d.rectangle((0, 144, 81, 156), LCD)
    d.line((0, 143, 81, 143), INK)
    end = word(Image.new("RGB", (200, 20)), "Mophoenix", 0, 0, INK)
    word(im, "Mophoenix", (82 - end + 1) // 2, 121 - 3, INK)
    return im


program = save_ico("installer/mophoenix.ico", handset)
save_ico("installer/game.ico", page)
program[256].save("installer/mophoenix.png")
tall = wizard()
for k, name in ((2, ""), (4, "-large")):
    tall.resize((82 * k, 157 * k), Image.NEAREST).save(f"installer/wizard{name}.bmp")
for size, small, k, name in ((55, 24, 2, ""), (110, 32, 3, "-large")):
    im = Image.new("RGB", (size, size), "white")
    i = handset(small).resize((small * k, small * k), Image.NEAREST)
    im.paste(i, ((size - i.width) // 2, (size - i.height) // 2), i)
    im.save(f"installer/corner{name}.bmp")
