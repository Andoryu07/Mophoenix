// Readers for the installers that games came in: .sis files for Symbian
// phones and .cab files for Pocket PCs. Nothing in them is run.
#pragma once
#include "util.h"

namespace mpx {

struct InstalledFile {
    std::string name; // UTF-8, as on the device, folders included
    Bytes data;
};

bool isSis(const Bytes& file);
bool isCab(const Bytes& file);
// Both throw Error when the installer cannot be read.
std::vector<InstalledFile> sisFiles(const Bytes& file);
std::vector<InstalledFile> cabFiles(const Bytes& file);

} // namespace mpx
