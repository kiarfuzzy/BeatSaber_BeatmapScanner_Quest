#include "MapParser.hpp"
#include "WallClassifier.hpp"
#include "vendor/json.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <vector>

namespace BeatmapScanner {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;

std::string ToLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

bool IEquals(std::string const& a, std::string const& b) { return ToLower(a) == ToLower(b); }

std::optional<json> ReadJson(fs::path const& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open()) return std::nullopt;

    try {
        json document;
        stream >> document;
        if (document.is_discarded()) return std::nullopt;
        return document;
    } catch (...) {
        return std::nullopt;
    }
}

template <typename T>
T Value(json const& object, char const* key, T fallback) {
    if (!object.is_object()) return fallback;
    auto iterator = object.find(key);
    if (iterator == object.end() || iterator->is_null()) return fallback;
    try {
        return iterator->get<T>();
    } catch (...) {
        return fallback;
    }
}

json const* Array(json const& object, char const* key) {
    if (!object.is_object()) return nullptr;
    auto iterator = object.find(key);
    if (iterator == object.end() || !iterator->is_array()) return nullptr;
    return std::addressof(*iterator);
}

// Converts beat -> seconds while respecting BPM change events.
class BpmMap {
   public:
    BpmMap() = default;

    explicit BpmMap(double baseBpm) : baseBpm(baseBpm > 1.0 ? baseBpm : 120.0) {}

    void AddChange(double beat, double bpm) {
        if (bpm > 1.0) changes.emplace_back(beat, bpm);
    }

    void Finalize() {
        std::stable_sort(changes.begin(), changes.end(),
                         [](auto const& a, auto const& b) { return a.first < b.first; });
    }

    double ToSeconds(double beat) const {
        double seconds = 0.0;
        double lastBeat = 0.0;
        double bpm = baseBpm;

        for (auto const& change : changes) {
            if (change.first <= 0.0) {
                bpm = change.second;
                continue;
            }
            if (change.first >= beat) break;
            seconds += (change.first - lastBeat) * 60.0 / bpm;
            lastBeat = change.first;
            bpm = change.second;
        }

        seconds += (beat - lastBeat) * 60.0 / bpm;
        return seconds;
    }

   private:
    double baseBpm = 120.0;
    std::vector<std::pair<double, double>> changes;
};

struct WallFile {
    json document;
    std::string version;
};

BpmMap BuildBpmMap(json const& document, bool v2, bool v4, double baseBpm,
                   std::vector<std::pair<double, double>> const& audioChanges) {
    BpmMap map(baseBpm);

    if (v2) {
        if (auto const* events = Array(document, "_events")) {
            for (auto const& event : *events) {
                if (Value<int>(event, "_type", 0) == 100) {
                    map.AddChange(Value<double>(event, "_time", 0.0), Value<double>(event, "_value", 0.0));
                }
            }
        }
    } else if (!v4) {
        // v3 bpm event: { "b": beat, "m": newBpm }
        if (auto const* events = Array(document, "bpmEvents")) {
            for (auto const& event : *events) {
                map.AddChange(Value<double>(event, "b", 0.0), Value<double>(event, "m", 0.0));
            }
        }
    }
    // v4 maps carry their tempo timeline in AudioData.dat instead.
    for (auto const& change : audioChanges) map.AddChange(change.first, change.second);

    map.Finalize();
    return map;
}

// Reads the v4 audio timing sidecar (AudioData.dat) into BPM events, falling
// back to the legacy BPMInfo.dat layout. This is what MapCheck uses to convert
// v4 beats to real seconds.
std::vector<std::pair<double, double>> ReadAudioBpmChanges(fs::path const& folder, json const& info, bool v4Info) {
    std::vector<std::pair<double, double>> changes;
    std::string audioFilename = v4Info ? "AudioData.dat" : "BPMInfo.dat";
    if (v4Info) {
        if (auto audio = info.find("audio"); audio != info.end() && audio->is_object()) {
            auto name = Value<std::string>(*audio, "audioDataFilename", "AudioData.dat");
            if (!name.empty()) audioFilename = name;
        }
    }

    auto document = ReadJson(folder / audioFilename);
    if (!document && audioFilename != "BPMInfo.dat") document = ReadJson(folder / "BPMInfo.dat");
    if (!document) return changes;

    auto addRegions = [&changes](json const* regions, double frequency, bool legacy) {
        if (regions == nullptr || !(frequency > 0.0)) return;
        for (auto const& region : *regions) {
            double startBeat = Value<double>(region, legacy ? "_startBeat" : "sb", 0.0);
            double endBeat = Value<double>(region, legacy ? "_endBeat" : "eb", 0.0);
            double startSample = Value<double>(region, legacy ? "_startSampleIndex" : "si", 0.0);
            double endSample = Value<double>(region, legacy ? "_endSampleIndex" : "ei", 0.0);
            double beatSpan = endBeat - startBeat;
            double sampleSpan = endSample - startSample;
            if (!(beatSpan > 0.0) || !(sampleSpan > 0.0)) continue;
            double bpm = beatSpan / (sampleSpan / frequency) * 60.0;
            if (std::isfinite(bpm) && bpm > 1.0) changes.emplace_back(startBeat, bpm);
        }
    };

    if (auto const* regions = Array(*document, "bpmData")) {
        addRegions(regions, Value<double>(*document, "songFrequency", 0.0), false);
    }
    if (auto const* regions = Array(*document, "_regions")) {
        addRegions(regions, Value<double>(*document, "_songFrequency", 0.0), true);
    }
    return changes;
}

