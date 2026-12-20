#include "UI.hpp"

#include "Settings.hpp"

#include "bsml/shared/BSML-Lite.hpp"
#include "bsml/shared/BSML/Components/Backgroundable.hpp"
#include "bsml/shared/Helpers/getters.hpp"
#include "paper2_scotland2/shared/logger.hpp"
#include "HMUI/ImageView.hpp"
#include "TMPro/FontStyles.hpp"
#include "TMPro/TMP_FontAsset.hpp"
#include "TMPro/TextAlignmentOptions.hpp"
#include "UnityEngine/Camera.hpp"
#include "UnityEngine/GameObject.hpp"
#include "UnityEngine/BoxCollider.hpp"
#include "UnityEngine/Material.hpp"
#include "UnityEngine/MeshRenderer.hpp"
#include "UnityEngine/Object.hpp"
#include "UnityEngine/Quaternion.hpp"
#include "UnityEngine/RectTransform.hpp"
#include "UnityEngine/Resources.hpp"
#include "UnityEngine/Shader.hpp"
#include "UnityEngine/Sprite.hpp"
#include "UnityEngine/SpriteMeshType.hpp"
#include "UnityEngine/Texture2D.hpp"
#include "UnityEngine/TextureFormat.hpp"
#include "UnityEngine/Transform.hpp"
#include "UnityEngine/Vector3.hpp"
#include "UnityEngine/UI/Image.hpp"
#include "UnityEngine/UI/RectMask2D.hpp"

#include <algorithm>
#include <cmath>
#include <fmt/format.h>
#include <optional>

namespace BeatmapScanner::UI {
namespace {

constexpr auto Logger = Paper::ConstLoggerContext("BeatmapScanner");

struct Panel {
    BSML::FloatingScreen* screen = nullptr;
    UnityEngine::RectTransform* background = nullptr;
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
    HMUI::CurvedTextMeshPro* rating = nullptr;
    HMUI::CurvedTextMeshPro* linear = nullptr;
    HMUI::CurvedTextMeshPro* sps = nullptr;
    HMUI::CurvedTextMeshPro* swings = nullptr;
    UnityEngine::GameObject* pill = nullptr;
};

Panel panel;
bool active = false;
bool loading = false;
bool detailActive = false;
std::optional<ScanResult> lastResult;

// Unity objects can be destroyed while the C++ pointer stays non-null (the
// managed wrapper survives scene changes). Always check the native side before
// touching one; otherwise the panel renders into dead objects and shows
// garbled or empty text.
bool Alive(UnityEngine::Object* object) {
    return object != nullptr && UnityEngine::Object::IsNativeObjectAlive(object);
}

// The floating screen background is the game's RoundRect10 sprite. At the
// panel's scale those 10px corners read as very round, which fights the
// left-aligned rows. Rebuild the sprite with the same 9-slice geometry but a
// quarter of the corner radius, so the panel keeps soft corners that no longer
// look like a capsule. The border is read from the live sprite instead of being
// hard-coded, so this keeps working if BSML changes its background.
UnityEngine::Sprite* MakeSubtleCornerSprite(UnityEngine::Sprite* original) {
    if (!Alive(original)) return nullptr;

    UnityEngine::Vector4 border = original->get_border();
    float radius = std::max({border.x, border.y, border.z, border.w});
    if (radius < 1.0f) return nullptr;

    int r = static_cast<int>(std::lround(radius));
    int size = r * 2 + 2;

    auto texture = UnityEngine::Texture2D::New_ctor(size, size, UnityEngine::TextureFormat::RGBA32, false);
    if (!Alive(texture)) return nullptr;

    // White rounded rectangle with a one-pixel antialiased edge. The image
    // colour tints it, so only the alpha channel matters.
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float px = static_cast<float>(x) + 0.5f;
            float py = static_cast<float>(y) + 0.5f;
            float cx = std::clamp(px, static_cast<float>(r), static_cast<float>(size - r));
            float cy = std::clamp(py, static_cast<float>(r), static_cast<float>(size - r));
            float dx = px - cx;
            float dy = py - cy;
            float distance = std::sqrt(dx * dx + dy * dy);
            float alpha = std::clamp(static_cast<float>(r) + 0.5f - distance, 0.0f, 1.0f);
            texture->SetPixel(x, y, {1.0f, 1.0f, 1.0f, alpha});
        }
    }
    texture->Apply(false, false);

