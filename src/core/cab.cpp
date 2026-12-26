#include <algorithm>

#include "compress.h"
#include "installer.h"

namespace mpx {

// Microsoft cabinets, as made for Windows CE: "folders" of packed data, each
// cut into blocks of up to 32 KB, and files that are pieces of a folder.

namespace {
constexpr size_t kBlock = 32768;
constexpr size_t kLargestTotal = 256u << 20;

[[noreturn]] void damaged() { throw Error("The .cab installer is damaged or incomplete."); }

// ---------------------------------------------------------------------- LZX

// 16-bit little-endian words, read from their top bit.
class WordBits {
public:
    explicit WordBits(const Bytes& d) : d_(d) {}
    u32 peek16() {
        while (count_ < 16) {
            const u32 lo = pos_ < d_.size() ? d_[pos_] : 0, hi = pos_ + 1 < d_.size() ? d_[pos_ + 1] : 0;
            if (pos_ > d_.size() + 8) damaged();
            acc_ = acc_ << 16 | hi << 8 | lo;
            pos_ += 2;
            count_ += 16;
        }
        return u32(acc_ >> (count_ - 16)) & 0xFFFF;
    }
    void skip(int n) { count_ -= n; }
    u32 get(int n) {
        if (n > 16) {
            const u32 high = get(n - 16);
            return high << 16 | get(16);
        }
        if (n == 0) return 0;
        const u32 v = peek16() >> (16 - n);
        skip(n);
        return v;
    }
    void toWord() { count_ -= count_ % 16; }
    // Plain bytes after the current word.
    void startBytes() {
        if (count_ % 16 == 0) get(16); // there is always padding
        toWord();
        pos_ -= size_t(count_ / 8);
        count_ = 0;
    }
    u8 byte() {
        if (pos_ >= d_.size()) damaged();
        return d_[pos_++];
    }

private:
    const Bytes& d_;
    size_t pos_ = 0;
    u64 acc_ = 0;
    int count_ = 0;
};

class PrefixCode {
public:
    void build(const u8* lengths, int n) {
        std::fill(count_, count_ + 17, 0);
        for (int i = 0; i < n; i++) count_[lengths[i]]++;
        count_[0] = 0;
        int at[18] = {}, space = 1;
        for (int i = 1; i <= 16; i++) {
            at[i + 1] = at[i] + count_[i];
            space = space * 2 - count_[i];
            if (space < 0) damaged();
        }
        symbols_.assign(size_t(at[17]), 0);
        for (int i = 0; i < n; i++)
            if (lengths[i]) symbols_[size_t(at[lengths[i]]++)] = u16(i);
    }
    int read(WordBits& in) const {
        const u32 bits = in.peek16();
        int first = 0, index = 0;
        for (int length = 1; length <= 16; length++) {
            const int code = int(bits >> (16 - length));
            if (code - first < count_[length]) {
                in.skip(length);
                return symbols_[size_t(index + code - first)];
            }
            index += count_[length];
            first = (first + count_[length]) * 2;
        }
        damaged();
    }

private:
    int count_[17] = {};
    std::vector<u16> symbols_;
};

class Lzx {
public:
    explicit Lzx(int windowBits) {
        static const int slots[] = {30, 32, 34, 36, 38, 42, 50};
        if (windowBits < 15 || windowBits > 21) damaged();
        slots_ = slots[windowBits - 15];
        window_ = size_t(1) << windowBits;
        for (int i = 0, bits = 0; i < 51; i += 2) {
            extra_[i] = extra_[i + 1] = u8(bits);
            if (i != 0 && bits < 17) bits++;
        }
        for (int i = 0, base = 0; i < 51; i++) base_[i] = u32(base), base += 1 << extra_[i];
    }

    Bytes unpack(const Bytes& packed, size_t size) {
        WordBits in(packed);
        Bytes out;
        out.reserve(size);
        if (in.get(1)) translated_ = in.get(32); // x86 code was altered
        u32 r[3] = {1, 1, 1};
        size_t left = 0, frame = std::min(size, kBlock);
        int type = 0;
        bool odd = false;
        while (out.size() < size) {
            if (left == 0) {
                if (type == 3 && odd) in.byte();
                type = int(in.get(3));
                left = in.get(24);
                if (left == 0) damaged();
                odd = left & 1;
                startBlock(in, type, r);
            }
            const size_t before = out.size(), run = std::min(left, frame - before);
            if (type == 3)
                for (size_t i = 0; i < run; i++) out.push_back(in.byte());
            else
                while (out.size() < before + run) token(in, type == 2, r, out);
            const size_t made = out.size() - before;
            if (made > left || out.size() > size) damaged();
            left -= made;
            while (out.size() >= frame && frame < size) {
                if (type != 3) in.toWord();
                frame = std::min(size, frame + kBlock);
            }
        }
        if (translated_) undoTranslation(out);
        return out;
    }

private:
    void startBlock(WordBits& in, int type, u32 r[3]) {
        if (type == 3) {
            in.startBytes();
            for (int i = 0; i < 3; i++) {
                r[i] = 0;
                for (int k = 0; k < 4; k++) r[i] |= u32(in.byte()) << (k * 8);
            }
            return;
        }
        if (type != 1 && type != 2) damaged();
        if (type == 2) {
            u8 lengths[8];
            for (u8& l : lengths) l = u8(in.get(3));
            aligned_.build(lengths, 8);
        }
        readLengths(in, mainLengths_, 0, 256);
        readLengths(in, mainLengths_, 256, 256 + slots_ * 8);
        main_.build(mainLengths_, 256 + slots_ * 8);
        readLengths(in, lengthLengths_, 0, 249);
        length_.build(lengthLengths_, 249);
    }

