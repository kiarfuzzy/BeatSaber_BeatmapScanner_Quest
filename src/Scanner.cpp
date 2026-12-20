#include "Scanner.hpp"

#include "MapParser.hpp"
#include "UI.hpp"
#include "Web.hpp"
#include "vendor/json.hpp"

#include "bsml/shared/BSML/MainThreadScheduler.hpp"
#include "paper2_scotland2/shared/logger.hpp"

#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace BeatmapScanner {
namespace {

using nlohmann::json;

constexpr auto Logger = Paper::ConstLoggerContext("BeatmapScanner");

std::atomic<uint64_t> currentGeneration{0};

std::mutex cacheMutex;
std::unordered_map<std::string, ScanResult> cache;

std::string Lower(std::string value) {
    for (auto& character : value) {
        if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
    }
    return value;
}

bool IEquals(std::string const& a, std::string const& b) { return Lower(a) == Lower(b); }

std::string HashFromLevelId(std::string const& levelId) {
    constexpr std::string_view prefix = "custom_level_";
    if (levelId.rfind(prefix, 0) == 0 && levelId.size() >= prefix.size() + 40) {
        return levelId.substr(prefix.size(), 40);
    }
    return levelId;
}

int DifficultyRank(std::string const& difficultyName) {
    if (IEquals(difficultyName, "Easy")) return 1;
    if (IEquals(difficultyName, "Normal")) return 3;
    if (IEquals(difficultyName, "Hard")) return 5;
    if (IEquals(difficultyName, "Expert")) return 7;
    if (IEquals(difficultyName, "ExpertPlus")) return 9;
    return 0;
}

void FetchBeatLeader(ScanResult& result, std::string const& characteristic, std::string const& difficultyName) {
    std::string body;
    long status = HttpGet("https://api.beatleader.xyz/map/hash/" + result.hash, body);
    if (status != 200) {
        Logger.info("BeatLeader returned {} for {}", status, result.hash);
        return;
    }

    json document = json::parse(body, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return;

    auto difficulties = document.find("difficulties");
    if (difficulties == document.end() || !difficulties->is_array()) return;

    json const* match = nullptr;
    json const* fallback = nullptr;

    for (auto const& difficulty : *difficulties) {
        std::string mode = difficulty.value("modeName", "");
        std::string name = difficulty.value("difficultyName", "");
        if (!IEquals(name, difficultyName)) continue;

        if (fallback == nullptr) fallback = std::addressof(difficulty);
        if (IEquals(mode, characteristic)) {
            match = std::addressof(difficulty);
            break;
        }
    }

    if (match == nullptr) match = fallback;
    if (match == nullptr) return;

    result.remoteOk = true;

    auto readFloat = [match](char const* key) -> std::optional<float> {
        auto iterator = match->find(key);
        if (iterator == match->end() || !iterator->is_number()) return std::nullopt;
        // BeatLeader reports 0 for difficulties that have no value.
        float value = iterator->get<float>();
        if (!std::isfinite(value) || value <= 0.0f) return std::nullopt;
        return value;
    };

    // BeatLeader also computes star values for unranked maps, but those are not
    // real ratings. status 0 means unranked; anything else (nominated,
    // qualified, ranked, OST) carries an official rating.
    int diffStatus = 0;
    auto statusIterator = match->find("status");
    if (statusIterator != match->end() && statusIterator->is_number()) diffStatus = statusIterator->get<int>();

    auto readInt = [match](char const* key) -> std::optional<int> {
        auto iterator = match->find(key);
        if (iterator == match->end() || !iterator->is_number()) return std::nullopt;
        int value = iterator->get<int>();
        if (value <= 0) return std::nullopt;
        return value;
    };

    // Counts where zero is a meaningful value (a map can have no sliders/chains).
    auto readCount = [match](char const* key) -> std::optional<int> {
        auto iterator = match->find(key);
        if (iterator == match->end() || !iterator->is_number()) return std::nullopt;
        int value = iterator->get<int>();
        if (value < 0) return std::nullopt;
        return value;
    };

    auto readString = [match](char const* key) -> std::string {
        auto iterator = match->find(key);
        if (iterator == match->end() || !iterator->is_string()) return {};
        return iterator->get<std::string>();
    };

    // Fractions where zero is a real value (a completely non-linear map is 0%
    // linear), so unlike readFloat this accepts zero.
    auto readUnit = [match](char const* key) -> std::optional<float> {
        auto iterator = match->find(key);
        if (iterator == match->end() || !iterator->is_number()) return std::nullopt;
        float value = iterator->get<float>();
        if (!std::isfinite(value) || value < 0.0f) return std::nullopt;
        return value;
    };

    result.passRating = readFloat("passRating");
    result.techRating = readFloat("techRating");
    result.ebpm = readFloat("peakSustainedEBPM");
    result.nps = readFloat("nps");
    result.njs = readFloat("njs");
    result.notes = readInt("notes");
    result.mapVersion = readString("mapVersion");
    result.linearity = readUnit("linearPercentage");

    // BeatLeader's `sliders` field counts arcs, not notes swept in one swing,
    // so Sliders is always detected from the local map file instead.
    auto blChains = readCount("chains");
    if (blChains && *blChains > 0) result.chains = blChains;

    result.duration = readInt("duration");
    if (diffStatus != 0) result.blStars = readFloat("stars");

    auto mapperIterator = document.find("mapper");
    if (mapperIterator != document.end() && mapperIterator->is_string()) {
        result.mapper = mapperIterator->get<std::string>();
    }

    Logger.info("BL {} {}/{} status={} stars={} notes={} njs={} linear={}", result.hash, characteristic,
                difficultyName, diffStatus, result.blStars ? fmt::format("{:.2f}", *result.blStars) : "--",
                result.notes.value_or(-1), result.njs.value_or(-1.0f),
                result.linearity ? fmt::format("{:.3f}", *result.linearity) : "--");
}

// BeatSaver runs KivalEvan's MapCheck on upload and exposes a per-difficulty
// paritySummary (errors/warns/resets). That analysis is the one players see on
// beatsaver.com and kivalevan.me/BeatSaber-MapCheck, so prefer it over any local
// approximation.
void FetchBeatSaver(ScanResult& result, std::string const& characteristic, std::string const& difficultyName) {
    if (result.hash.size() != 40) return;

    std::string body;
    long status = HttpGet("https://api.beatsaver.com/maps/hash/" + Lower(result.hash), body);
    if (status != 200) {
        Logger.info("BeatSaver returned {} for {}", status, result.hash);
        return;
    }

    json document = json::parse(body, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return;

    // The BeatSaver rating is map-wide (a weighted upvote percentage), so read
    // it before the per-difficulty parity lookup. Maps with no votes yet have
    // score 0, which should show as unavailable rather than 0%.
    auto stats = document.find("stats");
    if (stats != document.end() && stats->is_object()) {
        auto score = stats->find("score");
        auto upvotes = stats->find("upvotes");
        auto downvotes = stats->find("downvotes");
        int votes = 0;
        if (upvotes != stats->end() && upvotes->is_number()) votes += upvotes->get<int>();
        if (downvotes != stats->end() && downvotes->is_number()) votes += downvotes->get<int>();
        if (score != stats->end() && score->is_number() && votes > 0) {
            float value = score->get<float>();
            if (std::isfinite(value) && value > 0.0f) result.bsRating = value;
        }
    }
    if (result.bsRating) {
        Logger.info("BeatSaver rating {:.1f}%", *result.bsRating * 100.0f);
    }

    auto versions = document.find("versions");
    if (versions == document.end() || !versions->is_array()) return;

    for (auto const& version : *versions) {
        auto diffs = version.find("diffs");
        if (diffs == version.end() || !diffs->is_array()) continue;

        for (auto const& diff : *diffs) {
            auto mode = diff.find("characteristic");
            auto name = diff.find("difficulty");
            if (mode == diff.end() || !mode->is_string()) continue;
            if (name == diff.end() || !name->is_string()) continue;
            if (!IEquals(mode->get<std::string>(), characteristic)) continue;
            if (!IEquals(name->get<std::string>(), difficultyName)) continue;

            auto summary = diff.find("paritySummary");
            if (summary == diff.end() || !summary->is_object()) continue;

            auto errors = summary->find("errors");
            if (errors == summary->end() || !errors->is_number()) continue;

            int value = errors->get<int>();
            if (value < 0) continue;

            result.parityErrors = value;
            Logger.info("BeatSaver parity {}/{} = {} errors", characteristic, difficultyName, value);
            return;
        }
    }
}

void FetchScoreSaber(ScanResult& result, std::string const& characteristic, std::string const& difficultyName) {
    if (!IEquals(characteristic, "Standard")) return;
    if (result.hash.size() != 40) return;

    int rank = DifficultyRank(difficultyName);
    if (rank == 0) return;

    std::string body;
    long status = HttpGet("https://scoresaber.com/api/leaderboard/by-hash/" + result.hash +
                              "/info?difficulty=" + std::to_string(rank),
                          body);
    if (status != 200) return;

    json document = json::parse(body, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return;

    auto stars = document.find("stars");
    if (stars != document.end() && stars->is_number()) {
        float value = stars->get<float>();
        if (value > 0.0f) result.ssStars = value;
    }
}

void RunScan(uint64_t generation, ScanResult result, std::string levelPath, std::string characteristic,
             std::string difficultyName) {
    if (generation != currentGeneration.load()) return;

    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        auto iterator = cache.find(result.key);
        if (iterator != cache.end()) {
            auto cached = iterator->second;
            BSML::MainThreadScheduler::Schedule([generation, cached]() {
                if (generation == currentGeneration.load()) UI::ApplyResult(cached);
            });
            return;
        }
    }

    FetchBeatLeader(result, characteristic, difficultyName);
    if (generation != currentGeneration.load()) return;

    FetchBeatSaver(result, characteristic, difficultyName);
    if (generation != currentGeneration.load()) return;

    FetchScoreSaber(result, characteristic, difficultyName);
    if (generation != currentGeneration.load()) return;

    if (result.isCustom && !levelPath.empty()) {
        auto local = ParseLocalMap(levelPath, characteristic, difficultyName);
        result.localOk = local.ok;
        if (local.ok) {
            result.crouchWalls = local.crouchWalls;
            result.dodgeWalls = local.dodgeWalls;
            result.bombs = local.bombs;
            if (!local.version.empty()) result.mapVersion = local.version;
            if (!result.notes && local.notes >= 0) result.notes = local.notes;
            // Prefer BeatLeader's counts and BeatSaver's parity when they have
            // them; otherwise fall back to the local file (sliders and the
            // parity predictor only exist there).
            if (!result.chains && local.chains >= 0) result.chains = local.chains;
            if (local.sliders >= 0) result.sliders = local.sliders;
            if (!result.parityErrors && local.parityErrors >= 0) result.parityErrors = local.parityErrors;
            // BeatLeader does not expose these, so they always come from the map
            // file using the same swing/SPS calculation as KivalEvan's MapCheck.
            if (local.swings >= 0) result.swings = local.swings;
            if (local.sps >= 0.0f) result.sps = local.sps;
        } else {
            Logger.info("Local map parse failed: {}", local.error);
        }
    }

    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        cache[result.key] = result;
    }

    Logger.info("{} | {} {} | BL:{} SS:{} | crouch:{} dodge:{} bombs:{} chains:{} sliders:{} parity:{} v{} sps:{} swings:{}",
                result.hash, characteristic, difficultyName, result.remoteOk, result.ssStars.has_value(),
                result.crouchWalls.value_or(-1), result.dodgeWalls.value_or(-1), result.bombs.value_or(-1),
                result.chains.value_or(-1), result.sliders.value_or(-1),
                result.parityErrors.value_or(-1), result.mapVersion,
                result.sps ? fmt::format("{:.2f}", *result.sps) : "--",
                result.swings.value_or(-1));

    BSML::MainThreadScheduler::Schedule([generation, result]() {
        if (generation == currentGeneration.load()) UI::ApplyResult(result);
    });
}

}  // namespace

void Scanner::Request(std::string const& levelId,
                      bool isCustom,
                      std::string const& levelPath,
                      std::string const& characteristic,
                      std::string const& difficultyName) {
    ScanResult result;
    result.hash = HashFromLevelId(levelId);
    result.isCustom = isCustom;
    result.key = result.hash + "|" + Lower(characteristic) + "|" + Lower(difficultyName);

    uint64_t generation = ++currentGeneration;

    UI::ShowLoading();

    // Debounce: while the player scrolls the song list, selections change much
    // faster than a scan can finish, so only the selection that survives the
    // delay is actually scanned.
    BSML::MainThreadScheduler::ScheduleAfterTime(0.25f, [generation, result, levelPath, characteristic,
                                                         difficultyName]() mutable {
        if (generation != currentGeneration.load()) return;

        Logger.info("Scanning {} ({} / {})", result.hash, characteristic, difficultyName);
        std::thread([generation, result, levelPath, characteristic, difficultyName]() mutable {
            RunScan(generation, result, levelPath, characteristic, difficultyName);
        }).detach();
    });
}

}  // namespace BeatmapScanner
