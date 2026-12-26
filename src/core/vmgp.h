// Loader for VMGP executables (.mpn files).
#pragma once
#include <map>

#include "util.h"

namespace mpx {

enum class PoolType : u8 {
    End = 0,
    Local = 1,
    Import = 2,
    Global = 3,
    SectionReloc = 4,
    Swap16 = 5,
    Swap32 = 6,
    Const32 = 7,
    SymbolAdd = 8,
};

struct PoolItem {
    PoolType type;
    u8 section; // 1 = code, 2 = data, 4 = bss
    u32 meta;
    u32 value;
};

struct GameInfo {
    std::string title;
    std::string vendor;
    std::string version;
    std::map<std::string, std::string> meta;
    bool uses3D = false;
    bool encrypted = false;
};

class Executable {
public:
    // Throws Error with a user-readable reason if the file cannot be run.
    explicit Executable(Bytes file);

    u32 heapSize = 0, stackSize = 0;
    u32 bssSize = 0;
    Bytes code, data;
    std::vector<PoolItem> pool;
    std::vector<Bytes> resources;
    GameInfo info;

    std::string symbol(u32 offset) const;
    bool imports(const char* name) const;

    // Files of a ZIP archive embedded in the executable, by lower-case path.
    const Bytes* archiveFile(const std::string& name) const;
    const Bytes& archive() const { return archive_; }

private:
    void readMeta(const Bytes& res);
    void readArchive(const Bytes& file);
    Bytes strings_;
    Bytes archive_;
    std::map<std::string, Bytes> files_;
};

bool isVmgp(const Bytes& file);

// Commercial games ship with an encrypted code section. The game's own key is
// stored in its META resource, wrapped for the phone manufacturer.
bool decryptCode(Bytes& code, const Bytes& metaResource);
bool gameKey(const u8* metaResource, size_t size, u32 key[4]);
u32 decryptWord(u32 word, const u32 key[4]);

} // namespace mpx
