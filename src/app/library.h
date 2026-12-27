// The collection of games, kept in one folder together with saves, save
// states and preview pictures.
#pragma once
#include "gfx.h"
#include "util.h"

namespace mpx {

struct Game {
    std::string id;    // from the contents, so saves survive renaming
    std::string path;
    std::string file;  // name without folder
    std::string title;
    std::string version; // the file name without technical tags, to tell versions apart
    bool uses3D = false;
    int device = 0;    // suggested phone model
};

struct Picture {
    int width = 0, height = 0;
    std::vector<Color> pixels;
};

class Library {
public:
    explicit Library(std::string root);

    const std::vector<Game>& games() const { return games_; }
    const Game* find(const std::string& id) const;
    void refresh();

    // Adds a .mpn file, or every game inside a .zip archive or a .sis or .cab
    // installer. Returns the id of the first one. Throws Error when nothing could be added.
    std::string add(const std::string& path);
    std::string addFile(const std::string& name, const Bytes& data);
    void remove(const std::string& id); // keeps the saves

    const std::string& root() const { return root_; }
    std::string gamesDir() const { return root_ + "/games"; }
    std::string saveDir(const Game& g) const { return root_ + "/saves/" + g.id; }
    std::string stateFile(const Game& g) const { return root_ + "/states/" + g.id + ".state"; }
    std::string reportDir() const { return root_ + "/reports"; }
    std::string screenshotDir() const { return root_ + "/screenshots"; }

    void storePicture(const Game& g, const Picture& p) const;
    bool loadPicture(const Game& g, Picture& p) const;

private:
    std::string root_;
    std::vector<Game> games_;
};

} // namespace mpx
