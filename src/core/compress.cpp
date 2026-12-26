#include "compress.h"

#include <algorithm>

namespace mpx {

// ---------------------------------------------------------------- mophun LZ

bool lzReadHeader(const u8* d, size_t size, LzHeader& hdr) {
    if (size < kLzHeaderSize || d[0] != 'L' || d[1] != 'Z') return false;
    hdr.maxLengthBits = d[2];
    hdr.offsetBits = d[3];
    hdr.unpackedSize = rd32(d + 4);
    hdr.packedSize = rd32(d + 8);
    hdr.checksum = rd16(d + 12);
    return hdr.maxLengthBits <= 24 && hdr.offsetBits <= 24;
}

namespace {
class MsbBits {
public:
    MsbBits(const u8* d, size_t n) : d_(d), bits_(u64(n) * 8) {}
    bool more() const { return pos_ < bits_; }
    u64 position() const { return pos_; }
    u32 get(int n) {
        u32 v = 0;
        while (n-- > 0) {
            u32 bit = pos_ < bits_ ? (d_[pos_ >> 3] >> (7 - (pos_ & 7))) & 1 : 0;
            v = (v << 1) | bit;
            pos_++;
        }
        return v;
    }

private:
    const u8* d_;
    u64 bits_, pos_ = 0;
};

enum class LzEnd { Complete, OutOfData, Corrupt };

LzEnd lzRun(const LzHeader& h, MsbBits& in, Bytes& out, bool& overrun, int& oddities) {
    const u32 longest = (1u << h.maxLengthBits) + 1;
    size_t ended = 0; // where the last repeat stopped, if it could have gone on
    u8 next = 0;
    auto check = [&](size_t at) { oddities += ended && at == ended && out[at] == next; };
    overrun = false;
    oddities = 0;
    while (out.size() < h.unpackedSize) {
        if (!in.more()) return LzEnd::OutOfData;
        if (!in.get(1)) {
            out.push_back(u8(in.get(8)));
            check(out.size() - 1);
            continue;
        }
        // Length: a unary bit count, then that many bits below an implied 1.
        int n = 0;
        while (n < h.maxLengthBits && in.get(1)) n++;
        u32 length = n ? ((1u << n) | in.get(n)) + 1 : 2;
        u32 distance = length == 2 ? in.get(8) + 2 : in.get(h.offsetBits) + length;
        if (distance > out.size()) return LzEnd::Corrupt;
        if (length > h.unpackedSize - out.size()) {
            length = u32(h.unpackedSize - out.size());
            overrun = true;
        }
        const size_t start = out.size();
        for (u32 i = 0; i < length; i++) out.push_back(out[out.size() - distance]);
        check(start);
        ended = length < longest && length < distance ? out.size() : 0;
        next = out[out.size() - distance];
        oddities += length > distance;
    }
    return LzEnd::Complete;
}
} // namespace

Bytes lzDecompress(const LzHeader& h, const u8* body, size_t size) {
    if (h.unpackedSize > 64u << 20) throw Error("LZ data is unreasonably large");
    Bytes out;
    out.reserve(h.unpackedSize);
    MsbBits in(body, size);
    bool overrun;
    int oddities;
    if (lzRun(h, in, out, overrun, oddities) == LzEnd::Corrupt) throw Error("LZ data is corrupt");
    return out;
}

bool lzDecode(const LzHeader& h, const u8* body, size_t size, Bytes& out, size_t& used, int* oddities) {
    out.clear();
    if (h.unpackedSize > 64u << 20) return false;
    MsbBits in(body, size);
    bool overrun;
    int odd;
    if (lzRun(h, in, out, overrun, odd) != LzEnd::Complete || overrun) return false;
    used = size_t((in.position() + 7) / 8);
    if (used > size) return false;
    if (oddities) {
        if (int rest = int(in.position() & 7)) odd += in.get(8 - rest) != 0;
        *oddities = odd;
    }
    return true;
}

u16 lzChecksum(const Bytes& data) {
    // CRC-16/X-25, stored with its bytes swapped.
    u32 crc = 0xFFFF;
    for (u8 b : data) {
        crc ^= b;
        for (int i = 0; i < 8; i++) crc = (crc >> 1) ^ (crc & 1 ? 0x8408 : 0);
    }
    crc ^= 0xFFFF;
    return u16(crc >> 8 | crc << 8);
}

// ------------------------------------------------------------------ DEFLATE

namespace {
class LsbBits {
public:
    LsbBits(const u8* d, size_t n) : d_(d), n_(n) {}
    u32 get(int n) {
        while (count_ < n) {
            if (pos_ >= n_) throw Error("Compressed data is truncated");
            acc_ |= u32(d_[pos_++]) << count_;
            count_ += 8;
        }
        u32 v = acc_ & ((1u << n) - 1);
        acc_ >>= n;
        count_ -= n;
        return v;
    }
    void align() { acc_ = 0; count_ = 0; }
    u8 byte() {
        if (pos_ >= n_) throw Error("Compressed data is truncated");
        return d_[pos_++];
    }

private:
    const u8* d_;
    size_t n_, pos_ = 0;
    u32 acc_ = 0;
    int count_ = 0;
};

struct Huffman {
    u16 count[16] = {};
    u16 symbol[288] = {};