struct NoteInfo {
    double beat = 0.0;
    double seconds = 0.0;
    int line = 0;
    int layer = 0;
    int color = 0;      // 0 = red, 1 = blue
    int direction = 8;  // 0-7 = arrow, 8 = dot
};

struct BombInfo {
    double beat = 0.0;
    double seconds = 0.0;
    int line = 0;
    int layer = 0;
};

struct SwingInfo {
    double headBeat = 0.0;
    double tailBeat = 0.0;
    double headSeconds = 0.0;
    double tailSeconds = 0.0;
    double headAngle = 90.0;  // degrees, 0 = right, 90 = up
    int headCut = 8;
    int tailCut = 8;
    bool slider = false;
};

struct PatternStats {
    int sliders = 0;
    int parityErrors = 0;
};

constexpr double kPi = 3.14159265358979323846;
// Cut directions as compass angles (0 = right, 90 = up), same mapping as the
// BeatLeader analyzer.
constexpr int kDirectionAngle[8] = {90, 270, 180, 0, 135, 45, 225, 315};
// Notes closer than this (in beats) can be swept through in one motion. This is
// roughly 1/16 at 4/4, the old v2 slider precision.
constexpr double kSliderMaxGapBeats = 0.26;

// ParityPredictor constants, copied from beatleader-analyzer.
constexpr double kComfortWeight = 1.5;
constexpr double kRotationWeight = 1.5;
constexpr double kRotationExponent = 3.0;
constexpr double kResetTime = 0.2;
constexpr double kResetExponent = 1.5;
constexpr double kResetConstant = 0.5;
constexpr double kBombResetFactor = 0.25;
constexpr double kBackhandCost = 0.5;
constexpr double kResetMapRate = 0.15;
constexpr double kMixedResetRate = 0.04;
constexpr double kMixedResetGapBeats = 1.0;
constexpr double kMixedResetRunShare = 0.5;

// Added to the reset cost between two single arrows. Each axis is an arrow
// index for a hand (see kRightArrowIndex / kLeftArrowIndex).
constexpr double kResetPairAdjustment[8][8] = {
    {0, 0.375, -2.625, 1.5, -1.3125, -0.9375, -0.375, 0},
    {0.5625, 0, 0, 0.75, 0.75, 0.75, 0.1875, 0.75},
    {1.5, 0, 0, 0, 0.375, 0.75, 0, 0.75},
    {1.5, -0.1875, 0, 0, 0, 0, -0.9375, -0.375},
    {0.375, 0.75, 1.125, 0, 0, 0, -2.625, 0.375},
    {2.25, -0.375, 0.75, 1.5, 0, -0.375, -3, 0.375},
    {1.5, 0, 0.75, 1.5, -1.5, -3, -3, -1.5},
    {0, -0.375, -1.3125, 1.125, -0.75, -0.375, 0, 0},
};

constexpr int kRightArrowIndex[8] = {2, 6, 4, 0, 3, 1, 5, 7};
constexpr int kLeftArrowIndex[8] = {2, 6, 0, 4, 1, 3, 7, 5};

double ModAngle(double value, double modulus) { return std::fmod(std::fmod(value, modulus) + modulus, modulus); }

// Signed angle difference (b - a), handled across the 0/360 wrap.
double AngleDifference(double a, double b) { return ModAngle(b - a + 180.0, 360.0) - 180.0; }

bool IsSameDirection(double before, double after, double degrees = 67.5) {
    before = ModAngle(before, 360.0);
    after = ModAngle(after, 360.0);
    double difference = std::fabs(before - after);
    return difference <= 180.0 ? difference < degrees : 360.0 - difference < degrees;
}

bool DirectionClose(int a, int b) {
    // Dot notes can be hit from any direction, so they always pair up.
    if (a == 8 || b == 8) return true;
    if (a < 0 || a > 7 || b < 0 || b > 7) return false;
    return IsSameDirection(kDirectionAngle[a], kDirectionAngle[b]);
}

double GeometryAngle(NoteInfo const& from, NoteInfo const& to) {
    double radians = std::atan2(static_cast<double>(to.layer - from.layer),
                                static_cast<double>(to.line - from.line));
    double degrees = radians * 180.0 / kPi;
    if (degrees < 0.0) degrees += 360.0;
    return degrees;
}

