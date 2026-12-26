#include "vmgp.h"

#include <algorithm>

#include "compress.h"
#include "packed.h"

namespace mpx {

static constexpr u32 kHeaderSize = 40;

bool isVmgp(const Bytes& f) { return f.size() >= kHeaderSize && std::memcmp(f.data(), "VMGP", 4) == 0; }

static bool looksEncrypted(const Bytes& code) {
    // Opcodes end at 0x66, so most words of real code start with a small byte.
    // In ciphertext only about 40% do.
    size_t words = std::min<size_t>(code.size() / 4, 4096), small = 0;
    for (size_t i = 0; i < words; i++) small += code[i * 4] <= 0x66;
    return words >= 64 && small * 100 < words * 55;
}

Executable::Executable(Bytes file) {
    if (!isVmgp(file)) throw Error("This is not a mophun game (the VMGP signature is missing).");
    const u8* f = file.data();
    heapSize = rd32(f + 4);
    heapSize = heapSize > 0x3FFFFFF ? 0x10000000 : heapSize * 4;
    stackSize = u32(rd16(f + 10)) * 4;
    u64 codeSize = rd32(f + 12), dataSize = rd32(f + 16), resSize = rd32(f + 24);
    bssSize = rd32(f + 20);
    u32 packedEnd = rd32(f + 28);
    u64 poolCount = rd32(f + 32), stringSize = rd32(f + 36);

    u64 resOff = kHeaderSize + codeSize + dataSize;
    if (bssSize > 64u << 20) throw Error("The game file is damaged (impossible memory size).");
    const bool plain = plausibleTail(file, resOff);
    const bool packedFlag = ((rd16(f + 8) | rd16(f + 10)) & 0x8000) != 0;
    UnpackedGame unpacked;
    if ((packedEnd != 0 || (packedFlag && !plain)) && unpackGame(file, unpacked)) {
        code = std::move(unpacked.code);
        data = std::move(unpacked.data);
        resOff = unpacked.resources;
        info.encrypted = unpacked.decrypted;
    } else {
        if (packedEnd != 0 && !plain)
            throw Error("This packed game could not be unpacked. It may be damaged, or encrypted with a key that is not known.");
        if (resOff + resSize + poolCount * 8 + stringSize > file.size()) throw Error("The game file is damaged or incomplete.");
        code.assign(f + kHeaderSize, f + kHeaderSize + codeSize);
        data.assign(f + kHeaderSize + codeSize, f + resOff);
    }
    u64 poolOff = resOff + resSize;
    u64 strOff = poolOff + poolCount * 8;
    strings_.assign(f + strOff, f + strOff + stringSize);

    pool.reserve(size_t(poolCount));
    for (u64 i = 0; i < poolCount; i++) {
        u32 head = rd32(f + poolOff + i * 8);
        pool.push_back({PoolType(head & 15), u8((head >> 4) & 15), head >> 8, rd32(f + poolOff + i * 8 + 4)});
    }

    std::vector<u32> offsets;
    for (u64 p = resOff; p + 4 <= poolOff; p += 4) {
        u32 v = rd32(f + p);
        if (v == 0) break;
        if (v > resSize) throw Error("The game file is damaged (bad resource table).");
        offsets.push_back(v);
    }
    const Bytes* meta = nullptr;
    size_t metaIndex = 0;
    for (size_t i = 0; i < offsets.size(); i++) {
        u32 from = offsets[i], to = i + 1 < offsets.size() ? offsets[i + 1] : u32(resSize);
        if (to < from) to = from;
        resources.emplace_back(f + resOff + from, f + resOff + to);
        const Bytes& r = resources.back();
        if (r.size() > 8 && std::memcmp(r.data(), "META", 4) == 0) meta = &r, metaIndex = i;
    }
    if (meta) meta = &resources[metaIndex];

    if (looksEncrypted(code)) {
        info.encrypted = true;
        if (!meta || !decryptCode(code, *meta) || looksEncrypted(code))
            throw Error("This game is encrypted with a key that is not known. Only unencrypted games and Sony Ericsson releases can be opened.");
    }
    if (meta) readMeta(*meta);
    info.uses3D = imports("vInit3D");
    readArchive(file);
}

std::string Executable::symbol(u32 off) const {
    std::string s;
    while (off < strings_.size() && strings_[off]) s += char(strings_[off++]);
    return s;
}

bool Executable::imports(const char* name) const {
    for (const PoolItem& p : pool)
        if (p.type == PoolType::Import && symbol(p.meta) == name) return true;
    return false;
}

void Executable::readMeta(const Bytes& r) {
    // 266 bytes of signature data, then UTF-16 key/value pairs. Each is preceded
    // by its two lengths in bytes and followed by a pad byte.
    size_t p = 266;
    auto text = [&](size_t bytes) {
        std::string s;
        for (size_t i = 0; i + 1 < bytes; i += 2, p += 2) {
            u32 c = rd16(&r[p]);
            if (c) appendUtf8(s, c);
        }
        return s;
    };
    while (p + 4 <= r.size()) {
        size_t klen = rd16(&r[p]), vlen = rd16(&r[p + 2]);
        p += 4;
        if (klen == 0 || (klen & 1) || (vlen & 1) || p + klen + vlen > r.size()) break;
        std::string key = text(klen), value = text(vlen);
        info.meta[key] = value;
        p++;
    }
    auto get = [&](const char* k) {
        auto it = info.meta.find(k);
        return it == info.meta.end() ? std::string() : it->second;
    };
    info.title = get("Title");
    info.vendor = get("Vendor");
    info.version = get("Program version");
}

static std::string normalisePath(std::string n) {
    for (char& c : n) {
        if (c == '\\') c = '/';
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    }
    while (n.compare(0, 2, "./") == 0) n.erase(0, 2);
    while (!n.empty() && n[0] == '/') n.erase(0, 1);
    return n;
}

void Executable::readArchive(const Bytes& file) {
    static const u8 local[] = {'P', 'K', 3, 4}, endSig[] = {'P', 'K', 5, 6};
    auto first = std::search(file.begin(), file.end(), local, local + 4);
    if (first == file.end()) return;
    auto last = std::find_end(first, file.end(), endSig, endSig + 4);
    if (last == file.end() || file.end() - last < 22) return;
    Bytes zip(first, last + 22);
    try {
        for (const ZipEntry& e : zipList(zip))
            if (!e.name.empty() && e.name.back() != '/') files_[normalisePath(e.name)] = zipExtract(zip, e);
    } catch (const Error&) {
        files_.clear();
    }
    if (!files_.empty()) archive_ = std::move(zip);
}

const Bytes* Executable::archiveFile(const std::string& name) const {
    auto it = files_.find(normalisePath(name));
    return it == files_.end() ? nullptr : &it->second;
}

// --------------------------------------------------------------- decryption

// The code section is enciphered word by word with a small XTEA variant: 7
// rounds over 16-bit halves.
u32 decryptWord(u32 w, const u32 key[4]) {
    constexpr u16 delta = 0x79B9;
    u16 lo = u16(w), hi = u16(w >> 16), sum = u16((delta * 7) & 0xFFFF);
    auto mix = [](u16 v) { return u16((u16(v << 4) ^ (v >> 5)) + v); };
    for (int i = 0; i < 7; i++) {
        hi = u16(hi - (mix(lo) ^ u16(sum + key[(sum >> 11) & 3])));
        sum = u16(sum - delta);
        lo = u16(lo - (mix(hi) ^ u16(sum + key[sum & 3])));
    }
    return lo | (u32(hi) << 16);
}

namespace {
// 1024-bit unsigned arithmetic, little-endian 32-bit limbs. Only x^3 mod n is needed.
constexpr int kLimbs = 32;
using Big = u32[kLimbs];

bool lessThan(const u32* a, const u32* b) {
    for (int i = kLimbs - 1; i >= 0; i--)
        if (a[i] != b[i]) return a[i] < b[i];
    return false;
}

void mulMod(Big out, const Big a, const Big b, const Big n) {
    Big r = {};
    for (int bit = kLimbs * 32 - 1; bit >= 0; bit--) {
        u32 carry = 0;
        for (int i = 0; i < kLimbs; i++) {
            u32 top = r[i] >> 31;
            r[i] = (r[i] << 1) | carry;
            carry = top;
        }
        auto reduce = [&] {
            u64 borrow = 0;
            for (int i = 0; i < kLimbs; i++) {
                u64 d = u64(r[i]) - n[i] - borrow;
                r[i] = u32(d);
                borrow = (d >> 32) & 1;
            }
        };
        if (carry || !lessThan(r, n)) reduce();
        if ((b[bit / 32] >> (bit % 32)) & 1) {
            u64 c = 0;
            for (int i = 0; i < kLimbs; i++) {
                c += u64(r[i]) + a[i];
                r[i] = u32(c);
                c >>= 32;
            }
            if (c || !lessThan(r, n)) reduce();
        }
    }
    std::memcpy(out, r, sizeof(Big));
}

// Public moduli of the Sony Ericsson content keys (little-endian bytes).
const char* const kModuli[] = {
    "fb95fc7cc45419fe736e0aa92600d24305be58faafc6bedde6019dc0f243debf"
    "7fc57af0054666f0a216071e0c056ade365d432ecccd2bba19abb11af7923908"
    "3d72adcdef0673968e36e00c7262582a2c5b2e66e51f0c0fb98bfc774dd1e390"
    "72453a2fba7f1abc93c3008d3587e5b38d7b1977d2cc35c5d045d153a58208de",
    "03f7ea71135168233aec66348f0cc4fcea31da87e40dff171324a9e327fc8180"
    "1f356fdb2c93ff66adb1b482f33ea1aba4829d821be29ccdc0bcb161eb28c158"
    "75f281b881cfb6a52d48aebed5d58b365a60e928c2d69fd3a66960b2296dd511"
    "f6fdaadaf0134db56895fb218291c98b63ed136b1df48921269b5687ade024ef",
};
} // namespace

bool gameKey(const u8* meta, size_t size, u32 key[4]) {
    if (size < 9 + 128) return false;
    Big wrapped;
    for (int i = 0; i < kLimbs; i++) wrapped[i] = rd32(&meta[9 + i * 4]);
    for (const char* hex : kModuli) {
        u8 raw[128];
        for (int i = 0; i < 128; i++) {
            auto nib = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
            raw[i] = u8(nib(hex[i * 2]) << 4 | nib(hex[i * 2 + 1]));
        }
        Big n, sq, plain;
        for (int i = 0; i < kLimbs; i++) n[i] = rd32(raw + i * 4);
        if (!lessThan(wrapped, n)) continue;
        mulMod(sq, wrapped, wrapped, n);
        mulMod(plain, sq, wrapped, n);
        u8 out[128];
        for (int i = 0; i < kLimbs; i++) wr32(out + i * 4, plain[i]);
        bool padded = true;
        for (int i = 0x26; i < 128; i++)
            if (out[i] != 0 && out[i] != 1 && out[i] != 0xFF) padded = false;
        if (!padded) continue;
        for (int i = 0; i < 4; i++) key[i] = rd32(out + 0x14 + i * 4);
        return true;
    }
    return false;
}

bool decryptCode(Bytes& code, const Bytes& meta) {
    u32 key[4];
    if (!gameKey(meta.data(), meta.size(), key)) return false;
    for (size_t i = 0; i + 4 <= code.size(); i += 4) wr32(&code[i], decryptWord(rd32(&code[i]), key));
    return true;
}

} // namespace mpx
