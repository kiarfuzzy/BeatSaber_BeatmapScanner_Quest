#include "WallClassifier.hpp"

#include <algorithm>
#include <list>

namespace BeatmapScanner {
namespace {

// Direct port of beatleader-analyzer BeatmapScanner/Helper/WallClassifier.cs
constexpr float RESET_TO_NEUTRAL_DODGE = 0.1f;
constexpr float RESET_TO_NEUTRAL_CROUCH = 0.5f;

// A wall covers a lane when it spans the lane index (0..3).
bool Covers(Wall const& wall, int lane) { return wall.x <= lane && wall.x + wall.width > lane; }

void RemoveWall(std::list<Wall>& list, Wall const* wall) {
    list.remove_if([wall](Wall const& candidate) { return &candidate == wall; });
}

}  // namespace

WallClassification ClassifyWalls(std::vector<Wall> const& walls) {
    WallClassification result;
    if (walls.empty()) return result;

    std::vector<Wall const*> sorted;
    sorted.reserve(walls.size());
    for (Wall const& wall : walls) sorted.push_back(&wall);
    std::stable_sort(sorted.begin(), sorted.end(), [](Wall const* a, Wall const* b) {
        if (a->seconds != b->seconds) return a->seconds < b->seconds;
        return a->y < b->y;
    });

    std::list<Wall> dodgeWalls;
    std::list<Wall> crouchWalls;
    Wall* lastDodgeWall = nullptr;
    Wall* lastCrouchWall = nullptr;

    bool isX1Blocked = false;
    Wall* x1Wall = nullptr;
    bool isX2Blocked = false;
    Wall* x2Wall = nullptr;
    int xPosition = 0;  // -1 left, 0 neutral, 1 right, 2 both center lanes blocked
    int yPosition = 1;  // 0 crouch, 1 standing

    for (Wall const* source : sorted) {
        Wall wall = *source;

        bool coverX1 = Covers(wall, 1);
        bool coverX2 = Covers(wall, 2);

        float x1ExtraDuration = RESET_TO_NEUTRAL_DODGE;
        float x2ExtraDuration = RESET_TO_NEUTRAL_DODGE;
        if (yPosition == 0) {
            x1ExtraDuration = RESET_TO_NEUTRAL_CROUCH;
            x2ExtraDuration = RESET_TO_NEUTRAL_CROUCH;
        }

        if (x1Wall != nullptr && wall.seconds > x1Wall->seconds + x1Wall->durationSeconds + x1ExtraDuration) {
            if (xPosition == 1) xPosition = 0;
            if (x1ExtraDuration == RESET_TO_NEUTRAL_CROUCH) yPosition = 1;
        }

        if (x2Wall != nullptr && wall.seconds > x2Wall->seconds + x2Wall->durationSeconds + x2ExtraDuration) {
            if (xPosition == -1) xPosition = 0;
            if (x2ExtraDuration == RESET_TO_NEUTRAL_CROUCH) yPosition = 1;
        }

        // Clear blocked wall
        if (x1Wall != nullptr && !coverX1 && isX1Blocked &&
            wall.seconds > x1Wall->seconds + x1Wall->durationSeconds + x1ExtraDuration) {
            isX1Blocked = false;
            x1Wall = nullptr;
        }

        if (x2Wall != nullptr && !coverX2 && isX2Blocked &&
            wall.seconds > x2Wall->seconds + x2Wall->durationSeconds + x2ExtraDuration) {
            isX2Blocked = false;
            x2Wall = nullptr;
        }

        if (!isX1Blocked && !isX2Blocked) xPosition = 0;

        if (!coverX1 && !coverX2) continue;  // Wall doesn't affect center lanes

        bool isOverhead = wall.y + wall.height > 2 && wall.y == 2;
        bool blocksStanding = wall.height + wall.y >= 3 && wall.y <= 0;

        bool bothSidesCovered = (coverX1 && isX2Blocked) || (isX1Blocked && coverX2) || (coverX1 && coverX2);

        if (isOverhead && !blocksStanding && bothSidesCovered) {
            if (lastDodgeWall != nullptr && lastDodgeWall->y == 2 &&
                wall.seconds - (lastDodgeWall->seconds + lastDodgeWall->durationSeconds) < 0.5f) {
                // Previous overhead dodge wall becomes a crouch, extended to cover this wall
                Wall* oldDodgeWall = lastDodgeWall;
                float wallEnd = wall.seconds + wall.durationSeconds;
                float newDuration = oldDodgeWall->durationSeconds;
                if (wallEnd > oldDodgeWall->seconds + oldDodgeWall->durationSeconds) {
                    newDuration = wallEnd - oldDodgeWall->seconds;
                }

                Wall merged = *oldDodgeWall;
                merged.durationSeconds = newDuration;

                crouchWalls.push_back(merged);
                lastCrouchWall = &crouchWalls.back();
                RemoveWall(dodgeWalls, oldDodgeWall);
                lastDodgeWall = dodgeWalls.empty() ? nullptr : &dodgeWalls.back();

                // Update lane trackers that pointed at the replaced wall
                if (x1Wall == oldDodgeWall) x1Wall = lastCrouchWall;
                if (x2Wall == oldDodgeWall) x2Wall = lastCrouchWall;
            } else if (lastCrouchWall != nullptr &&
                       wall.seconds - (lastCrouchWall->seconds + lastCrouchWall->durationSeconds) < RESET_TO_NEUTRAL_CROUCH) {
                // Extend previous crouch
                Wall* oldCrouchWall = lastCrouchWall;
                float wallEnd = wall.seconds + wall.durationSeconds;
                float newDuration = oldCrouchWall->durationSeconds;
                if (wallEnd > oldCrouchWall->seconds + oldCrouchWall->durationSeconds) {
                    newDuration = wallEnd - oldCrouchWall->seconds;
                }

                *oldCrouchWall = *oldCrouchWall;  // keep element address stable
                oldCrouchWall->durationSeconds = newDuration;
                lastCrouchWall = oldCrouchWall;
            } else {
                // New crouch action
                crouchWalls.push_back(wall);
                lastCrouchWall = &crouchWalls.back();
                yPosition = 0;
            }

            if (coverX1) {
                isX1Blocked = true;
                x1Wall = lastCrouchWall;
            }
            if (coverX2) {
                isX2Blocked = true;
                x2Wall = lastCrouchWall;
            }
        } else {  // Potential dodge action
            bool shouldExtendDodge = lastDodgeWall != nullptr &&
                wall.seconds - (lastDodgeWall->seconds + lastDodgeWall->durationSeconds) < 0.5f &&
                ((coverX1 && (xPosition == 1 || xPosition == 2)) || (coverX2 && (xPosition == -1 || xPosition == 2)));

            if (shouldExtendDodge) {
                float wallEnd = wall.seconds + wall.durationSeconds;
                float newDuration = lastDodgeWall->durationSeconds;
                if (wallEnd > lastDodgeWall->seconds + lastDodgeWall->durationSeconds) {
                    newDuration = wallEnd - lastDodgeWall->seconds;
                }
                lastDodgeWall->durationSeconds = newDuration;
            } else if (xPosition == 0 || (xPosition == 1 && coverX2) || (xPosition == -1 && coverX1)) {
                // New dodge action
                dodgeWalls.push_back(wall);
                lastDodgeWall = &dodgeWalls.back();

                if (coverX1) xPosition = 1;
                if (coverX2) xPosition = -1;
                if (coverX1 && coverX2) xPosition = 2;
            }

            if (coverX1) {
                isX1Blocked = true;
                x1Wall = lastDodgeWall;
            }
            if (coverX2) {
                isX2Blocked = true;
                x2Wall = lastDodgeWall;
            }
        }
    }

    for (Wall const& wall : dodgeWalls) result.dodgeDuration += wall.durationSeconds + 0.1f;
    for (Wall const& wall : crouchWalls) result.crouchDuration += wall.durationSeconds + 0.5f;

    result.dodgeWalls = static_cast<int>(dodgeWalls.size());
    result.crouchWalls = static_cast<int>(crouchWalls.size());
    return result;
}

}  // namespace BeatmapScanner
