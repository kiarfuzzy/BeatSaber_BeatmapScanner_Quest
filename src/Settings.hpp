#pragma once

#include "config-utils/shared/config-utils.hpp"

DECLARE_CONFIG(ScannerConfig) {
    CONFIG_VALUE(enabled, bool, "enabled", true)
    CONFIG_VALUE(showPass, bool, "showPass", true)
    CONFIG_VALUE(showTech, bool, "showTech", true)
    CONFIG_VALUE(showCrouch, bool, "showCrouch", true)
    CONFIG_VALUE(showBl, bool, "showBl", true)
    CONFIG_VALUE(showSs, bool, "showSs", true)
    CONFIG_VALUE(showEbpm, bool, "showEbpm", true)
    CONFIG_VALUE(showNps, bool, "showNps", true)
    CONFIG_VALUE(showNjs, bool, "showNjs", true)
    CONFIG_VALUE(showChains, bool, "showChains", true)
    CONFIG_VALUE(showSliders, bool, "showSliders", true)
    CONFIG_VALUE(showParity, bool, "showParity", true)
    CONFIG_VALUE(showMap, bool, "showMap", true)
    CONFIG_VALUE(showRating, bool, "showRating", true)
    CONFIG_VALUE(showLinear, bool, "showLinear", true)
    CONFIG_VALUE(showSps, bool, "showSps", true)
    CONFIG_VALUE(showSwings, bool, "showSwings", true)
    CONFIG_VALUE(allowMove, bool, "allowMove", false)
};