    // Same pixel radius as the source, but four times the pixels-per-unit, so
    // the sliced corners end up a quarter of their original on-screen size.
    auto created = UnityEngine::Sprite::Create(
        texture, {0.0f, 0.0f, static_cast<float>(size), static_cast<float>(size)}, {0.5f, 0.5f},
        original->get_pixelsPerUnit() * 4.0f, 0, UnityEngine::SpriteMeshType::FullRect,
        {static_cast<float>(r), static_cast<float>(r), static_cast<float>(r), static_cast<float>(r)}, false);
    return created.ptr();
}

void ClearPanelPointers() {
    panel = {};
}

// TMP renders a star only if the game font (or one of its fallbacks) contains
// the glyph; otherwise the panel falls back to a plain asterisk.

constexpr UnityEngine::Vector3 DefaultPosition{1.69f, 2.97f, 3.36f};
constexpr UnityEngine::Vector3 DefaultEuler{343.0f, 22.0f, 359.0f};
constexpr float kPanelScale = 0.03f;

// The floating screen keeps a fixed 40x48 root rect (the invisible grab/pose
// frame). The visible background and the rows are laid out inside it and shrink
// to fit whatever cells are enabled, so turning rows off never leaves a gap.
constexpr float kPanelWidth = 40.0f;
constexpr float kPanelCenterY = 2.75f;
constexpr float kCellHeight = 4.2f;
constexpr float kColumnX = 9.5f;
constexpr float kRowPitch = 4.8f;
constexpr float kTopPadding = 2.0f;
constexpr float kBottomPadding = 2.0f;
constexpr float kPillGap = 2.0f;

constexpr UnityEngine::Color White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr UnityEngine::Color Grey{0.72f, 0.74f, 0.78f, 1.0f};
constexpr UnityEngine::Color Yellow{1.0f, 0.82f, 0.24f, 1.0f};
constexpr UnityEngine::Color Magenta{1.0f, 0.35f, 0.85f, 1.0f};

// Map schemas are shown as their full version (e.g. V3.3.0) so an older
// revision of the same major format is visible at a glance.
std::string MapVersionText(std::string const& version) {
    if (version.empty()) return {};
    return "V" + version;
}

// V2 maps are the old format, V3 is the current one and V4 is the newest.
UnityEngine::Color MapVersionColor(std::string const& version) {
    if (version.empty()) return Grey;
    switch (version[0]) {
        case '2':
            return White;
        case '3':
            return Yellow;
        case '4':
            return Magenta;
        default:
            return Grey;
    }
}

// BeatLeader draws its star suffixes with the game's Teko font. The default
// BSML text font can lack the glyph, so use exactly the same font setup.
TMPro::TMP_FontAsset* gameFont = nullptr;
UnityEngine::Material* gameFontMaterial = nullptr;
bool gameFontResolved = false;

// A TMP text is only correct when its font asset and its material sample the
// same atlas texture. Finding the two independently (font by name, material by
// name) can pair a font with a material instance from a different asset set -
// TMP then looks glyph rectangles up in one atlas and samples another, which
// renders as tiny, scrambled and doubled characters.
bool AtlasMatches(TMPro::TMP_FontAsset* font, UnityEngine::Material* material) {
    if (!Alive(font) || !Alive(material)) return false;

    auto* atlas = font->get_atlasTexture().ptr();
    if (!Alive(atlas)) return true;  // nothing to compare against

    auto* texture = material->get_mainTexture().ptr();
    return !Alive(texture) || texture == atlas;
}

