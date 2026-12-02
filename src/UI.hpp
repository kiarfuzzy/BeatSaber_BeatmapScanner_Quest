#pragma once

#include <string>

#include "Scanner.hpp"

namespace BeatmapScanner::UI {

// Tracks whether the level detail screen is currently on screen. Results that
// arrive while it is hidden are cached and rendered when it comes back.
void SetLevelDetailActive(bool value);

void ShowLoading(std::string const& characteristic, std::string const& difficultyName);
void ApplyResult(ScanResult const& result);
void ApplySettings();
void Hide();
void ShowIfHasData();

// Moves the panel back to its default pose in front of the player. Creates the
// panel if it was never shown.
void ResetPosition();

}  // namespace BeatmapScanner::UI
