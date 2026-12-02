#pragma once

#include <vector>

namespace BeatmapScanner {

// Mirrors beatleader-analyzer's Parser.Map.Difficulty.V3.Grid.Wall for the fields
// the wall classifier uses.
struct Wall {
    float seconds = 0.0f;
    float durationSeconds = 0.0f;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
};

struct WallClassification {
    int dodgeWalls = 0;
    int crouchWalls = 0;
    float dodgeDuration = 0.0f;
    float crouchDuration = 0.0f;
};

// Direct port of beatleader-analyzer/BeatmapScanner/Helper/WallClassifier.cs
// Determines how many walls force a crouch / a dodge.
WallClassification ClassifyWalls(std::vector<Wall> const& walls);

}  // namespace BeatmapScanner