void ResolveGameFont(bool force = false) {
    if (!force && gameFontResolved && AtlasMatches(gameFont, gameFontMaterial)) return;

    gameFontResolved = true;
    gameFont = nullptr;
    gameFontMaterial = nullptr;

    // BSML resolves the game's UI font from a live menu text component (the
    // Solo button) and caches it behind an alive-checked pointer, so it always
    // belongs to the menu that is currently loaded.
    auto* font = BSML::Helpers::GetMainTextFont();
    if (!Alive(font)) return;

    // Use the font's own material. TMP owns that object and updates its atlas
    // texture when a dynamic atlas is rebuilt (other mods add glyphs to the
    // shared Teko font while the player browses), whereas a separately found
    // material asset keeps pointing at the old texture.
    auto* material = font->material.ptr();
    if (!Alive(material)) material = BSML::Helpers::GetMainUIFontMaterial();

    gameFont = font;
    gameFontMaterial = material;

    auto* atlas = font->get_atlasTexture().ptr();
    Logger.info("Font pair: font='{}' id={} material='{}' id={} atlas id={} match={}",
                static_cast<std::string>(font->get_name()), font->GetInstanceID(),
                Alive(material) ? static_cast<std::string>(material->get_name()) : std::string("<none>"),
                Alive(material) ? material->GetInstanceID() : -1, Alive(atlas) ? atlas->GetInstanceID() : -1,
                AtlasMatches(gameFont, gameFontMaterial));
}

