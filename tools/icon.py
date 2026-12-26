"""Draws the program icon. Needs Pillow: python tools/icon.py"""
from PIL import Image, ImageDraw

N = 1024


def curve(points, steps=40):
    out = []
    for p0, p1, p2, p3 in points:
        for i in range(steps):
            t = i / steps
            u = 1 - t
            out.append(tuple(u**3 * a + 3 * u * u * t * b + 3 * u * t * t * c + t**3 * d for a, b, c, d in zip(p0, p1, p2, p3)))
    return out


def flame(cx, bottom, w, h):
    top = bottom - h
    p = lambda x, y: (cx + x * w, top + y * h)
    return curve([
        (p(0.05, 0), p(0.18, 0.22), p(0.5, 0.36), p(0.5, 0.68)),
        (p(0.5, 0.68), p(0.5, 0.9), p(0.27, 1), p(0, 1)),
        (p(0, 1), p(-0.27, 1), p(-0.5, 0.9), p(-0.5, 0.66)),
        (p(-0.5, 0.66), p(-0.5, 0.5), p(-0.4, 0.42), p(-0.33, 0.3)),
        (p(-0.33, 0.3), p(-0.3, 0.4), p(-0.24, 0.46), p(-0.16, 0.48)),
        (p(-0.16, 0.48), p(-0.18, 0.3), p(-0.1, 0.12), p(0.05, 0)),
    ])


img = Image.new("RGBA", (N, N))
d = ImageDraw.Draw(img)
d.rounded_rectangle((230, 30, 794, 994), 120, fill="#2b3350")
d.rounded_rectangle((262, 62, 762, 962), 92, fill="#3d4a75")
d.rounded_rectangle((302, 130, 722, 690), 36, fill="#10131f")
d.polygon(flame(512, 660, 330, 500), fill="#ff5a1f")
d.polygon(flame(516, 660, 220, 330), fill="#ffa21f")
d.polygon(flame(518, 660, 120, 190), fill="#ffe27a")
d.ellipse((442, 740, 582, 880), fill="#ff7a2a")
d.ellipse((482, 780, 542, 840), fill="#ffe27a")
for x in (322, 622):
    d.rounded_rectangle((x, 775, x + 80, 815), 20, fill="#8fa0d8")
    d.rounded_rectangle((x, 845, x + 80, 885), 20, fill="#8fa0d8")

sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
big = img.resize((256, 256), Image.LANCZOS)
big.save("installer/mophoenix.png")
big.save("installer/mophoenix.ico", sizes=[(s, s) for s in sizes], append_images=[img.resize((s, s), Image.LANCZOS) for s in sizes[:-1]])
