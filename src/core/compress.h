// Decompressors: mophun's own LZ format, and DEFLATE/ZIP for archives.
#pragma once
#include "util.h"

namespace mpx {

constexpr size_t kLzHeaderSize = 22;

struct LzHeader {
    u8 maxLengthBits = 0;
    u8 offsetBits = 0;
    u32 unpackedSize = 0;
    u32 packedSize = 0;
    u16 checksum = 0; // of the unpacked data
};

// Returns false when the data does not start with the "LZ" signature.
bool lzReadHeader(const u8* data, size_t size, LzHeader& hdr);
// Decodes the bits that follow the header.
Bytes lzDecompress(const LzHeader& hdr, const u8* body, size_t size);
// Strict variant: false unless the data is sound and gives exactly
// `hdr.unpackedSize` bytes. `used` is the number of bytes read, `oddities` how
// often the data is not what the original packer would have written: it always
// takes the longest repeat, never lets one overlap itself and ends with zeros.
bool lzDecode(const LzHeader& hdr, const u8* body, size_t size, Bytes& out, size_t& used, int* oddities = nullptr);
u16 lzChecksum(const Bytes& unpacked);

// Raw DEFLATE. Throws Error on corrupt input or when the output passes `limit`.
Bytes inflateRaw(const u8* data, size_t size, size_t limit);

struct ZipEntry {
    std::string name;
    u32 method = 0;
    u32 packedSize = 0;
    u32 unpackedSize = 0;
    size_t offset = 0; // of the local header
};

std::vector<ZipEntry> zipList(const Bytes& zip);
Bytes zipExtract(const Bytes& zip, const ZipEntry& entry);

} // namespace mpx