bool MatchesGeometry(int direction, double geometry) {
    if (direction < 0 || direction > 7) return false;
    return IsSameDirection(kDirectionAngle[direction], geometry);
}

// A slider is a run of same-coloured notes the saber can sweep through in one
// motion: close in time, with the path between them aligned to the cut
// direction. Ported from the BeatLeader analyzer's ValidateSliders, but using
// beat gaps instead of the NJS-scaled distance so no NJS lookup is needed.
bool IsSliderStep(NoteInfo const& previous, NoteInfo const& current) {
    bool sameCell = previous.line == current.line && previous.layer == current.layer;
    bool previousDot = previous.direction == 8;
    bool currentDot = current.direction == 8;

    if (sameCell) {
        // Stacked notes only slide when the cut direction is identical (or
        // both are dots).
        return previousDot ? currentDot : previous.direction == current.direction;
    }

    double geometry = GeometryAngle(previous, current);

    if (previousDot && currentDot) return true;
    if (previousDot) return MatchesGeometry(current.direction, geometry);
    if (currentDot) return MatchesGeometry(previous.direction, geometry);

    return DirectionClose(previous.direction, current.direction) &&
           (MatchesGeometry(previous.direction, geometry) || MatchesGeometry(current.direction, geometry));
}

bool BombBetween(double fromSeconds, double toSeconds, std::vector<BombInfo> const& bombs) {
    for (auto const& bomb : bombs) {
        if (bomb.seconds > fromSeconds && bomb.seconds <= toSeconds) return true;
    }
    return false;
}

// First-note dot direction from the BeatLeader analyzer's GetInitialPosition.
double InitialDotAngle(NoteInfo const& note, bool isRightHand) {
    int line = note.line;
    int layer = note.layer;
    if (line < 0 || line > 3 || layer < 0 || layer > 2) return 270.0;

    static constexpr double right[4][3] = {
        {225.0, 180.0, 135.0},
        {225.0, 225.0, 135.0},
        {270.0, 270.0, 90.0},
        {315.0, 315.0, 45.0},
    };
    static constexpr double left[4][3] = {
        {225.0, 225.0, 135.0},
        {270.0, 270.0, 90.0},
        {315.0, 315.0, 45.0},
        {315.0, 0.0, 45.0},
    };
    return isRightHand ? right[line][layer] : left[line][layer];
}

// For a group of 2+ notes the analyzer swings from the geometric head-to-tail
// angle, unless an arrow in the group points more than 90 degrees away from it.
double GroupAngle(std::vector<NoteInfo> const& notes, std::size_t head, std::size_t tail, double fallback) {
    if (head == tail) return fallback;

    auto const& first = notes[head];
    auto const& last = notes[tail];
    if (first.line == last.line && first.layer == last.layer) {
        for (std::size_t k = head; k <= tail; ++k) {
            if (notes[k].direction != 8) return kDirectionAngle[notes[k].direction];
        }
        return fallback;
    }

    double geometry = GeometryAngle(first, last);
    for (std::size_t k = head; k <= tail; ++k) {
        if (notes[k].direction == 8) continue;
        double arrow = kDirectionAngle[notes[k].direction];
        if (std::fabs(AngleDifference(geometry, arrow)) > 90.0) {
            geometry = ModAngle(geometry + 180.0, 360.0);
        }
        break;
    }
    return geometry;
}

struct ParityStyle {
    double extra = 0.0;
    double pairScale = 1.0;
    double resetTime = kResetTime;
    double resetExponent = kResetExponent;
    double resetConstant = kResetConstant;
    double backhandCost = kBackhandCost;
    double rotationWeight = kRotationWeight;
    double comfortWeight = kComfortWeight;
    double bombResetFactor = kBombResetFactor;
};

double NeutralAngle(bool forehand, bool isRightHand) {
    if (isRightHand) return forehand ? 247.5 : 67.5;
    return forehand ? 292.5 : 112.5;
}

double TransitionCost(SwingInfo const& current, SwingInfo const& previous, bool isRightHand, bool currentIsSingle,
                      ParityStyle const& style, bool noExtra, bool currentForehand, bool previousForehand) {
    double comfort = std::fabs(AngleDifference(NeutralAngle(currentForehand, isRightHand), current.headAngle)) / 180.0;
    double cost = style.comfortWeight * comfort * comfort;
    if (!currentForehand) cost += style.backhandCost;

    bool reset = previousForehand == currentForehand;
    double natural = reset ? previous.headAngle : ModAngle(previous.headAngle + 180.0, 360.0);
    double rotation = std::fabs(AngleDifference(natural, current.headAngle)) / 180.0;
    cost += style.rotationWeight * std::pow(rotation, kRotationExponent);

    if (reset) {
        double gap = std::max(0.02, current.headSeconds - previous.tailSeconds);
        double resetCost = std::pow(style.resetTime / gap, style.resetExponent) + style.resetConstant;

        int previousCut = previous.headCut;
        int currentCut = current.headCut;
        if (currentIsSingle && !previous.slider && previousCut >= 0 && previousCut < 8 && currentCut >= 0 &&
            currentCut < 8) {
            auto const& index = isRightHand ? kRightArrowIndex : kLeftArrowIndex;
            resetCost = std::max(0.0, resetCost +
                                          style.pairScale * kResetPairAdjustment[index[previousCut]][index[currentCut]]);
        }

        if (!noExtra) resetCost += style.extra;
        cost += resetCost;
    }

    return cost;
}

