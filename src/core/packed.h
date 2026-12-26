// Unpacker for the packed games made for Symbian and Pocket PC.
#pragma once
#include "util.h"

namespace mpx {

struct UnpackedGame {
    Bytes code, data, pool, names;
    size_t resources = 0; // where the resources, which are not packed, start
    bool decrypted = false;
};

bool isPacked(const Bytes& file);
// False when the file is damaged or enciphered with an unknown key.
bool unpackGame(const Bytes& file, UnpackedGame& out);

} // namespace mpx
