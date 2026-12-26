// Small helpers shared by the emulator core.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace mpx {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s8 = int8_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;
using Bytes = std::vector<u8>;

struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline u16 rd16(const u8* p) { return u16(p[0] | (p[1] << 8)); }
inline u32 rd32(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24); }
inline void wr16(u8* p, u32 v) { p[0] = u8(v); p[1] = u8(v >> 8); }
inline void wr32(u8* p, u32 v) { p[0] = u8(v); p[1] = u8(v >> 8); p[2] = u8(v >> 16); p[3] = u8(v >> 24); }

template <class T> T clampv(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Paths are UTF-8 everywhere; these wrap the platform specific calls.
bool readFile(const std::string& path, Bytes& out);
bool writeFile(const std::string& path, const u8* data, size_t size);
bool fileExists(const std::string& path);
bool makeDirs(const std::string& path);
std::string safeFileName(const std::string& name);

void appendUtf8(std::string& s, u32 cp);
std::vector<u32> decodeUtf8(const std::string& s);

// Makes real flags of bytes that came from a file. A bool that holds anything
// but 0 or 1 must not even be looked at.
template <class... Flags> void checkFlags(Flags&... flags) {
    static_assert((std::is_same<Flags, bool>::value && ...), "for flags only");
    auto check = [](bool& flag) {
        u8 b;
        std::memcpy(&b, &flag, 1);
        flag = b != 0;
    };
    (check(flags), ...);
}

// A symmetric archive: the same io() calls both save and restore state.
class Archive {
public:
    explicit Archive(bool loading, Bytes data = {}) : loading_(loading), buf_(std::move(data)) {}
    bool loading() const { return loading_; }
    Bytes take() { return std::move(buf_); }

    void raw(void* p, size_t n) {
        if (loading_) {
            if (n > buf_.size() - pos_) throw Error("Save state is truncated");
            std::memcpy(p, buf_.data() + pos_, n);
            pos_ += n;
        } else {
            const u8* b = static_cast<const u8*>(p);
            buf_.insert(buf_.end(), b, b + n);
        }
    }
    template <class T> void io(T& v) {
        static_assert(std::is_trivially_copyable<T>::value, "plain data only");
        raw(&v, sizeof v);
        if constexpr (std::is_same<T, bool>::value) checkFlags(v);
    }
    template <class T> void vec(std::vector<T>& v) {
        static_assert(std::is_trivially_copyable<T>::value, "plain data only");
        u32 n = u32(v.size());
        io(n);
        if (loading_) {
            if (u64(n) * sizeof(T) > buf_.size() - pos_) throw Error("Save state is truncated");
            v.resize(n);
        }
        if (n) raw(v.data(), size_t(n) * sizeof(T));
    }
    void str(std::string& s) {
        std::vector<char> t(s.begin(), s.end());
        vec(t);
        s.assign(t.begin(), t.end());
    }

private:
    bool loading_;
    Bytes buf_;
    size_t pos_ = 0;
};

} // namespace mpx