// Cheapest path through the two parities (0 = backhand, 1 = forehand). Keeping
// the parity from one swing to the next is a reset, which the analyzer reports
// as a parity error.
std::vector<bool> ComputeParity(std::vector<SwingInfo> const& swings, bool isRightHand, ParityStyle const& style,
                                std::vector<bool> const& noExtra) {
    std::size_t count = swings.size();
    if (count == 0) return {};

    constexpr double infinity = std::numeric_limits<double>::infinity();
    std::vector<std::array<double, 2>> cost(count);
    std::vector<std::array<bool, 2>> parent(count);

    if (IsSameDirection(swings[0].headAngle, 90.0)) {
        cost[0] = std::array<double, 2>{0.0, infinity};
    } else {
        cost[0] = std::array<double, 2>{infinity, 0.0};
    }

    for (std::size_t i = 1; i < count; ++i) {
        bool currentIsSingle = !swings[i].slider;
        for (int currentParity = 0; currentParity <= 1; ++currentParity) {
            double best = infinity;
            bool bestPrevious = false;

            for (int previousParity = 0; previousParity <= 1; ++previousParity) {
                if (!std::isfinite(cost[i - 1][previousParity])) continue;

                double total = cost[i - 1][previousParity] +
                               TransitionCost(swings[i], swings[i - 1], isRightHand, currentIsSingle, style,
                                              noExtra[i], currentParity == 1, previousParity == 1);
                if (total < best) {
                    best = total;
                    bestPrevious = previousParity == 1;
                }
            }

            cost[i][currentParity] = best;
            parent[i][currentParity] = bestPrevious;
        }
    }

    std::vector<bool> optimal(count);
    optimal[count - 1] = cost[count - 1][1] <= cost[count - 1][0];
    for (std::size_t i = count - 1; i > 0; --i) {
        optimal[i - 1] = parent[i][optimal[i] ? 1 : 0];
    }
    return optimal;
}

int CountParityErrors(std::vector<SwingInfo> const& swings, std::vector<BombInfo> const& bombs, bool isRightHand) {
    std::size_t count = swings.size();
    if (count <= 1) return 0;

    // A bomb between two swings lets the hand reset cheaply, so it is not an
    // error. Down -> down is treated the same way in flow maps.
    std::vector<bool> bombReset(count, false);
    for (std::size_t i = 1; i < count; ++i) {
        bombReset[i] = BombBetween(swings[i - 1].tailSeconds, swings[i].headSeconds, bombs);
    }
    std::vector<bool> flowFree = bombReset;
    for (std::size_t i = 1; i < count; ++i) {
        if (swings[i - 1].tailCut == 1 && swings[i].headCut == 1) flowFree[i] = true;
    }

    auto initial = ComputeParity(swings, isRightHand, ParityStyle{}, bombReset);

    std::vector<double> gaps;
    std::vector<std::size_t> resetSwings;
    for (std::size_t i = 1; i < count; ++i) {
        if (initial[i] == initial[i - 1] && !bombReset[i]) {
            gaps.push_back(swings[i].headBeat - swings[i - 1].tailBeat);
            resetSwings.push_back(i);
        }
    }

    double rate = static_cast<double>(gaps.size()) / static_cast<double>(count - 1);
    std::sort(gaps.begin(), gaps.end());

    int inRuns = 0;
    for (std::size_t k = 0; k < resetSwings.size(); ++k) {
        if ((k > 0 && resetSwings[k] - resetSwings[k - 1] <= 2) ||
            (k + 1 < resetSwings.size() && resetSwings[k + 1] - resetSwings[k] <= 2)) {
            ++inRuns;
        }
    }

    std::vector<bool> optimal;
    if (rate >= kResetMapRate) {
        ParityStyle resetStyle;
        resetStyle.extra = -0.5;
        optimal = ComputeParity(swings, isRightHand, resetStyle, bombReset);
    } else if (rate >= kMixedResetRate && !gaps.empty() && gaps[gaps.size() / 2] >= kMixedResetGapBeats &&
               inRuns < kMixedResetRunShare * static_cast<double>(gaps.size())) {
        optimal = ComputeParity(swings, isRightHand, ParityStyle{}, bombReset);
    } else {
        ParityStyle flowStyle;
        flowStyle.extra = 3.0;
        optimal = ComputeParity(swings, isRightHand, flowStyle, flowFree);
    }

    int errors = 0;
    for (std::size_t i = 1; i < count; ++i) {
        if (optimal[i] == optimal[i - 1]) ++errors;
    }
    return errors;
}