    // Lengths are stored as differences to those of the block before.
    static void readLengths(WordBits& in, u8* lengths, int from, int to) {
        u8 pre[20];
        for (u8& l : pre) l = u8(in.get(4));
        PrefixCode code;
        code.build(pre, 20);
        for (int i = from; i < to;) {
            int symbol = code.read(in), times = 1;
            u8 value = 0;
            if (symbol == 17) times = 4 + int(in.get(4));
            else if (symbol == 18) times = 20 + int(in.get(5));
            else {
                if (symbol == 19) {
                    times = 4 + int(in.get(1));
                    symbol = code.read(in);
                    if (symbol > 16) damaged();
                }
                value = u8((lengths[i] + 17 - symbol) % 17);
            }
            if (times > to - i) damaged();
            while (times--) lengths[i++] = value;
        }
    }

    void token(WordBits& in, bool aligned, u32 r[3], Bytes& out) const {
        int symbol = main_.read(in);
        if (symbol < 256) {
            out.push_back(u8(symbol));
            return;
        }
        symbol -= 256;
        int length = symbol & 7;
        if (length == 7) length += length_.read(in);
        length += 2;
        const int slot = symbol >> 3;
        u32 distance;
        if (slot < 3) {
            distance = r[slot];
            r[slot] = r[0];
        } else {
            const int extra = extra_[slot];
            distance = base_[slot] - 2;
            if (aligned && extra >= 3) {
                distance += in.get(extra - 3) << 3;
                distance += u32(aligned_.read(in));
            } else {
                distance += in.get(extra);
            }
            r[2] = r[1];
            r[1] = r[0];
        }
        r[0] = distance;
        if (distance == 0 || distance > out.size() || distance > window_) damaged();
        while (length--) out.push_back(out[out.size() - distance]);
    }

    // The packer replaces the targets of x86 calls by absolute ones.
    void undoTranslation(Bytes& out) const {
        for (size_t start = 0; start < out.size() && start / kBlock < 32768; start += kBlock) {
            const size_t size = std::min(kBlock, out.size() - start);
            if (size <= 10) break;
            for (size_t i = 0; i < size - 10; i++) {
                u8* p = &out[start + i];
                if (*p != 0xE8) continue;
                const s32 here = s32(start + i), target = s32(rd32(p + 1)), end = s32(translated_);
                if (target >= -here && target < end) wr32(p + 1, u32(target >= 0 ? target - here : target + end));
                i += 4;
            }
        }
    }

