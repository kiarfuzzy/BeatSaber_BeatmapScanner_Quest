#include "Scanner.hpp"
#include "Settings.hpp"
#include "UI.hpp"
#include "Web.hpp"

#include "bsml/shared/BSML.hpp"
#include "bsml/shared/BSML-Lite.hpp"
#include "beatsaber-hook/shared/utils/hooking.hpp"
#include "beatsaber-hook/shared/utils/logging.hpp"
#include "custom-types/shared/register.hpp"
#include "GlobalNamespace/BeatmapCharacteristicSO.hpp"
#include "GlobalNamespace/StandardLevelDetailView.hpp"
#include "paper2_scotland2/shared/logger.hpp"
#include "scotland2/shared/loader.hpp"
#include "songcore/shared/SongCore.hpp"

#define BSQ_EXPORT __attribute__((visibility("default")))
#define BSQ_EXPORT_FUNC extern "C" BSQ_EXPORT

static modloader::ModInfo modInfo{MOD_ID, VERSION, 0};

const Paper::ConstLoggerContext<sizeof(MOD_ID)>& getLogger() {
    static constexpr auto logger = Paper::ConstLoggerContext(MOD_ID);
    return logger;
}

static std::string DifficultyName(int difficulty) {
    switch (difficulty) {
        case 0:
            return "Easy";
        case 1:
            return "Normal";
        case 2:
            return "Hard";
        case 3:
            return "Expert";
        case 4:
            return "ExpertPlus";
        default:
            return "ExpertPlus";
    }
}

MAKE_HOOK_MATCH(StandardLevelDetailView_OnDisable, &GlobalNamespace::StandardLevelDetailView::OnDisable, void,
                GlobalNamespace::StandardLevelDetailView* self) {
    StandardLevelDetailView_OnDisable(self);
    BeatmapScanner::UI::SetLevelDetailActive(false);
}

MAKE_HOOK_MATCH(StandardLevelDetailView_OnEnable, &GlobalNamespace::StandardLevelDetailView::OnEnable, void,
                GlobalNamespace::StandardLevelDetailView* self) {
    StandardLevelDetailView_OnEnable(self);
    BeatmapScanner::UI::SetLevelDetailActive(true);
    BeatmapScanner::UI::ShowIfHasData();
}

static void AddToggle(UnityEngine::Transform* parent, char const* label, ConfigUtils::ConfigValue<bool>* value) {
    BSML::Lite::CreateToggle(parent, label, value->GetValue(), [value](bool newValue) {
        value->SetValue(newValue);
        BeatmapScanner::UI::ApplySettings();
    });
}

static void SettingsActivated(HMUI::ViewController* self, bool firstActivation, bool addedToHierarchy,
                              bool screenSystemEnabling) {
    if (!firstActivation) return;

    auto* container = BSML::Lite::CreateScrollableSettingsContainer(self->get_transform());
    auto parent = container->get_transform();

    auto& config = getScannerConfig();
    AddToggle(parent, "Enabled", &config.enabled);
    AddToggle(parent, "Show pass rating", &config.showPass);
    AddToggle(parent, "Show tech rating", &config.showTech);
    AddToggle(parent, "Show crouch walls", &config.showCrouch);
    AddToggle(parent, "Show BeatLeader stars", &config.showBl);
    AddToggle(parent, "Show ScoreSaber stars", &config.showSs);
    AddToggle(parent, "Show EBPM", &config.showEbpm);
    AddToggle(parent, "Show NPS", &config.showNps);
    AddToggle(parent, "Show NJS", &config.showNjs);
    AddToggle(parent, "Show chain count", &config.showChains);
    AddToggle(parent, "Show slider count", &config.showSliders);
    AddToggle(parent, "Show parity errors", &config.showParity);
    AddToggle(parent, "Show map version", &config.showMap);
    AddToggle(parent, "Show BeatSaver rating", &config.showRating);
    AddToggle(parent, "Show linearity", &config.showLinear);
    AddToggle(parent, "Show SPS", &config.showSps);
    AddToggle(parent, "Show swing count", &config.showSwings);
    AddToggle(parent, "Enable panel move", &config.allowMove);

    BSML::Lite::CreateUIButton(parent, "Reset panel position", []() {
        BeatmapScanner::UI::ResetPosition();
    });
}

static void LevelWasSelected(SongCore::API::LevelSelect::LevelWasSelectedEventArgs const& args) {
    if (!getScannerConfig().enabled.GetValue()) {
        BeatmapScanner::UI::Hide();
        return;
    }

    std::string characteristic = "Standard";
    auto characteristicSO = args.beatmapKey.beatmapCharacteristic;
    if (characteristicSO) {
        characteristic = static_cast<std::string>(characteristicSO->get_serializedName());
    }

    std::string difficultyName = DifficultyName(static_cast<int>(args.beatmapKey.difficulty));

    std::string levelPath;
    if (args.isCustom) {
        if (args.customBeatmapLevel != nullptr) {
            levelPath = std::string(args.customBeatmapLevel->customLevelPath);
        }
        if (levelPath.empty()) {
            if (auto* level = SongCore::API::Loading::GetLevelByLevelID(args.levelID)) {
                levelPath = std::string(level->customLevelPath);
            }
        }
    }

    getLogger().info("Selected {} ({} / {}) custom={} path={}", args.levelID, characteristic, difficultyName,
                     args.isCustom, levelPath);

    BeatmapScanner::Scanner::Request(args.levelID, args.isCustom, levelPath, characteristic, difficultyName);
}

BSQ_EXPORT_FUNC void setup(CModInfo& info) {
    info = modInfo.to_c();
    getLogger().info("Beatmap Scanner setup complete (v{})", modInfo.version);
}

BSQ_EXPORT_FUNC void late_load() {
    il2cpp_functions::Init();

    getScannerConfig().Init(modInfo);
    BSML::Init();
    custom_types::Register::AutoRegister();

    BeatmapScanner::HttpInit();

    SongCore::API::LevelSelect::GetLevelWasSelectedEvent() += LevelWasSelected;

    BSML::Register::RegisterSettingsMenu("Beatmap Scanner", &SettingsActivated, false);

    INSTALL_HOOK(getLogger(), StandardLevelDetailView_OnDisable);
    INSTALL_HOOK(getLogger(), StandardLevelDetailView_OnEnable);

    getLogger().info("Beatmap Scanner loaded");
}
