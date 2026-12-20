#pragma once

#include <optional>
#include <string>

namespace BeatmapScanner {

struct ScanResult {
    std::string key;
    std::string hash;
    bool isCustom = false;

    bool remoteOk = false;
    bool localOk = false;

    std::optional<float> passRating;
    std::optional<float> techRating;
    std::optional<float> blStars;
    std::optional<float> ssStars;
    std::optional<float> ebpm;
    std::optional<float> nps;
    std::optional<float> njs;
    std::optional<float> linearity;  // BeatLeader linearPercentage (0..1)
    std::optional<float> bsRating;   // BeatSaver stats.score (0..1)
    std::optional<float> sps;        // KivalEvan MapCheck Swings per Second (calculated)

    std::optional<int> crouchWalls;
    std::optional<int> dodgeWalls;
    std::optional<int> bombs;
    std::optional<int> notes;
    std::optional<int> chains;
    std::optional<int> sliders;
    std::optional<int> parityErrors;
    std::optional<int> swings;       // KivalEvan MapCheck total swings
    std::optional<int> duration;
    std::string mapVersion;
    std::string mapper;
};

namespace Scanner {

// Kicks off an asynchronous scan. Safe to call from the main thread.
void Request(std::string const& levelId,
             bool isCustom,
             std::string const& levelPath,
             std::string const& characteristic,
             std::string const& difficultyName);

}  // namespace Scanner
}  // namespace BeatmapScanner