PatternStats DetectPatterns(std::vector<NoteInfo> const& notes,
                            std::vector<BombInfo> const& bombs) {
    PatternStats stats;

    std::array<std::vector<NoteInfo>, 2> byColor;
    for (auto const& note : notes) {
        if (note.color == 0 || note.color == 1) byColor[static_cast<std::size_t>(note.color)].push_back(note);
    }

    for (std::size_t colorIndex = 0; colorIndex < byColor.size(); ++colorIndex) {
        auto& colorNotes = byColor[colorIndex];
        bool isRightHand = colorIndex == 1;

        std::stable_sort(colorNotes.begin(), colorNotes.end(),
                         [](NoteInfo const& a, NoteInfo const& b) { return a.beat < b.beat; });

        std::vector<SwingInfo> swings;
        NoteInfo const* previousTail = nullptr;

        std::size_t i = 0;
        while (i < colorNotes.size()) {
            std::size_t last = i;

            while (last + 1 < colorNotes.size()) {
                double gap = colorNotes[last + 1].beat - colorNotes[last].beat;
                if (gap <= 0.001 || gap > kSliderMaxGapBeats) break;
                if (!IsSliderStep(colorNotes[last], colorNotes[last + 1])) break;
                // A bomb between two notes forces the hand away, breaking the sweep.
                if (BombBetween(colorNotes[last].seconds, colorNotes[last + 1].seconds, bombs)) break;
                ++last;
            }

            std::size_t count = last - i + 1;

            SwingInfo swing;
            swing.headBeat = colorNotes[i].beat;
            swing.headSeconds = colorNotes[i].seconds;
            swing.headCut = colorNotes[i].direction;
            swing.tailBeat = colorNotes[last].beat;
            swing.tailSeconds = colorNotes[last].seconds;
            swing.tailCut = colorNotes[last].direction;
            // Any run of 2+ same-colour notes is one swing in the analyzer.
            swing.slider = count >= 2;

            double fallback = previousTail == nullptr ? InitialDotAngle(colorNotes[i], isRightHand)
                                                      : GeometryAngle(*previousTail, colorNotes[i]);
            if (swing.slider) {
                swing.headAngle = GroupAngle(colorNotes, i, last, fallback);
                ++stats.sliders;
            } else if (colorNotes[i].direction == 8) {
                swing.headAngle = fallback;
            } else {
                swing.headAngle = kDirectionAngle[colorNotes[i].direction];
            }

            swings.push_back(swing);
            previousTail = &colorNotes[last];
            i = last + 1;
        }

        stats.parityErrors += CountParityErrors(swings, bombs, isRightHand);
    }

    return stats;
}

// KivalEvan MapCheck's SPS (ported from bsmap's swing extension):
// - a swing is the first note of a colour, or any same-colour note more than
//   70 ms after the previous one; multi-note sliders / doubles within that
//   window are a single swing,
// - the rate divides the total swing count by the elapsed real time between
//   the first and last interactive object (notes, bombs, chains, centre walls).
constexpr double kSwingGapSeconds = 0.07;

bool IsInteractiveObstacle(Wall const& wall) {
    return (wall.x < 0 && wall.width > 1 - wall.x) || (wall.x == 0 && wall.width > 1) ||
           wall.x == 1 || wall.x == 2;
}

struct SwingSummary {
    int swings = 0;
    std::optional<double> sps;
};

SwingSummary ComputeSwings(std::vector<NoteInfo> const& notes,
                           std::vector<BombInfo> const& bombs,
                           std::vector<double> const& chainBeats,
                           std::vector<Wall> const& walls,
                           BpmMap const& bpm) {
    std::vector<NoteInfo const*> ordered;
    ordered.reserve(notes.size());
    for (auto const& note : notes) {
        if (note.color == 0 || note.color == 1) ordered.push_back(&note);
    }
    std::stable_sort(ordered.begin(), ordered.end(),
                     [](NoteInfo const* a, NoteInfo const* b) { return a->beat < b->beat; });

    SwingSummary summary;
    std::optional<double> previousTime[2];
    for (auto const* note : ordered) {
        double time = bpm.ToSeconds(note->beat);
        int color = note->color;
        bool newSwing = !previousTime[color] || time - *previousTime[color] > kSwingGapSeconds;
        previousTime[color] = time;
        // MapCheck drops notes before 0 s (e.g. negative beats) from the count.
        if (newSwing && time >= 0.0) ++summary.swings;
    }

    double first = std::numeric_limits<double>::infinity();
    double last = -std::numeric_limits<double>::infinity();
    if (!ordered.empty()) {
        first = std::min(first, bpm.ToSeconds(ordered.front()->beat));
        last = std::max(last, bpm.ToSeconds(ordered.back()->beat));
    }
    if (!bombs.empty()) {
        double minBeat = bombs.front().beat;
        double maxBeat = bombs.front().beat;
        for (auto const& bomb : bombs) {
            minBeat = std::min(minBeat, bomb.beat);
            maxBeat = std::max(maxBeat, bomb.beat);
        }
        first = std::min(first, bpm.ToSeconds(minBeat));
        last = std::max(last, bpm.ToSeconds(maxBeat));
    }
    if (!chainBeats.empty()) {
        auto bounds = std::minmax_element(chainBeats.begin(), chainBeats.end());
        first = std::min(first, bpm.ToSeconds(*bounds.first));
        last = std::max(last, bpm.ToSeconds(*bounds.second));
    }
    for (auto const& wall : walls) {
        if (!IsInteractiveObstacle(wall)) continue;
        double start = wall.seconds;
        double end = start + wall.durationSeconds;
        first = std::min(first, start);
        last = std::max(last, end);
    }

    double duration = last - first;
    if (std::isfinite(first) && std::isfinite(last) && duration > 0.0) {
        summary.sps = static_cast<double>(summary.swings) / duration;
    }
    return summary;
}

}  // namespace

