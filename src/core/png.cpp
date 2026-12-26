#include "png.h"

#include <algorithm>

namespace mpx {

static u32 crc32(const u8* d, size_t n) {
    static u32 table[256];
    if (!table[1])
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
    u32 c = ~0u;
    while (n--) c = table[(c ^ *d++) & 255] ^ (c >> 8);
    return ~c;
}

static void be32(Bytes& b, u32 v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(u8(v >> s));
}

static void chunk(Bytes& out, const char* type, const Bytes& body) {
    be32(out, u32(body.size()));
    size_t at = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), body.begin(), body.end());
    be32(out, crc32(&out[at], out.size() - at));
}

Bytes encodePng(const Color* px, int width, int height, int scale) {
    const int w = width * scale, h = height * scale;
    Bytes raw;
    raw.reserve(size_t(w * 3 + 1) * h);
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        for (int x = 0; x < w; x++) {
            Color c = px[size_t(y / scale) * width + x / scale];
            raw.push_back(u8(c >> 16));
            raw.push_back(u8(c >> 8));
            raw.push_back(u8(c));
        }
    }
    // Uncompressed deflate blocks: these images are tiny.
    Bytes z = {0x78, 0x01};
    for (size_t p = 0; p < raw.size();) {
        size_t n = std::min<size_t>(65535, raw.size() - p);
        z.push_back(p + n == raw.size());
        z.push_back(u8(n));
        z.push_back(u8(n >> 8));
        z.push_back(u8(~n));
        z.push_back(u8(~n >> 8));
        z.insert(z.end(), raw.begin() + ptrdiff_t(p), raw.begin() + ptrdiff_t(p + n));
        p += n;
    }
    u32 a = 1, b = 0;
    for (u8 v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    be32(z, b << 16 | a);

    Bytes out = {0x89, 'P', 'N', 'G', 13, 10, 26, 10}, head;
    be32(head, u32(w));
    be32(head, u32(h));
    head.insert(head.end(), {8, 2, 0, 0, 0});
    chunk(out, "IHDR", head);
    chunk(out, "IDAT", z);
    chunk(out, "IEND", {});
    return out;
}

} // namespace mpx