    void build(const u8* lengths, int n) {
        std::memset(count, 0, sizeof count);
        for (int i = 0; i < n; i++) count[lengths[i]]++;
        count[0] = 0;
        u16 offs[16] = {};
        for (int i = 1; i < 16; i++) offs[i] = u16(offs[i - 1] + count[i - 1]);
        for (int i = 0; i < n; i++)
            if (lengths[i]) symbol[offs[lengths[i]]++] = u16(i);
    }
    int decode(LsbBits& in) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; len++) {
            code |= int(in.get(1));
            int c = count[len];
            if (code - c < first) return symbol[index + (code - first)];
            index += c;
            first = (first + c) << 1;
            code <<= 1;
        }
        throw Error("Compressed data is corrupt");
    }
};
} // namespace

Bytes inflateRaw(const u8* data, size_t size, size_t limit) {
    static const u16 lenBase[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const u8 lenExtra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const u16 distBase[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const u8 distExtra[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static const u8 order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

    LsbBits in(data, size);
    Bytes out;
    bool last = false;
    while (!last) {
        last = in.get(1) != 0;
        u32 type = in.get(2);
        if (type == 0) {
            in.align();
            u32 n = in.byte();
            n |= u32(in.byte()) << 8;
            in.byte();
            in.byte();
            if (out.size() + n > limit) throw Error("Compressed data is larger than declared");
            while (n--) out.push_back(in.byte());
            continue;
        }
        if (type == 3) throw Error("Compressed data is corrupt");
        Huffman lit, dist;
        u8 lengths[320] = {};
        if (type == 1) {
            int i = 0;
            while (i < 144) lengths[i++] = 8;
            while (i < 256) lengths[i++] = 9;
            while (i < 280) lengths[i++] = 7;
            while (i < 288) lengths[i++] = 8;
            lit.build(lengths, 288);
            std::fill(lengths, lengths + 30, u8(5));
            dist.build(lengths, 30);
        } else {
            int nlit = int(in.get(5)) + 257, ndist = int(in.get(5)) + 1, nlen = int(in.get(4)) + 4;
            if (nlit > 286 || ndist > 30) throw Error("Compressed data is corrupt");
            for (int i = 0; i < nlen; i++) lengths[order[i]] = u8(in.get(3));
            Huffman lens;
            lens.build(lengths, 19);
            int i = 0;
            u8 l2[320] = {};
            while (i < nlit + ndist) {
                int sym = lens.decode(in);
                if (sym < 16) {
                    l2[i++] = u8(sym);
                    continue;
                }
                u8 fill = 0;
                int rep;
                if (sym == 16) {
                    if (i == 0) throw Error("Compressed data is corrupt");
                    fill = l2[i - 1];
                    rep = 3 + int(in.get(2));
                } else {
                    rep = sym == 17 ? 3 + int(in.get(3)) : 11 + int(in.get(7));
                }
                if (i + rep > nlit + ndist) throw Error("Compressed data is corrupt");
                while (rep--) l2[i++] = fill;
            }
            lit.build(l2, nlit);
            dist.build(l2 + nlit, ndist);
        }
        for (;;) {
            int sym = lit.decode(in);
            if (sym == 256) break;
            if (sym < 256) {
                if (out.size() >= limit) throw Error("Compressed data is larger than declared");
                out.push_back(u8(sym));
                continue;
            }
            sym -= 257;
            if (sym >= 29) throw Error("Compressed data is corrupt");
            u32 length = lenBase[sym] + in.get(lenExtra[sym]);
            int ds = dist.decode(in);
            if (ds >= 30) throw Error("Compressed data is corrupt");
            u32 distance = distBase[ds] + in.get(distExtra[ds]);
            if (distance > out.size()) throw Error("Compressed data is corrupt");
            if (out.size() + length > limit) throw Error("Compressed data is larger than declared");
            while (length--) out.push_back(out[out.size() - distance]);
        }
    }
    return out;
}

// ---------------------------------------------------------------------- ZIP

std::vector<ZipEntry> zipList(const Bytes& z) {
    std::vector<ZipEntry> list;
    if (z.size() < 22) return list;
    size_t stop = z.size() > 22 + 65535 ? z.size() - 22 - 65535 : 0;
    size_t end = std::string::npos;
    for (size_t i = z.size() - 22 + 1; i-- > stop;)
        if (rd32(&z[i]) == 0x06054b50) {
            end = i;
            break;
        }
    if (end == std::string::npos) return list;
    u32 count = rd16(&z[end + 10]);
    size_t cdSize = rd32(&z[end + 12]), cdOffset = rd32(&z[end + 16]);
    if (cdSize > end) return list;
    // The archive may be embedded after other data; measure from its end.
    size_t cd = end - cdSize;
    if (cd < cdOffset) return list;
    size_t base = cd - cdOffset, p = cd;
    for (u32 i = 0; i < count && p + 46 <= end && rd32(&z[p]) == 0x02014b50; i++) {
        size_t nameLen = rd16(&z[p + 28]);
        if (p + 46 + nameLen > end) break;
        ZipEntry e;
        e.method = rd16(&z[p + 10]);
        e.packedSize = rd32(&z[p + 20]);
        e.unpackedSize = rd32(&z[p + 24]);
        e.offset = base + rd32(&z[p + 42]);
        e.name.assign(reinterpret_cast<const char*>(&z[p + 46]), nameLen);
        list.push_back(e);
        p += 46 + nameLen + rd16(&z[p + 30]) + rd16(&z[p + 32]);
    }
    return list;
}

Bytes zipExtract(const Bytes& z, const ZipEntry& e) {
    if (e.offset + 30 > z.size() || rd32(&z[e.offset]) != 0x04034b50) throw Error("ZIP archive is corrupt");
    size_t p = e.offset + 30 + rd16(&z[e.offset + 26]) + rd16(&z[e.offset + 28]);
    if (p > z.size() || e.packedSize > z.size() - p) throw Error("ZIP archive is truncated");
    if (e.unpackedSize > 64u << 20) throw Error("File in ZIP archive is too large");
    if (e.method == 0) return Bytes(z.begin() + p, z.begin() + p + e.packedSize);
    if (e.method == 8) return inflateRaw(z.data() + p, e.packedSize, e.unpackedSize);
    throw Error("ZIP archive uses an unsupported compression method");
}

} // namespace mpx