LocalMapStats ParseLocalMap(std::string const& levelFolder,
                            std::string const& characteristic,
                            std::string const& difficultyName) {
    LocalMapStats stats;

    fs::path folder(levelFolder);
    std::optional<json> info;
    for (char const* name : {"Info.dat", "info.dat", "INFO.DAT"}) {
        info = ReadJson(folder / name);
        if (info) break;
    }
    if (!info) {
        stats.error = "No Info.dat";
        return stats;
    }

    bool v4Info = info->contains("difficultyBeatmaps");

    std::string beatmapFilename;
    double baseBpm = 120.0;

    if (v4Info) {
        baseBpm = Value<double>(*info, "bpm", 0.0);
        if (baseBpm <= 1.0) {
            if (auto const* audio = info->contains("audio") ? std::addressof((*info)["audio"]) : nullptr) {
                baseBpm = Value<double>(*audio, "bpm", 120.0);
            }
        }
        if (baseBpm <= 1.0) baseBpm = 120.0;

        if (auto const* difficulties = Array(*info, "difficultyBeatmaps")) {
            for (auto const& entry : *difficulties) {
                auto entryCharacteristic = Value<std::string>(entry, "characteristic", "");
                if (!entryCharacteristic.empty() && !IEquals(entryCharacteristic, characteristic)) continue;
                if (!IEquals(Value<std::string>(entry, "difficulty", ""), difficultyName)) continue;

                beatmapFilename = Value<std::string>(entry, "beatmapDataFilename", "");
                break;
            }
        }
    } else {
        baseBpm = Value<double>(*info, "_beatsPerMinute", 120.0);

        if (auto const* sets = Array(*info, "_difficultyBeatmapSets")) {
            for (auto const& set : *sets) {
                if (!IEquals(Value<std::string>(set, "_beatmapCharacteristicName", ""), characteristic)) continue;

                if (auto const* difficulties = Array(set, "_difficultyBeatmaps")) {
                    for (auto const& entry : *difficulties) {
                        if (!IEquals(Value<std::string>(entry, "_difficulty", ""), difficultyName)) continue;

                        beatmapFilename = Value<std::string>(entry, "_beatmapFilename", "");
                        break;
                    }
                }
                if (!beatmapFilename.empty()) break;
            }
        }
    }

    if (beatmapFilename.empty()) {
        stats.error = "Difficulty not found";
        return stats;
    }

    auto difficultyPath = folder / beatmapFilename;
    auto difficulty = ReadJson(difficultyPath);
    if (!difficulty) {
        stats.error = "No difficulty file";
        return stats;
    }

    auto& document = *difficulty;
    stats.version = Value<std::string>(document, document.contains("_version") ? "_version" : "version", "");
    if (stats.version.empty()) {
        stats.version = Value<std::string>(*info, v4Info ? "version" : "_version", "?");
    }

    bool v2 = document.contains("_obstacles") || document.contains("_notes");
    bool v4 = !v2 && (document.contains("obstaclesData") || document.contains("colorNotesData") ||
                      (!stats.version.empty() && stats.version.front() == '4'));

    auto audioBpm = v4 ? ReadAudioBpmChanges(folder, *info, v4Info)
                       : std::vector<std::pair<double, double>>{};
    BpmMap bpm = BuildBpmMap(document, v2, v4, baseBpm, audioBpm);

    std::vector<Wall> walls;
    std::vector<NoteInfo> notes;
    std::vector<BombInfo> bombs;
    std::vector<double> chainBeats;

    if (v4) {
        if (auto const* obstacles = Array(document, "obstacles")) {
            auto const* data = Array(document, "obstaclesData");

            for (auto const& entry : *obstacles) {
                int index = Value<int>(entry, "i", -1);
                if (data == nullptr || index < 0 || static_cast<size_t>(index) >= data->size()) continue;

                auto const& obstacle = (*data)[static_cast<size_t>(index)];

                Wall wall;
                double beat = Value<double>(entry, "b", 0.0);
                double duration = Value<double>(obstacle, "d", 0.0);
                wall.seconds = static_cast<float>(bpm.ToSeconds(beat));
                wall.durationSeconds = static_cast<float>(std::max(0.0, bpm.ToSeconds(beat + duration) - wall.seconds));
                wall.x = Value<int>(obstacle, "x", 0);
                wall.y = Value<int>(obstacle, "y", 0);
                wall.width = std::max(1, Value<int>(obstacle, "w", 1));
                wall.height = Value<int>(obstacle, "h", 1);
                walls.push_back(wall);
            }
        }

        if (auto const* bombRefs = Array(document, "bombNotes")) {
            stats.bombs = static_cast<int>(bombRefs->size());

            auto const* bombData = Array(document, "bombNotesData");
            if (bombData != nullptr) {
                for (auto const& reference : *bombRefs) {
                    int index = Value<int>(reference, "i", -1);
                    if (index < 0 || static_cast<std::size_t>(index) >= bombData->size()) continue;

                    auto const& data = (*bombData)[static_cast<std::size_t>(index)];
                    BombInfo bomb;
                    bomb.beat = Value<double>(reference, "b", 0.0);
                    bomb.seconds = bpm.ToSeconds(bomb.beat);
                    bomb.line = Value<int>(data, "x", 0);
                    bomb.layer = Value<int>(data, "y", 0);
                    bombs.push_back(bomb);
                }
            }
        } else if (auto const* bombData = Array(document, "bombNotesData")) {
            stats.bombs = static_cast<int>(bombData->size());
        }

        if (auto const* noteRefs = Array(document, "colorNotes")) {
            stats.notes = static_cast<int>(noteRefs->size());

            auto const* noteData = Array(document, "colorNotesData");
            if (noteData != nullptr) {
                for (auto const& reference : *noteRefs) {
                    int index = Value<int>(reference, "i", -1);
                    if (index < 0 || static_cast<std::size_t>(index) >= noteData->size()) continue;

                    auto const& data = (*noteData)[static_cast<std::size_t>(index)];
                    NoteInfo note;
                    note.beat = Value<double>(reference, "b", 0.0);
                    note.seconds = bpm.ToSeconds(note.beat);
                    note.line = Value<int>(data, "x", 0);
                    note.layer = Value<int>(data, "y", 0);
                    note.color = Value<int>(data, "c", 0);
                    note.direction = Value<int>(data, "d", 8);
                    notes.push_back(note);
                }
            }
        } else if (auto const* noteData = Array(document, "colorNotesData")) {
            stats.notes = static_cast<int>(noteData->size());
        }

        if (auto const* chains = Array(document, "chains")) {
            stats.chains = static_cast<int>(chains->size());

            // v4 chains reference their head note (color) through colorNotesData
            // and their tail/slice data through chainsData.
            auto const* chainData = Array(document, "chainsData");
            auto const* noteData = Array(document, "colorNotesData");
            for (auto const& reference : *chains) {
                int noteIndex = Value<int>(reference, "i", -1);
                int chainIndex = Value<int>(reference, "ci", -1);
                if (chainData == nullptr || noteData == nullptr || noteIndex < 0 || chainIndex < 0 ||
                    static_cast<std::size_t>(noteIndex) >= noteData->size() ||
                    static_cast<std::size_t>(chainIndex) >= chainData->size()) {
                    continue;
                }
                auto const& note = (*noteData)[static_cast<std::size_t>(noteIndex)];
                int color = Value<int>(note, "c", 0);
                if (color != 0 && color != 1) continue;
                chainBeats.push_back(Value<double>(reference, "hb", 0.0));
            }
        } else {
            stats.chains = 0;
        }
    } else if (v2) {
        if (auto const* obstacles = Array(document, "_obstacles")) {
            for (auto const& obstacle : *obstacles) {
                Wall wall;
                double beat = Value<double>(obstacle, "_time", 0.0);
                double duration = Value<double>(obstacle, "_duration", 0.0);
                wall.seconds = static_cast<float>(bpm.ToSeconds(beat));
                wall.durationSeconds = static_cast<float>(std::max(0.0, bpm.ToSeconds(beat + duration) - wall.seconds));
                wall.x = Value<int>(obstacle, "_lineIndex", 0);
                wall.width = std::max(1, Value<int>(obstacle, "_width", 1));

                int type = Value<int>(obstacle, "_type", 0);
                int y = 0;
                int height = 0;
                if (type == 0) {
                    y = 0;
                    height = 5;
                } else if (type == 1) {
                    y = 2;
                    height = 3;
                } else if ((type >= 1000 && type <= 4000) || (type >= 4001 && type <= 4005000)) {
                    // Custom height encoding, same as beatleader-parser's DifficultyV3.
                    int value = type;
                    int obstacleHeight = 0;
                    int startHeight = 0;
                    if (type >= 4001 && type <= 4100000) {
                        value -= 4001;
                        obstacleHeight = value / 1000;
                        startHeight = value % 1000;
                    } else {
                        obstacleHeight = value - 1000;
                    }

                    int encodedHeight = (obstacleHeight / 1000) * 5;
                    encodedHeight = encodedHeight * 1000 + 1000;

                    int layer = (startHeight / 750) * 5;
                    layer = layer * 1000 + 1334;

                    y = layer / 1000 - 2;
                    height = (encodedHeight - 1000) / 1000;
                }

                wall.y = y;
                wall.height = height;
                walls.push_back(wall);
            }
        }

        int bombCount = 0;
        int noteCount = 0;
        if (auto const* noteArray = Array(document, "_notes")) {
            for (auto const& note : *noteArray) {
                int type = Value<int>(note, "_type", 0);
                if (type == 3) {
                    ++bombCount;

                    BombInfo bomb;
                    bomb.beat = Value<double>(note, "_time", 0.0);
                    bomb.seconds = bpm.ToSeconds(bomb.beat);
                    bomb.line = Value<int>(note, "_lineIndex", 0);
                    bomb.layer = Value<int>(note, "_lineLayer", 0);
                    bombs.push_back(bomb);
                } else if (type == 0 || type == 1) {
                    ++noteCount;

                    NoteInfo info;
                    info.beat = Value<double>(note, "_time", 0.0);
                    info.seconds = bpm.ToSeconds(info.beat);
                    info.line = Value<int>(note, "_lineIndex", 0);
                    info.layer = Value<int>(note, "_lineLayer", 0);
                    info.color = type;
                    info.direction = Value<int>(note, "_cutDirection", 8);
                    notes.push_back(info);
                }
            }
        }
        stats.bombs = bombCount;
        stats.notes = noteCount;
        stats.chains = 0;
    } else {
        // Native v3 schema: obstacles use { b, x, y, d, w, h }.
        if (auto const* obstacles = Array(document, "obstacles")) {
            for (auto const& obstacle : *obstacles) {
                Wall wall;
                double beat = Value<double>(obstacle, "b", 0.0);
                double duration = Value<double>(obstacle, "d", 0.0);
                wall.seconds = static_cast<float>(bpm.ToSeconds(beat));
                wall.durationSeconds = static_cast<float>(std::max(0.0, bpm.ToSeconds(beat + duration) - wall.seconds));
                wall.x = Value<int>(obstacle, "x", 0);
                wall.y = Value<int>(obstacle, "y", 0);
                wall.width = std::max(1, Value<int>(obstacle, "w", 1));
                wall.height = Value<int>(obstacle, "h", 0);
                walls.push_back(wall);
            }
        }

        if (auto const* bombArray = Array(document, "bombNotes")) {
            stats.bombs = static_cast<int>(bombArray->size());

            for (auto const& bombNote : *bombArray) {
                BombInfo bomb;
                bomb.beat = Value<double>(bombNote, "b", 0.0);
                bomb.seconds = bpm.ToSeconds(bomb.beat);
                bomb.line = Value<int>(bombNote, "x", 0);
                bomb.layer = Value<int>(bombNote, "y", 0);
                bombs.push_back(bomb);
            }
        }
        if (auto const* noteArray = Array(document, "colorNotes")) {
            stats.notes = static_cast<int>(noteArray->size());

            for (auto const& note : *noteArray) {
                NoteInfo info;
                info.beat = Value<double>(note, "b", 0.0);
                info.seconds = bpm.ToSeconds(info.beat);
                info.line = Value<int>(note, "x", 0);
                info.layer = Value<int>(note, "y", 0);
                info.color = Value<int>(note, "c", 0);
                info.direction = Value<int>(note, "d", 8);
                notes.push_back(info);
            }
        }

        // v3 stores chains in "burstSliders".
        if (auto const* chains = Array(document, "burstSliders")) {
            stats.chains = static_cast<int>(chains->size());
            for (auto const& chain : *chains) {
                int color = Value<int>(chain, "c", 0);
                if (color != 0 && color != 1) continue;
                chainBeats.push_back(Value<double>(chain, "b", 0.0));
            }
        } else {
            stats.chains = 0;
        }
    }

    auto patterns = DetectPatterns(notes, bombs);
    stats.sliders = patterns.sliders;
    stats.parityErrors = patterns.parityErrors;

    auto swings = ComputeSwings(notes, bombs, chainBeats, walls, bpm);
    stats.swings = swings.swings;
    if (swings.sps) stats.sps = static_cast<float>(*swings.sps);

    auto classification = ClassifyWalls(walls);
    stats.crouchWalls = classification.crouchWalls;
    stats.dodgeWalls = classification.dodgeWalls;
    stats.crouchSeconds = classification.crouchDuration;
    stats.ok = true;
    return stats;
}

}  // namespace BeatmapScanner
