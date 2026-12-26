// Makes installers for the tests.
#pragma once
#include <algorithm>

#include "util.h"

namespace mpx {

struct SisItem {
    int record = 0; // 0 file, 1 file with languages, 2 option, 3 if, 5 else, 6 end
    std::string target;
    std::vector<Bytes> versions;
    u32 type = 0;
};

struct SisOptions {
    bool release6 = true, unicode = true, compressed = true;
    std::vector<int> languages = {1};
};

inline void put16(Bytes& b, u32 v) { b.push_back(u8(v)), b.push_back(u8(v >> 8)); }
inline void put32(Bytes& b, u32 v) { put16(b, v), put16(b, v >> 16); }

// zlib data without real compression.
inline Bytes zlibStored(const Bytes& in) {
    Bytes b = {0x78, 0x01};
    u32 lo = 1, hi = 0;
    size_t at = 0;
    do {
        const size_t n = std::min<size_t>(in.size() - at, 65535);
        b.push_back(at + n == in.size());
        put16(b, u32(n)), put16(b, u32(n) ^ 0xFFFF);
        for (size_t i = 0; i < n; i++, at++) b.push_back(in[at]), lo = (lo + in[at]) % 65521, hi = (hi + lo) % 65521;
    } while (at < in.size());
    for (u32 v : {hi >> 8, hi, lo >> 8, lo}) b.push_back(u8(v));
    return b;
}

inline Bytes makeSis(const std::vector<SisItem>& items, const SisOptions& o = {}) {
    const u32 languages = u32(o.languages.size()), header = o.release6 ? 100 : 68;
    u32 recordSize = 0;
    for (auto& i : items) {
        const u32 n = u32(i.versions.size());
        if (i.record < 2) recordSize += 28 + n * 8 + (o.release6 ? n * 4 + 8 : 0);
        else recordSize += i.record == 2 ? 24 + languages * 8 : i.record == 3 ? 8 + 24 : 4;
    }
    const u32 contents = header + languages * 2 + recordSize;
    Bytes records, blob;
    auto store = [&](const Bytes& b) {
        const u32 at = contents + u32(blob.size());
        blob.insert(blob.end(), b.begin(), b.end());
        return at;
    };
    auto text = [&](const std::string& s) {
        Bytes b;
        for (char c : s) {
            b.push_back(u8(c));
            if (o.unicode) b.push_back(0);
        }
        return b;
    };
    for (auto& i : items) {
        put32(records, u32(i.record));
        if (i.record == 2) {
            put32(records, 1);
            for (u32 k = 0; k < languages; k++) put32(records, 4);
            for (u32 k = 0; k < languages; k++) put32(records, store(text("Hi")));
            records.resize(records.size() + 16, 0xFF);
        } else if (i.record == 3) {
            put32(records, 24);
            records.resize(records.size() + 24);
        } else if (i.record < 2) {
            const Bytes source = text("C:\\work\\file"), target = text(i.target);
            put32(records, i.type), put32(records, 0);
            put32(records, u32(source.size())), put32(records, store(source));
            put32(records, u32(target.size())), put32(records, store(target));
            std::vector<Bytes> packed;
            for (auto& v : i.versions) packed.push_back(o.release6 && o.compressed ? zlibStored(v) : v);
            for (auto& v : packed) put32(records, u32(v.size()));
            for (auto& v : packed) put32(records, store(v));
            if (o.release6) {
                for (auto& v : i.versions) put32(records, u32(v.size()));
                put32(records, 0), put32(records, 0);
            }
        }
    }
    Bytes b;
    for (u32 v : {0x10001234u, o.release6 ? 0x10003A12u : 0x1000006Du, 0x10000419u, 0u}) put32(b, v);
    for (u32 v : {0u, languages, u32(items.size()), 0u, 0u, 0u, 0x21u, 0u, 200u, 0u, (o.unicode ? 1u : 0u) | (o.compressed ? 0u : 8u), 0u, 1u, 0u, 0u, 0u}) put16(b, v);
    for (u32 v : {header, header + languages * 2, 0u, 0u, 0u}) put32(b, v);
    b.resize(header);
    for (int l : o.languages) put16(b, u32(l));
    b.insert(b.end(), records.begin(), records.end());
    b.insert(b.end(), blob.begin(), blob.end());
    return b;
}

inline u32 cabSum(const Bytes& b, u32 sum = 0) {
    size_t i = 0;
    for (; i + 4 <= b.size(); i += 4) sum ^= rd32(&b[i]);
    u32 rest = 0;
    for (; i < b.size(); i++) rest = rest << 8 | b[i];
    return sum ^ rest;
}

// An unpacked cabinet with all files in one folder.
inline Bytes makeCab(const std::vector<std::pair<std::string, Bytes>>& files) {
    Bytes list, all, blocks;
    for (auto& f : files) {
        put32(list, u32(f.second.size())), put32(list, u32(all.size()));
        put16(list, 0), put32(list, 0), put16(list, 0x20);
        list.insert(list.end(), f.first.begin(), f.first.end());
        list.push_back(0);
        all.insert(all.end(), f.second.begin(), f.second.end());
    }
    u32 count = 0;
    for (size_t at = 0; at < all.size(); at += 32768, count++) {
        const Bytes data(all.begin() + at, all.begin() + std::min(all.size(), at + 32768));
        Bytes sizes;
        put16(sizes, u32(data.size())), put16(sizes, u32(data.size()));
        put32(blocks, cabSum(sizes, cabSum(data)));
        blocks.insert(blocks.end(), sizes.begin(), sizes.end());
        blocks.insert(blocks.end(), data.begin(), data.end());
    }
    Bytes b = {'M', 'S', 'C', 'F'};
    const u32 firstFile = 36 + 8, firstBlock = firstFile + u32(list.size());
    for (u32 v : {0u, firstBlock + u32(blocks.size()), 0u, firstFile, 0u}) put32(b, v);
    b.push_back(3), b.push_back(1);
    for (u32 v : {1u, u32(files.size()), 0u, 77u, 0u}) put16(b, v);
    put32(b, firstBlock), put16(b, count), put16(b, 0);
    b.insert(b.end(), list.begin(), list.end());
    b.insert(b.end(), blocks.begin(), blocks.end());
    return b;
}

// The .000 file of a Windows CE installer: the real names of 001, 002...
inline Bytes makeCeList(const std::vector<std::string>& names) {
    Bytes b = {'M', 'S', 'C', 'E'};
    b.resize(100);
    wr32(&b[68], 100);
    wr16(&b[52], u32(names.size()));
    for (size_t i = 0; i < names.size(); i++) {
        put16(b, u32(i + 1)), put16(b, 1), put16(b, u32(i + 1)), put32(b, 0), put16(b, u32(names[i].size() + 1));
        b.insert(b.end(), names[i].begin(), names[i].end());
        b.push_back(0);
    }
    wr32(&b[8], u32(b.size()));
    return b;
}

} // namespace mpx
