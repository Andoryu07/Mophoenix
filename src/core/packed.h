// Unpacker for the packed games made for Symbian and Pocket PC.
#pragma once
#include "util.h"

namespace mpx {

struct UnpackedGame {
    Bytes code, data;
    size_t resources = 0; // where the resources start in the file
    bool decrypted = false;
};

// True when resources, pool and names can start at `at`.
bool plausibleTail(const Bytes& file, u64 at);

// Only the code and data are packed, the rest of the file is as usual. The
// notes about the format disagree on the details, so each known arrangement is
// tried, and one is accepted only if every size (and checksum) in it adds up.
bool unpackGame(const Bytes& file, UnpackedGame& out);

} // namespace mpx
