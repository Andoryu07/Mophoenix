// Writes the demo game to a file: makedemo OUT.mpn
#include <iostream>

#include "demo.h"

int main(int argc, char** argv) {
    if (argc != 2) return std::cerr << "Usage: makedemo OUT.mpn\n", 2;
    mpx::Bytes game = mpx::buildDemo();
    if (!mpx::writeFile(argv[1], game.data(), game.size())) return std::cerr << "Cannot write " << argv[1] << "\n", 1;
}
