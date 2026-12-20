#pragma once

#include <string>

namespace BeatmapScanner {

struct LocalMapStats {
    bool ok = false;
    std::string error;
    std::string version;
    int crouchWalls = -1;
    int dodgeWalls = -1;
    float crouchSeconds = 0.0f;
    int bombs = -1;
    int notes = -1;
    int chains = -1;
    int sliders = -1;
    int parityErrors = -1;
    int swings = -1;
    float sps = -1.0f;
};

// Reads the map folder (Info.dat + difficulty file) and classifies its walls.
// Supports the v2/v3 `_obstacles` format and the v4 `obstacles`/`obstaclesData` format.
LocalMapStats ParseLocalMap(std::string const& levelFolder,
                            std::string const& characteristic,
                            std::string const& difficultyName);

}  // namespace BeatmapScanner