void ApplyGameFont(HMUI::CurvedTextMeshPro* text) {
    if (!Alive(text)) return;
    ResolveGameFont();
    if (!Alive(gameFont) || !Alive(gameFontMaterial)) return;

    bool fontChanged = text->get_font().ptr() != gameFont;
    bool materialChanged = text->get_fontSharedMaterial().ptr() != gameFontMaterial;
    if (!fontChanged && !materialChanged) return;

    text->set_font(gameFont);
    text->set_fontSharedMaterial(gameFontMaterial);

    // The current mesh was built against the previous atlas; rebuild it so the
    // glyphs are sampled from the material we just assigned.
    text->SetAllDirty();
    text->ForceMeshUpdate(true, true);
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
    // Left-align so a value changing width never shifts the label; the columns
    // then keep a fixed left edge while scanning through songs.
    text->set_alignment(TMPro::TextAlignmentOptions::Left);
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

// BeatSaver stores its rating as a 0..1 fraction.
std::string PercentText(std::optional<float> value) {
    if (!value || !std::isfinite(*value)) return "--";
    return fmt::format("{:.1f}%", *value * 100.0f);
}

UnityEngine::Color PassColor(std::optional<float> value) {
    if (!value) return Grey;
    if (*value < 6.0f) return White;
    if (*value <= 9.0f) return Yellow;
    return Magenta;
}

UnityEngine::Color TechColor(std::optional<float> value) {
    if (!value) return Grey;
    if (*value < 5.0f) return White;
    if (*value <= 8.0f) return Yellow;
    return Magenta;
}

// SS and BL stars share the same scale; exactly 8.0 counts as magenta.
UnityEngine::Color StarColor(std::optional<float> value) {
    if (!value || !std::isfinite(*value)) return Grey;
    if (*value < 5.0f) return White;
    if (*value < 8.0f) return Yellow;
    return Magenta;
}

// Parity errors are benign up to 9; 10 or more is worth flagging.
UnityEngine::Color ParityColor(std::optional<int> value) {
    if (!value || *value < 0) return Grey;
    if (*value == 0) return White;
    if (*value < 10) return Yellow;
    return Magenta;
}

// Sliders and chains share the same density scale: light up when the count gets
// high enough to matter.
UnityEngine::Color CountColor(std::optional<int> value) {
    if (!value || *value < 0) return Grey;
    if (*value < 50) return White;
    if (*value < 100) return Yellow;
    return Magenta;
}

// BeatSaver rating is a 0..1 score shown as a percentage. The colour scale is
// deliberately different from the BeatLeader star thresholds.
UnityEngine::Color RatingColor(std::optional<float> value) {
    if (!value || !std::isfinite(*value)) return Grey;
    float percent = *value * 100.0f;
    if (percent > 90.0f) return Magenta;
    if (percent >= 85.0f) return Yellow;
    return White;
}

UnityEngine::Color NpsColor(std::optional<float> value) {
    if (!value || !std::isfinite(*value)) return Grey;
    if (*value < 6.0f) return White;
    if (*value <= 8.0f) return Yellow;
    return Magenta;
}

UnityEngine::Color NjsColor(std::optional<float> value) {
    if (!value || !std::isfinite(*value)) return Grey;
    if (*value < 18.0f) return White;
    if (*value <= 21.0f) return Yellow;
    return Magenta;
}

void ResetCells();
void LayoutCells();

constexpr float kPillWidth = 14.0f;
constexpr float kPillHeight = 2.4f;

// The menu pointer can only reach so far, so a panel pushed far enough away
// can no longer be grabbed. The default pose is the furthest the panel may go;
// it can still be pulled closer or moved around on that sphere.

// Replaces BSML's invisible side handle with a visible pill underneath the
// panel (like the gesture bar on a phone) that can be grabbed to move it.
void SetupHandlePill(BSML::FloatingScreen* screen) {
    if (!Alive(screen)) return;

    // The screen clips children to its rect by default; remove the mask so the
    // pill's glow is not cut off at the panel edge.
    if (auto mask = screen->get_transform()->GetComponentInChildren<UnityEngine::UI::RectMask2D*>()) {
        UnityEngine::Object::Destroy(mask);
    }

    // Invisible grab collider, stretched onto the pill. Its position follows the
    // panel height in LayoutCells().
    if (Alive(screen->handle)) {
        auto handleTransform = screen->handle->get_transform();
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

    auto pillBackground = pillObject->AddComponent<BSML::Backgroundable*>();
    pillBackground->ApplyBackground("round-rect-panel");

    // The round-rect template is a dark menu panel: it keeps a theme color
    // source and a dark material that override set_color. Drop both so the
    // pill is really white instead of inheriting the panel look.
    if (auto image = pillBackground->background; Alive(image)) {
        image->set_useScriptableObjectColors(false);
        image->set_material(nullptr);
        image->set_gradient(false);
        image->set_color(White);
        image->set_color0(White);
        image->set_color1(White);

        auto* material = image->get_material().ptr();
        auto* shader = Alive(material) ? material->get_shader().ptr() : nullptr;
        auto* sprite = image->get_sprite().ptr();
        Logger.info("Pill image: sprite='{}' material='{}' shader='{}'",
                    Alive(sprite) ? static_cast<std::string>(sprite->get_name()) : std::string("<none>"),
                    Alive(material) ? static_cast<std::string>(material->get_name()) : std::string("<none>"),
                    Alive(shader) ? static_cast<std::string>(shader->get_name()) : std::string("<none>"));
    }
    pillBackground->ApplyAlpha(0.6f);

    // BSML's handle is a glowing cube sitting over the pill; hide its mesh so
    // it cannot darken the pill. The cube's collider still handles grabbing.
    if (Alive(screen->handle)) {
        if (auto renderer = screen->handle->GetComponent<UnityEngine::MeshRenderer*>()) {
            renderer->set_enabled(false);
        }
    }

    auto rect = reinterpret_cast<UnityEngine::RectTransform*>(pillBackground->get_transform().ptr());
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

// Pulls the panel back towards the player when it is released beyond the
// default pose. The limit is relative to the default pose, so it adapts to the
// player's height and to where the menu camera sits.
void ClampPanelDistance() {
    if (!Alive(panel.screen)) return;

    auto* camera = UnityEngine::Camera::get_main().ptr();
    if (!Alive(camera)) return;

    auto cameraPosition = camera->get_transform()->get_position();
    auto position = panel.screen->get_transform()->get_position();
    float defaultDistance = UnityEngine::Vector3::Distance(cameraPosition, DefaultPosition);
    float maxDistance = defaultDistance;
    float distance = UnityEngine::Vector3::Distance(cameraPosition, position);

    if (distance <= maxDistance || distance <= 0.001f) {
        Logger.info("Panel distance {:.2f} (default {:.2f}, max {:.2f})", distance, defaultDistance, maxDistance);
        return;
    }

    auto direction = UnityEngine::Vector3::op_Subtraction(position, cameraPosition).get_normalized();
    auto clamped = UnityEngine::Vector3::op_Addition(
        cameraPosition, UnityEngine::Vector3::op_Multiply(direction, static_cast<float>(maxDistance)));
    panel.screen->get_transform()->set_position(clamped);
    Logger.info("Panel distance {:.2f} clamped to {:.2f} (default {:.2f}, max {:.2f})", distance, maxDistance,
                defaultDistance, maxDistance);
}

void ApplyFontToAll() {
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
    ApplyGameFont(panel.rating);
    ApplyGameFont(panel.linear);
    ApplyGameFont(panel.sps);
    ApplyGameFont(panel.swings);
}

bool PanelAlive() {
    return Alive(panel.screen) && Alive(panel.pass) &&
           Alive(panel.tech) && Alive(panel.crouch) && Alive(panel.bl) && Alive(panel.ss) && Alive(panel.ebpm) &&
           Alive(panel.nps) && Alive(panel.njs) && Alive(panel.chains) && Alive(panel.sliders) && Alive(panel.parity) &&
           Alive(panel.map) && Alive(panel.rating) && Alive(panel.linear) && Alive(panel.sps) && Alive(panel.swings);
}

void CreatePanel() {
    if (Alive(panel.screen)) {
        if (PanelAlive()) return;
        // A previous screen survived but lost its children; drop it so it can
        // not linger behind the new panel.
        UnityEngine::Object::Destroy(panel.screen->get_gameObject());
    }

    ClearPanelPointers();

    // FloatingScreen defaults to localScale 0.02; 0.03 makes the panel ~1.2m
    // wide so it stays readable from the default 2.9m distance. The pose can be
    // changed by dragging the handle and is kept for the session.
    panel.screen = BSML::Lite::CreateFloatingScreen({40.0f, 48.0f}, DefaultPosition, DefaultEuler, 0.0f, true, true);
    if (!Alive(panel.screen)) {
        ClearPanelPointers();
        return;
    }
    panel.screen->get_gameObject()->set_name("BeatmapScannerPanel");
    panel.screen->get_transform()->set_localScale({kPanelScale, kPanelScale, kPanelScale});

    // BSML creates the floating screen with a fully opaque fog background; the
    // rest of the menu UI is translucent, so use 50% to match it. The visible
    // background is sized by LayoutCells() to fit the enabled rows.
    if (auto backgroundTransform = panel.screen->get_transform()->Find("bg")) {
        if (auto background = backgroundTransform->GetComponent<HMUI::ImageView*>()) {
            auto color = background->get_color();
            color.a = 0.5f;
            background->set_color(color);

            // Swap the very round 9-slice corners for a quarter-radius version.
            auto source = background->get_sprite().ptr();
            auto originalType = background->get_type();
            if (auto subtle = MakeSubtleCornerSprite(source)) {
                background->set_sprite(subtle);
                background->set_type(UnityEngine::UI::Image::Type::Sliced);
                auto border = source->get_border();
                Logger.info("Panel bg: sprite='{}' type={} border=({},{},{},{}) ppu={} -> radius {}px ppu={}",
                            static_cast<std::string>(source->get_name()), static_cast<int>(originalType), border.x,
                            border.y, border.z, border.w, source->get_pixelsPerUnit(),
                            static_cast<int>(std::lround(std::max({border.x, border.y, border.z, border.w}))),
                            source->get_pixelsPerUnit() * 4.0f);
            }
        }

        if (auto backgroundRect = backgroundTransform->GetComponent<UnityEngine::RectTransform*>()) {
            backgroundRect->set_anchorMin({0.5f, 0.5f});
            backgroundRect->set_anchorMax({0.5f, 0.5f});
            backgroundRect->set_sizeDelta({kPanelWidth, 38.0f});
            backgroundRect->set_anchoredPosition({0.0f, kPanelCenterY});
            panel.background = backgroundRect;
        }
    }

    // Survive menu reloads so the handle position is kept between songs.
    UnityEngine::Object::DontDestroyOnLoad(panel.screen);

    SetupHandlePill(panel.screen);
    ApplyMoveState();

    // Stop the panel being parked out of arm's reach.
    panel.screen->HandleReleased += [](BSML::FloatingScreen*, BSML::FloatingScreenHandleEventArgs const&) {
        ClampPanelDistance();
    };

    auto transform = panel.screen->get_transform();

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

    // 3.6 rather than 4.0: "Rating  100.0%" is the widest value and sat right
    // on the cell edge at full size, so TMP wrapped it to two lines.
    panel.rating = MakeText(transform, -9.5f, -18.0f, 18.0f, 4.2f, 3.6f);
    panel.linear = MakeText(transform, 9.5f, -18.0f, 18.0f, 4.2f, 3.6f);
    SetColor(panel.rating, Grey);
    SetColor(panel.linear, Grey);

    panel.sps = MakeText(transform, -9.5f, -22.8f, 18.0f, 4.2f, 4.0f);
    panel.swings = MakeText(transform, 9.5f, -22.8f, 18.0f, 4.2f, 4.0f);
    SetColor(panel.sps, Grey);
    SetColor(panel.swings, Grey);

    ResetCells();
    LayoutCells();
}

// Recreates the panel after a scene change destroyed it. The font pair is
// re-validated (not blindly re-picked) because the game unloads and rebuilds
// the menu font atlas while the player browses.
bool EnsurePanel() {
    if (!PanelAlive()) {
        CreatePanel();
        if (!Alive(panel.screen)) return false;
    }
    ResolveGameFont();
    ApplyFontToAll();
    return true;
}

// Lays the enabled cells out as a compact two-column grid. Turning a cell off
// closes the gap instead of leaving an empty slot, and the background, pill and
// handle move with the resulting height.
void LayoutCells() {
    if (!Alive(panel.screen)) return;
    auto& config = getScannerConfig();

    struct Entry {
        HMUI::CurvedTextMeshPro* text;
        bool show;
    };

    Entry entries[] = {
        {panel.pass, config.showPass.GetValue()},
        {panel.tech, config.showTech.GetValue()},
        {panel.ss, config.showSs.GetValue()},
        {panel.bl, config.showBl.GetValue()},
        {panel.crouch, config.showCrouch.GetValue()},
        {panel.ebpm, config.showEbpm.GetValue()},
        {panel.nps, config.showNps.GetValue()},
        {panel.njs, config.showNjs.GetValue()},
        {panel.chains, config.showChains.GetValue()},
        {panel.sliders, config.showSliders.GetValue()},
        {panel.parity, config.showParity.GetValue()},
        {panel.map, config.showMap.GetValue()},
        {panel.rating, config.showRating.GetValue()},
        {panel.linear, config.showLinear.GetValue()},
        {panel.sps, config.showSps.GetValue()},
        {panel.swings, config.showSwings.GetValue()},
    };

    HMUI::CurvedTextMeshPro* visible[sizeof(entries) / sizeof(entries[0])];
    int count = 0;
    for (auto const& entry : entries) {
        bool show = entry.show && Alive(entry.text);
        if (Alive(entry.text)) entry.text->get_gameObject()->SetActive(show);
        if (show) visible[count++] = entry.text;
    }

    int rows = (count + 1) / 2;

    // Height of the visible block. The block is centred on the pose so shrinking
    // the panel does not make it drift away from where the player put it.
    float rowsSpan = rows > 0 ? (rows - 1) * kRowPitch + kCellHeight : 0.0f;
    float contentHeight = kTopPadding + rowsSpan + kBottomPadding;

    float bgTop = kPanelCenterY + contentHeight / 2.0f;
    float bgBottom = kPanelCenterY - contentHeight / 2.0f;

    float firstRowY = bgTop - kTopPadding - kCellHeight / 2.0f;

    if (Alive(panel.background)) {
        panel.background->set_sizeDelta({kPanelWidth, contentHeight});
        panel.background->set_anchoredPosition({0.0f, kPanelCenterY});
    }

    for (int i = 0; i < count; ++i) {
        int row = i / 2;
        float x = (i % 2 == 0) ? -kColumnX : kColumnX;
        float y = firstRowY - row * kRowPitch;
        if (auto rect = visible[i]->get_rectTransform().ptr()) rect->set_anchoredPosition({x, y});
    }

    float pillY = bgBottom - kPillGap;
    if (Alive(panel.pill)) {
        auto rect = reinterpret_cast<UnityEngine::RectTransform*>(panel.pill->get_transform().ptr());
        if (Alive(rect)) rect->set_anchoredPosition({0.0f, pillY});
    }
    if (Alive(panel.screen->handle)) {
        panel.screen->handle->get_transform()->set_localPosition({0.0f, pillY, 0.0f});
    }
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
    SetColor(panel.map, Grey);
    SetText(panel.rating, "Rating  --");
    SetText(panel.linear, "Linear  --");
    SetText(panel.sps, "SPS  --");
    SetText(panel.swings, "Swings  --");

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
    SetColor(panel.rating, Grey);
    SetColor(panel.linear, Grey);
    SetColor(panel.sps, Grey);
    SetColor(panel.swings, Grey);
}

void RenderLoading() {
    ResetCells();
}

void Render(ScanResult const& result) {
    SetText(panel.pass, fmt::format("Pass  {}", FloatText(result.passRating)));
    SetColor(panel.pass, PassColor(result.passRating));

    SetText(panel.tech, fmt::format("Tech  {}", FloatText(result.techRating)));
    SetColor(panel.tech, TechColor(result.techRating));

    SetText(panel.crouch, fmt::format("Crouch  {}", IntText(result.crouchWalls)));
    if (result.crouchWalls) {
        int crouch = *result.crouchWalls;
        SetColor(panel.crouch, crouch <= 0 ? White : (crouch < 10 ? Yellow : Magenta));
    } else {
        SetColor(panel.crouch, Grey);
    }

    SetText(panel.bl, fmt::format("BL  {}", StarText(result.blStars)));
    SetColor(panel.bl, StarColor(result.blStars));

    SetText(panel.ss, fmt::format("SS  {}", StarText(result.ssStars)));
    SetColor(panel.ss, StarColor(result.ssStars));

    SetText(panel.ebpm, fmt::format("EBPM  {}", FloatText(result.ebpm)));
    SetColor(panel.ebpm, White);

    SetText(panel.nps, fmt::format("NPS  {}", FloatText(result.nps)));
    SetColor(panel.nps, NpsColor(result.nps));

    SetText(panel.njs, fmt::format("NJS  {}", OneDecimalText(result.njs)));
    SetColor(panel.njs, NjsColor(result.njs));

    SetText(panel.chains, fmt::format("Chains  {}", IntText(result.chains)));
    SetColor(panel.chains, CountColor(result.chains));

    SetText(panel.sliders, fmt::format("Sliders  {}", IntText(result.sliders)));
    SetColor(panel.sliders, CountColor(result.sliders));

    SetText(panel.parity, fmt::format("Parity  {}", IntText(result.parityErrors)));
    SetColor(panel.parity, ParityColor(result.parityErrors));

    SetText(panel.map, MapVersionText(result.mapVersion));
    SetColor(panel.map, MapVersionColor(result.mapVersion));

    SetText(panel.rating, fmt::format("Rating  {}", PercentText(result.bsRating)));
    SetColor(panel.rating, RatingColor(result.bsRating));

    // Linearity stays white for now; it needs a threshold pass after testing.
    SetText(panel.linear, fmt::format("Linear  {}", FloatText(result.linearity)));
    SetColor(panel.linear, result.linearity ? White : Grey);

    SetText(panel.sps, fmt::format("SPS  {}", FloatText(result.sps)));
    SetColor(panel.sps, result.sps ? White : Grey);

    SetText(panel.swings, fmt::format("Swings  {}", IntText(result.swings)));
    SetColor(panel.swings, result.swings ? White : Grey);
}

}  // namespace

void SetLevelDetailActive(bool value) {
    detailActive = value;
    UpdateVisibility();
}

void ShowLoading() {
    lastResult.reset();
    loading = true;
    active = true;

    // This can fire during startup, before song select is built. Creating the
    // floating screen then captures font/material assets that the menu later
    // unloads (garbled or empty text). Wait until the detail view is active.
    if (!detailActive) return;
    if (!EnsurePanel()) return;

    LayoutCells();
    RenderLoading();
    UpdateVisibility();
}

void ApplyResult(ScanResult const& result) {
    lastResult = result;
    loading = false;

    if (!detailActive) return;
    if (!EnsurePanel()) return;

    LayoutCells();

    active = true;
    Render(result);

    UpdateVisibility();
}

void ApplySettings() {
    if (!Alive(panel.screen)) return;
    LayoutCells();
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
    LayoutCells();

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
    transform->set_rotation(UnityEngine::Quaternion::Euler(DefaultEuler.x, DefaultEuler.y, DefaultEuler.z));
    transform->set_localScale({kPanelScale, kPanelScale, kPanelScale});
}

}  // namespace BeatmapScanner::UI
