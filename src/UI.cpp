#include "UI.hpp"

#include "Settings.hpp"

#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML/Components/Backgroundable.hpp"
#include "HMUI/ImageView.hpp"
#include "TMPro/FontStyles.hpp"
#include "TMPro/TMP_FontAsset.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/BoxCollider.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/UI/RectMask2D.hpp"

#include <cmath>
#include <fmt/format.h>
#include <optional>

namespace BeatmapScanner::UI {
namespace {

struct Panel {
    BSML::FloatingScreen* screen = nullptr;
    HMUI::CurvedTextMeshPro* title = nullptr;
    HMUI::CurvedTextMeshPro* subtitle = nullptr;
    HMUI::CurvedTextMeshPro* pass = nullptr;
    HMUI::CurvedTextMeshPro* tech = nullptr;
    HMUI::CurvedTextMeshPro* crouch = nullptr;
    HMUI::CurvedTextMeshPro* bl = nullptr;
    HMUI::CurvedTextMeshPro* ss = nullptr;
    HMUI::CurvedTextMeshPro* ebpm = nullptr;
    HMUI::CurvedTextMeshPro* nps = nullptr;
    HMUI::CurvedTextMeshPro* njs = nullptr;
    HMUI::CurvedTextMeshPro* chains = nullptr;
    HMUI::CurvedTextMeshPro* sliders = nullptr;
    HMUI::CurvedTextMeshPro* parity = nullptr;
    HMUI::CurvedTextMeshPro* map = nullptr;
    HMUI::CurvedTextMeshPro* position = nullptr;
    UnityEngine::GameObject* pill = nullptr;
};

Panel panel;
bool active = false;
bool loading = false;
bool detailActive = false;
std::optional<ScanResult> lastResult;
std::string currentCharacteristic = "Standard";
std::string currentDifficulty = "ExpertPlus";

// Unity objects can be destroyed while the C++ pointer stays non-null (the
// managed wrapper survives scene changes). Always check the native side before
// touching one; otherwise the panel renders into dead objects and shows
// garbled or empty text.
bool Alive(UnityEngine::Object* object) {
    return object != nullptr && UnityEngine::Object::IsNativeObjectAlive(object);
}

void ClearPanelPointers() {
    panel = {};
}

// TMP renders a star only if the game font (or one of its fallbacks) contains
// the glyph; otherwise the panel falls back to a plain asterisk.

constexpr UnityEngine::Vector3 DefaultPosition{1.89f, 3.21f, 3.73f};
constexpr float kPanelScale = 0.03f;

constexpr UnityEngine::Color White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr UnityEngine::Color Grey{0.72f, 0.74f, 0.78f, 1.0f};
constexpr UnityEngine::Color Yellow{1.0f, 0.82f, 0.24f, 1.0f};
constexpr UnityEngine::Color Green{0.36f, 0.93f, 0.52f, 1.0f};
constexpr UnityEngine::Color Magenta{1.0f, 0.35f, 0.85f, 1.0f};
constexpr UnityEngine::Color Cyan{0.32f, 0.86f, 0.96f, 1.0f};

std::string PrettyDifficulty(std::string const& difficulty) {
    if (difficulty == "ExpertPlus") return "Expert+";
    return difficulty;
}

// Map schemas are shown as V2/V3/V4; the full version (e.g. 4.1.0) is noise.
std::string MapVersionText(std::string const& version) {
    if (version.empty()) return {};
    if (version[0] >= '2' && version[0] <= '4') return std::string("V") + version[0];
    return "V" + version;
}

// BeatLeader draws its star suffixes with the game's Teko font. The default
// BSML text font can lack the glyph, so use exactly the same font setup.
TMPro::TMP_FontAsset* gameFont = nullptr;
UnityEngine::Material* gameFontMaterial = nullptr;
bool gameFontResolved = false;

// The font and its material have to come from the same loaded asset set. If
// only one is found (which happens when the panel is created very early during
// startup) applying it alone produces mismatched glyphs: tiny, scrambled and
// doubled text. Wait until both are available, and re-resolve after the game
// unloads the menu assets.
void ResolveGameFont(bool force = false) {
    if (!force && gameFontResolved && Alive(gameFont) && Alive(gameFontMaterial)) return;

    gameFontResolved = true;
    gameFont = nullptr;
    gameFontMaterial = nullptr;

    for (auto* font : UnityEngine::Resources::FindObjectsOfTypeAll<TMPro::TMP_FontAsset*>()) {
        if (Alive(font) && font->get_name() == "Teko-Medium SDF") {
            gameFont = font;
            break;
        }
    }

    for (auto* material : UnityEngine::Resources::FindObjectsOfTypeAll<UnityEngine::Material*>()) {
        if (Alive(material) && material->get_name() == "Teko-Medium SDF Curved Softer") {
            gameFontMaterial = material;
            break;
        }
    }
}

void ApplyGameFont(HMUI::CurvedTextMeshPro* text) {
    if (!Alive(text)) return;
    ResolveGameFont();
    if (!Alive(gameFont) || !Alive(gameFontMaterial)) return;
    text->set_font(gameFont);
    text->set_fontSharedMaterial(gameFontMaterial);
}

HMUI::CurvedTextMeshPro* MakeText(UnityEngine::Transform* parent,
                                  float x,
                                  float y,
                                  float width,
                                  float height,
                                  float fontSize,
                                  TMPro::FontStyles style = TMPro::FontStyles::Normal) {
    auto text = BSML::Lite::CreateText(parent, "", style, fontSize, {x, y}, {width, height});
    ApplyGameFont(text);
    text->set_alignment(TMPro::TextAlignmentOptions::Center);
    text->set_color(White);
    return text;
}

void SetText(HMUI::CurvedTextMeshPro* text, std::string const& value) {
    if (Alive(text)) text->set_text(value);
}

void SetColor(HMUI::CurvedTextMeshPro* text, UnityEngine::Color color) {
    if (Alive(text)) text->set_color(color);
}

std::string FloatText(std::optional<float> value) {
    if (!value || !std::isfinite(*value)) return "--";
    return fmt::format("{:.2f}", *value);
}

std::string IntText(std::optional<int> value) {
    if (!value || *value < 0) return "--";
    return std::to_string(*value);
}

// Resolved every time: the game unloads the menu font/material between scenes,
// so a cached answer can outlive the asset it described.
std::string StarGlyph() {
    ResolveGameFont();

    // Teko is the font BeatLeader uses to render "★" in the same game, so trust
    // it even when HasCharacter reports false: TMP can pull the glyph from its
    // fallback chain while rendering.
    if (Alive(gameFont)) return "\xE2\x98\x85";

    if (Alive(panel.bl)) {
        if (auto* font = panel.bl->get_font().ptr()) {
            if (Alive(font) && font->HasCharacter(u'\u2605', true, true)) return "\xE2\x98\x85";
        }
    }

    return "*";
}

std::string StarText(std::optional<float> value) {
    if (!value || !std::isfinite(*value)) return "--";
    return fmt::format("{:.2f}{}", *value, StarGlyph());
}

std::string OneDecimalText(std::optional<float> value) {
    if (!value || !std::isfinite(*value)) return "--";
    return fmt::format("{:.1f}", *value);
}

UnityEngine::Color PassColor(std::optional<float> value) {
    if (!value) return Grey;
    if (*value < 6.0f) return White;
    if (*value < 9.0f) return Yellow;
    if (*value < 12.0f) return Green;
    return Magenta;
}

UnityEngine::Color TechColor(std::optional<float> value) {
    if (!value) return Grey;
    if (*value < 5.0f) return White;
    if (*value < 7.0f) return Yellow;
    if (*value < 9.0f) return Green;
    return Magenta;
}

void ResetCells();

// Below the panel's 48-unit rect so the pill never sits on top of the rows.
constexpr float kPillY = -26.0f;
constexpr float kPillWidth = 14.0f;
constexpr float kPillHeight = 2.4f;

// Replaces BSML's invisible side handle with a visible pill underneath the
// panel (like the gesture bar on a phone) that can be grabbed to move it.
void SetupHandlePill(BSML::FloatingScreen* screen) {
    if (!Alive(screen)) return;

    // The screen clips children to its rect by default; remove the mask so the
    // pill's glow is not cut off at the panel edge.
    if (auto mask = screen->get_transform()->GetComponentInChildren<UnityEngine::UI::RectMask2D*>()) {
        UnityEngine::Object::Destroy(mask);
    }

    // Invisible grab collider, moved and stretched onto the pill.
    if (Alive(screen->handle)) {
        auto handleTransform = screen->handle->get_transform();
        handleTransform->set_localPosition({0.0f, kPillY, 0.0f});
        handleTransform->set_localScale({kPillWidth, kPillHeight, 1.2f});

        // Keep the glow mesh pill-sized but make the grab volume much taller
        // (one pill height above and below) so it is easy to hit.
        if (auto collider = screen->handle->GetComponent<UnityEngine::BoxCollider*>()) {
            collider->set_size({1.0f, 3.0f, 3.0f});
        }
    }

    // BSML only tints the handle while hovering when this is enabled.
    screen->set_HighlightHandle(true);

    auto pillObject = UnityEngine::GameObject::New_ctor("HandlePill");
    pillObject->get_transform()->SetParent(screen->get_transform(), false);

    auto background = pillObject->AddComponent<BSML::Backgroundable*>();
    background->ApplyBackground("round-rect-panel");
    background->ApplyAlpha(0.5f);

    auto rect = reinterpret_cast<UnityEngine::RectTransform*>(background->get_transform().ptr());
    rect->set_anchoredPosition({0.0f, kPillY});
    rect->set_sizeDelta({kPillWidth, kPillHeight});

    panel.pill = pillObject;
}

// The panel is locked in place by default; the move pill and handle are only
// shown when the player enables moving in mod settings.
void ApplyMoveState() {
    bool allowMove = getScannerConfig().allowMove.GetValue();
    if (Alive(panel.screen)) panel.screen->set_ShowHandle(allowMove);
    if (Alive(panel.pill)) panel.pill->SetActive(allowMove);
}

void UpdatePositionText(UnityEngine::Vector3 position, UnityEngine::Quaternion rotation) {
    auto euler = rotation.get_eulerAngles();
    SetText(panel.position, fmt::format("Pos {:.2f} {:.2f} {:.2f}   Rot {:.0f} {:.0f} {:.0f}", position.x,
                                        position.y, position.z, euler.x, euler.y, euler.z));
}

void UpdatePositionTextFromScreen() {
    if (!Alive(panel.screen)) return;
    auto transform = panel.screen->get_transform();
    UpdatePositionText(transform->get_position(), transform->get_rotation());
}

void ApplyFontToAll() {
    ApplyGameFont(panel.title);
    ApplyGameFont(panel.subtitle);
    ApplyGameFont(panel.pass);
    ApplyGameFont(panel.tech);
    ApplyGameFont(panel.crouch);
    ApplyGameFont(panel.bl);
    ApplyGameFont(panel.ss);
    ApplyGameFont(panel.ebpm);
    ApplyGameFont(panel.nps);
    ApplyGameFont(panel.njs);
    ApplyGameFont(panel.chains);
    ApplyGameFont(panel.sliders);
    ApplyGameFont(panel.parity);
    ApplyGameFont(panel.map);
    ApplyGameFont(panel.position);
}

bool PanelAlive() {
    return Alive(panel.screen) && Alive(panel.title) && Alive(panel.pass) && Alive(panel.parity) &&
           Alive(panel.position);
}

void CreatePanel() {
    if (Alive(panel.screen)) {
        if (PanelAlive()) return;
        // A previous screen survived but lost its children; drop it so it can
        // not linger behind the new panel.
        UnityEngine::Object::Destroy(panel.screen->get_gameObject());
    }

    ClearPanelPointers();

    // FloatingScreen defaults to localScale 0.02; 0.03 makes the 40x48 panel
    // ~1.2m wide so it stays readable from the default 2.9m distance. The pose
    // can be changed by dragging the handle and is kept for the session.
    panel.screen = BSML::Lite::CreateFloatingScreen({40.0f, 48.0f}, DefaultPosition, {345.0f, 25.0f, 359.0f}, 0.0f,
                                                    true, true);
    if (!Alive(panel.screen)) {
        ClearPanelPointers();
        return;
    }
    panel.screen->get_gameObject()->set_name("BeatmapScannerPanel");
    panel.screen->get_transform()->set_localScale({kPanelScale, kPanelScale, kPanelScale});

    // BSML creates the floating screen with a fully opaque fog background; the
    // rest of the menu UI is translucent, so use 70% for a softer look.
    if (auto backgroundTransform = panel.screen->get_transform()->Find("bg")) {
        if (auto background = backgroundTransform->GetComponent<HMUI::ImageView*>()) {
            auto color = background->get_color();
            color.a = 0.7f;
            background->set_color(color);
        }
    }

    // Survive menu reloads so the handle position is kept between songs.
    UnityEngine::Object::DontDestroyOnLoad(panel.screen);

    SetupHandlePill(panel.screen);
    ApplyMoveState();

    // Keep the debug readout in sync with the handle so the player can report
    // the pose they like.
    panel.screen->HandleReleased += [](BSML::FloatingScreen*, BSML::FloatingScreenHandleEventArgs const& args) {
        UpdatePositionText(args.position, args.rotation);
    };

    auto transform = panel.screen->get_transform();

    panel.title = MakeText(transform, 0.0f, 18.6f, 36.0f, 4.4f, 4.6f, TMPro::FontStyles::Bold);
    SetText(panel.title, "BEATMAP SCANNER");
    SetColor(panel.title, Cyan);

    panel.subtitle = MakeText(transform, 0.0f, 14.9f, 36.0f, 2.6f, 2.9f);
    SetColor(panel.subtitle, Grey);

    panel.pass = MakeText(transform, -9.5f, 10.8f, 18.0f, 4.2f, 4.0f);
    panel.tech = MakeText(transform, 9.5f, 10.8f, 18.0f, 4.2f, 4.0f);

    panel.ss = MakeText(transform, -9.5f, 6.0f, 18.0f, 4.2f, 4.0f);
    panel.bl = MakeText(transform, 9.5f, 6.0f, 18.0f, 4.2f, 4.0f);

    panel.crouch = MakeText(transform, -9.5f, 1.2f, 18.0f, 4.2f, 4.0f);
    panel.ebpm = MakeText(transform, 9.5f, 1.2f, 18.0f, 4.2f, 4.0f);

    panel.nps = MakeText(transform, -9.5f, -3.6f, 18.0f, 4.2f, 4.0f);
    panel.njs = MakeText(transform, 9.5f, -3.6f, 18.0f, 4.2f, 4.0f);

    panel.chains = MakeText(transform, -9.5f, -8.4f, 18.0f, 4.2f, 4.0f);
    panel.sliders = MakeText(transform, 9.5f, -8.4f, 18.0f, 4.2f, 4.0f);

    panel.parity = MakeText(transform, -9.5f, -13.2f, 18.0f, 4.2f, 4.0f);
    panel.map = MakeText(transform, 9.5f, -13.2f, 18.0f, 4.2f, 3.4f);
    SetColor(panel.map, Grey);

    panel.position = MakeText(transform, 0.0f, -19.6f, 38.0f, 2.2f, 1.9f);
    SetColor(panel.position, Grey);

    ResetCells();
    UpdatePositionTextFromScreen();
}

// Recreates the panel after a scene change destroyed it. Fonts are re-resolved
// because the game unloads the old menu font/material when the scene changes.
bool EnsurePanel() {
    if (!PanelAlive()) {
        CreatePanel();
        if (!Alive(panel.screen)) return false;
    }
    ResolveGameFont(true);
    ApplyFontToAll();
    return true;
}

void ApplyCellVisibility() {
    auto& config = getScannerConfig();

    auto setActive = [](HMUI::CurvedTextMeshPro* text, bool value) {
        if (Alive(text)) text->get_gameObject()->SetActive(value);
    };

    setActive(panel.pass, config.showPass.GetValue());
    setActive(panel.tech, config.showTech.GetValue());
    setActive(panel.crouch, config.showCrouch.GetValue());
    setActive(panel.bl, config.showBl.GetValue());
    setActive(panel.ss, config.showSs.GetValue());
    setActive(panel.ebpm, config.showEbpm.GetValue());
    setActive(panel.nps, config.showNps.GetValue());
    setActive(panel.njs, config.showNjs.GetValue());
    setActive(panel.chains, config.showChains.GetValue());
    setActive(panel.sliders, config.showSliders.GetValue());
    setActive(panel.parity, config.showParity.GetValue());
    setActive(panel.map, config.showMap.GetValue());
    setActive(panel.position, config.showPosition.GetValue());
}

void UpdateVisibility() {
    if (!Alive(panel.screen)) return;

    bool visible = active && detailActive && getScannerConfig().enabled.GetValue();
    auto object = panel.screen->get_gameObject();
    if (object->get_activeSelf() != visible) object->SetActive(visible);
}

void ResetCells() {
    SetText(panel.pass, "Pass  --");
    SetText(panel.tech, "Tech  --");
    SetText(panel.crouch, "Crouch  --");
    SetText(panel.bl, "BL  --");
    SetText(panel.ss, "SS  --");
    SetText(panel.ebpm, "EBPM  --");
    SetText(panel.nps, "NPS  --");
    SetText(panel.njs, "NJS  --");
    SetText(panel.chains, "Chains  --");
    SetText(panel.sliders, "Sliders  --");
    SetText(panel.parity, "Parity  --");
    SetText(panel.map, "");

    SetColor(panel.pass, Grey);
    SetColor(panel.tech, Grey);
    SetColor(panel.crouch, Grey);
    SetColor(panel.bl, Grey);
    SetColor(panel.ss, Grey);
    SetColor(panel.ebpm, Grey);
    SetColor(panel.nps, Grey);
    SetColor(panel.njs, Grey);
    SetColor(panel.chains, Grey);
    SetColor(panel.sliders, Grey);
    SetColor(panel.parity, Grey);
}

void RenderLoading() {
    SetText(panel.title, "BEATMAP SCANNER");
    SetColor(panel.title, Cyan);
    SetText(panel.subtitle,
            fmt::format("{}  /  {}  /  loading...", currentCharacteristic, PrettyDifficulty(currentDifficulty)));
    SetColor(panel.subtitle, Yellow);
    ResetCells();
}

void Render(ScanResult const& result) {
    SetText(panel.subtitle,
            fmt::format("{}  /  {}", currentCharacteristic, PrettyDifficulty(currentDifficulty)));
    SetColor(panel.subtitle, (!result.remoteOk && !result.localOk) ? Grey : White);

    SetText(panel.pass, fmt::format("Pass  {}", FloatText(result.passRating)));
    SetColor(panel.pass, PassColor(result.passRating));

    SetText(panel.tech, fmt::format("Tech  {}", FloatText(result.techRating)));
    SetColor(panel.tech, TechColor(result.techRating));

    SetText(panel.crouch, fmt::format("Crouch  {}", IntText(result.crouchWalls)));
    if (result.crouchWalls) {
        SetColor(panel.crouch, *result.crouchWalls == 0 ? Green : (*result.crouchWalls <= 5 ? White : Yellow));
    } else {
        SetColor(panel.crouch, Grey);
    }

    SetText(panel.bl, fmt::format("BL  {}", StarText(result.blStars)));
    SetColor(panel.bl, result.blStars ? Cyan : Grey);

    SetText(panel.ss, fmt::format("SS  {}", StarText(result.ssStars)));
    SetColor(panel.ss, result.ssStars ? Yellow : Grey);

    SetText(panel.ebpm, fmt::format("EBPM  {}", FloatText(result.ebpm)));
    SetColor(panel.ebpm, White);

    SetText(panel.nps, fmt::format("NPS  {}", FloatText(result.nps)));
    SetColor(panel.nps, White);

    SetText(panel.njs, fmt::format("NJS  {}", OneDecimalText(result.njs)));
    SetColor(panel.njs, White);

    SetText(panel.chains, fmt::format("Chains  {}", IntText(result.chains)));
    SetColor(panel.chains, White);

    SetText(panel.sliders, fmt::format("Sliders  {}", IntText(result.sliders)));
    SetColor(panel.sliders, White);

    SetText(panel.parity, fmt::format("Parity  {}", IntText(result.parityErrors)));
    if (result.parityErrors) {
        SetColor(panel.parity, *result.parityErrors == 0 ? Green : (*result.parityErrors <= 5 ? White : Yellow));
    } else {
        SetColor(panel.parity, Grey);
    }

    SetText(panel.map, MapVersionText(result.mapVersion));
}

}  // namespace

void SetLevelDetailActive(bool value) {
    detailActive = value;
    UpdateVisibility();
}

void ShowLoading(std::string const& characteristic, std::string const& difficultyName) {
    currentCharacteristic = characteristic;
    currentDifficulty = difficultyName;

    lastResult.reset();
    loading = true;
    active = true;

    // This can fire during startup, before song select is built. Creating the
    // floating screen then captures font/material assets that the menu later
    // unloads (garbled or empty text). Wait until the detail view is active.
    if (!detailActive) return;
    if (!EnsurePanel()) return;

    ApplyCellVisibility();
    RenderLoading();
    UpdateVisibility();
}

void ApplyResult(ScanResult const& result) {
    lastResult = result;
    loading = false;

    if (!detailActive) return;
    if (!EnsurePanel()) return;

    ApplyCellVisibility();

    active = true;
    Render(result);

    UpdateVisibility();
}

void ApplySettings() {
    if (!Alive(panel.screen)) return;
    ApplyCellVisibility();
    ApplyMoveState();
    UpdateVisibility();
}

void Hide() {
    active = false;
    loading = false;
    UpdateVisibility();
}

void ShowIfHasData() {
    if (!active && !lastResult) return;
    if (!EnsurePanel()) return;

    active = true;
    ApplyCellVisibility();

    if (lastResult) {
        Render(*lastResult);
    } else if (loading) {
        RenderLoading();
    }

    UpdateVisibility();
}

void ResetPosition() {
    if (!EnsurePanel()) return;

    auto transform = panel.screen->get_transform();
    transform->set_position(DefaultPosition);
    transform->set_rotation(UnityEngine::Quaternion::Euler(345.0f, 25.0f, 359.0f));
    transform->set_localScale({kPanelScale, kPanelScale, kPanelScale});

    UpdatePositionTextFromScreen();
}

}  // namespace BeatmapScanner::UI
