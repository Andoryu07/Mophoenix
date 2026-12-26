// Writes the demo game, or the 3D test scene, to a file: makedemo [--3d] OUT.mpn
#include <iostream>
#include <string>

#include "demo.h"

int main(int argc, char** argv) {
    const bool scene = argc == 3 && std::string(argv[1]) == "--3d";
    if (argc != 2 && !scene) return std::cerr << "Usage: makedemo [--3d] OUT.mpn\n", 2;
    const char* path = argv[argc - 1];
    mpx::Bytes game = scene ? mpx::buildScene3D() : mpx::buildDemo();
    if (!mpx::writeFile(path, game.data(), game.size())) return std::cerr << "Cannot write " << path << "\n", 1;
}