    int slots_ = 0;
    size_t window_ = 0;
    u8 extra_[52] = {};
    u32 base_[52] = {};
    u8 mainLengths_[256 + 50 * 8] = {}, lengthLengths_[249] = {};
    PrefixCode main_, length_, aligned_;
    u32 translated_ = 0;
};

// ------------------------------------------------------------------ cabinet

struct Folder {
    u32 at = 0, blocks = 0, method = 0;
};

u32 blockSum(const u8* p, size_t n, u32 sum) {
    for (; n >= 4; p += 4, n -= 4) sum ^= rd32(p);
    u32 rest = 0;
    for (size_t i = 0; i < n; i++) rest = rest << 8 | p[i];
    return sum ^ rest;
}

Bytes unpackFolder(const Bytes& f, const Folder& folder, size_t reserved, size_t& budget) {
    const u32 method = folder.method & 15;
    if (method == 2) throw Error("The .cab installer uses a kind of compression that is not supported (Quantum).");
    if (method > 3) damaged();
    Bytes out, packed;
    size_t at = folder.at, size = 0;
    for (u32 i = 0; i < folder.blocks; i++) {
        if (at > f.size() || f.size() - at < 8 + reserved) damaged();
        const u32 sum = rd32(&f[at]), in = rd16(&f[at + 4]), unpacked = rd16(&f[at + 6]);
        const size_t body = at + 8 + reserved;
        if (in > f.size() - body || unpacked > kBlock) damaged();
        if (unpacked == 0) throw Error("The .cab installer is split into several files, which is not supported.");
        if (sum && blockSum(&f[at + 4], 4 + reserved, blockSum(f.data() + body, in, 0)) != sum) damaged();
        if (unpacked > budget) throw Error("The .cab installer is too large.");
        budget -= unpacked;
        size += unpacked;
        const u8* data = f.data() + body;
        if (method == 0) {
            if (in != unpacked) damaged();
            out.insert(out.end(), data, data + in);
        } else if (method == 1) {
            if (in < 2 || data[0] != 'C' || data[1] != 'K') damaged();
            inflateAppend(out, data + 2, in - 2, size);
            if (out.size() != size) damaged();
        } else {
            packed.insert(packed.end(), data, data + in);
        }
        at = body + in;
    }
    if (method == 3 && size) out = Lzx(int(folder.method >> 8 & 31)).unpack(packed, size);
    return out;
}

// Windows CE installers call their files "GAME~1.001". The real names are in
// the file that ends in .000, by the number at the end.
void useRealNames(std::vector<InstalledFile>& files) {
    auto number = [](const std::string& name) {
        const size_t n = name.size();
        if (n < 4 || name[n - 4] != '.') return -1;
        int v = 0;
        for (size_t i = n - 3; i < n; i++) {
            if (name[i] < '0' || name[i] > '9') return -1;
            v = v * 10 + (name[i] - '0');
        }
        return v;
    };
    for (const InstalledFile& list : files) {
        const Bytes& d = list.data;
        if (number(list.name) != 0 || d.size() < 100 || std::memcmp(d.data(), "MSCE", 4) != 0) continue;
        std::vector<std::pair<int, std::string>> names;
        size_t at = rd32(&d[68]);
        for (int i = rd16(&d[52]); i > 0 && at <= d.size() && d.size() - at >= 12; i--) {
            const size_t length = rd16(&d[at + 10]);
            if (length > d.size() - at - 12) break;
            std::string name;
            for (size_t k = 0; k < length && d[at + 12 + k]; k++) appendUtf8(name, d[at + 12 + k]);
            if (!name.empty()) names.emplace_back(rd16(&d[at]), name);
            at += 12 + length;
        }
        for (InstalledFile& file : files)
            for (auto& n : names)
                if (number(file.name) == n.first) {
                    file.name = n.second;
                    break;
                }
        return;
    }
}
} // namespace

bool isCab(const Bytes& f) { return f.size() >= 36 && std::memcmp(f.data(), "MSCF\0\0\0\0", 8) == 0; }

std::vector<InstalledFile> cabFiles(const Bytes& f) {
    if (!isCab(f)) throw Error("This is not a .cab installer.");
    const u32 folderCount = rd16(&f[26]), fileCount = rd16(&f[28]), flags = rd16(&f[30]);
    size_t at = 36, folderExtra = 0, blockExtra = 0;
    auto need = [&](size_t n) {
        if (at > f.size() || n > f.size() - at) damaged();
    };
    auto text = [&] {
        std::string s;
        for (;; at++) {
            need(1);
            if (!f[at]) break;
            s += char(f[at]);
        }
        at++;
        return s;
    };
    if (flags & 4) {
        need(4);
        folderExtra = f[at + 2];
        blockExtra = f[at + 3];
        at += 4 + size_t(rd16(&f[at]));
    }
    if (flags & 3) throw Error("The .cab installer is split into several files, which is not supported.");

    std::vector<Folder> folders;
    for (u32 i = 0; i < folderCount; i++) {
        need(8 + folderExtra);
        folders.push_back({rd32(&f[at]), rd16(&f[at + 4]), rd16(&f[at + 6])});
        at += 8 + folderExtra;
    }
    std::vector<Bytes> contents(folders.size());
    std::vector<bool> ready(folders.size());
    size_t budget = kLargestTotal, copied = kLargestTotal;
    std::vector<InstalledFile> files;
    at = rd32(&f[16]);
    for (u32 i = 0; i < fileCount; i++) {
        need(16);
        const size_t size = rd32(&f[at]), start = rd32(&f[at + 4]);
        const u32 folder = rd16(&f[at + 8]), attributes = rd16(&f[at + 14]);
        at += 16;
        InstalledFile file;
        const std::string name = text();
        if (attributes & 0x80) file.name = name; // UTF-8 already
        else
            for (char c : name) appendUtf8(file.name, u8(c));
        if (folder >= folders.size()) damaged();
        if (!ready[folder]) contents[folder] = unpackFolder(f, folders[folder], blockExtra, budget), ready[folder] = true;
        const Bytes& c = contents[folder];
        if (start > c.size() || size > c.size() - start) damaged();
        if (size > copied) throw Error("The .cab installer is too large.");
        copied -= size;
        file.data.assign(c.begin() + start, c.begin() + start + size);
        files.push_back(std::move(file));
    }
    useRealNames(files);
    return files;
}

} // namespace mpx
