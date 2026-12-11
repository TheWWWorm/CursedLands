#pragma once
// Layout rules and small state machines of ArenaPveScreen (game/src/ui/arena_pve_screen.gd),
// one logical canvas that scales as a whole, in the same numbers Godot uses.
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace ei::arena::ui {
struct Box { double x = 0, y = 0, w = 0, h = 0; double right() const { return x + w; } double bottom() const { return y + h; } };

// _layout_hud: the logical canvas; type, targets, portraits and spacing scale together.
inline double hudScale(double width, double height) { return std::max(1.0, std::min(width / 1440.0, height / 900.0)); }

// The field's health marker, in HUD pixels round its anchor (the head top raised 10 px): the rank stars on top, the
// hit points' number on a baseline 8 above the 54 x 6 bar (ArenaField.health_marker_rect, SEIArenaHealth::OnPaint).
constexpr double MarkerRaise = 10, MarkerBarWidth = 54, MarkerBarHeight = 6, MarkerNumberBaseline = 8;
constexpr double MarkerStarTop = 38, MarkerStarSize = 12, MarkerStarStep = 14, MarkerHitMargin = 2;
inline int markerStars(int rank) { return rank < 0 ? 0 : std::clamp(rank + 1, 1, 3); }
// What the field overlay draws over a shown body: a living one its marker (bar, number, stars, corners, item badge)
// and its flying hit numbers; a corpse its flying numbers only, as Godot's separate ArenaHitNumbers pass keeps a
// visible model after death (AUD-eb57673: the lethal hit's number was dropped with the marker).
struct OverlayParts { bool marker = false, numbers = false; };
inline OverlayParts overlayParts(bool shown, bool alive, double hp) {
    const bool living = shown && alive && hp > 0;
    return {living, shown};
}
// CL-215: the marker takes a click before any body only on what it draws. Its whole 58 x 44 frame used to: zoomed out,
// a creature (about 24 x 20 px at 1280 x 720) standing behind one in front lay wholly inside that frame, beside the
// drawn number and stars, and every click on it selected the front one.
inline bool markerHit(double dx, double dy, double numberWidth, double numberHeight, int stars) {
    const double m = MarkerHitMargin;
    const auto in = [&](double x0, double y0, double x1, double y1) { return dx >= x0 - m && dx < x1 + m && dy >= y0 - m && dy < y1 + m; };
    if (in(-MarkerBarWidth * 0.5, -MarkerBarHeight * 0.5, MarkerBarWidth * 0.5, MarkerBarHeight * 0.5)) return true;
    if (in(-numberWidth * 0.5, -MarkerNumberBaseline - numberHeight, numberWidth * 0.5, -MarkerNumberBaseline)) return true;
    const double starsWide = stars > 0 ? stars * MarkerStarStep - (MarkerStarStep - MarkerStarSize) : 0;
    return stars > 0 && in(-starsWide * 0.5, -MarkerStarTop, starsWide * 0.5, -MarkerStarTop + MarkerStarSize);
}

// ArenaPveField.battle_screen_rect, in physical pixels: the camera's stable frame.
inline Box battleScreenRect(double width, double height, double k) {
    const double left = std::min(252.0 * k, width * 0.22), right = std::min(188.0 * k, width * 0.17);
    const double top = std::min(80.0 * k, height * 0.22), bottom = std::min(58.0 * k, height * 0.12);
    return {left, top, std::max(100.0, width - left - right), std::max(100.0, height - top - bottom)};
}

// Top row, from the right edge: Menu (-104..-16), the round badge, the purse and actions.
constexpr int TrainingCost = 5, TrainingXp = 5;
constexpr double MenuWidth = 88, MenuHeight = 44, MenuRight = 16, MenuTop = 16;
constexpr double ToggleTop = 68, ToggleHeight = 40;
inline double roundPanelWidth(double minimum) { return std::max(160.0, minimum); }
inline double roundPanelLeft(double hudWidth, double minimum) { return hudWidth - 116.0 - roundPanelWidth(minimum); }
inline double roundPanelBottom(double minimum) { return 16.0 + std::max(44.0, minimum); }
inline double actionsWidth(double minimum) { return std::max(196.0, minimum); }
inline double actionsLeft(double roundLeft, double minimum) { return roundLeft - actionsWidth(minimum) - 16.0; }
constexpr double ActionsTop = 18;

// _shop_panel: 24..min(960, actions - 16); offers share what the two round tools leave.
constexpr double ShopLeft = 24, ShopTop = 12, ToolWidth = 80, ToolHeight = 74, ToolGap = 6, ShopToolGap = 12, OfferGap = 8;
constexpr double OfferMinWidth = 112, OfferHeight = 144, HoverTitleHeight = 42;
// The panel's height: the two tools stacked, taller than an offer.
constexpr double ShopHeight = ToolHeight * 2 + ToolGap;
inline double shopRight(double actionsX) { return std::min(960.0, actionsX - 16.0); }
inline double offerWidth(double shopWidth, int count) {
    const int n = std::max(1, count);
    return std::max(OfferMinWidth, std::floor((shopWidth - ToolWidth - ShopToolGap - OfferGap * (n - 1)) / n));
}
// The shop's room on a HUD of this logical width: from ShopLeft to 16 before the purse, which sits left of the badge
// (174) and Menu (116) in its 196 column.
inline double shopWidth(double hudWidth) { return shopRight(hudWidth - 116 - 174 - 196 - 16) - ShopLeft; }
inline double shopNaturalWidth(double offer, int count) {
    const int n = std::max(1, count);
    return offer * n + OfferGap * (n - 1) + ShopToolGap + ToolWidth;
}
// CL-229: six offers at their minimum need 804; a HUD under about 1346 wide (a 1280x720 window) leaves less, and
// the refresh and level tools ran under the purse and Ready. The whole shop then draws smaller to fit its room.
inline double shopScale(double shopWidth, int count) {
    const double natural = shopNaturalWidth(offerWidth(shopWidth, count), count);
    return natural > shopWidth ? shopWidth / natural : 1.0;
}
// One fixed place through the entire round (CL-75), just below the shop with a little padding (CL-197, owner
// 2026-11-21: Godot lifts it to 24 without the shop; the port keeps it still). A hovered offer's name draws over it.
constexpr double SidebarLeft = 16, SidebarWidth = 262, SidebarPadding = 16, SidebarTop = ShopTop + ShopHeight + SidebarPadding;

// _bench_panel and _fit_reserve_slots: every reserve fits; a slot is never wider than an offer.
constexpr double BenchLeft = 24, BenchRight = 220, BenchBottom = 44, SlotHeight = 120, SlotMinWidth = 96, SlotGap = 8;
inline double reserveSlotWidth(double benchRowWidth, int slots, double offer) {
    const int n = std::max(1, slots);
    return std::min(offer, std::floor((benchRowWidth - SlotGap * (n - 1)) / n));
}
// The bust sits at the bottom right, beneath the reserve strip.
constexpr double PortraitWidth = 360, PortraitHeight = 200;

// _layout_standings: below the round badge, leaving the bust's corner clear.
inline double standingsWidth(bool expanded) { return expanded ? 240.0 : 164.0; }
inline Box standingsBox(double hudWidth, double hudHeight, double badgeBottom, bool expanded, double contentHeight) {
    const double width = standingsWidth(expanded), top = badgeBottom + 12.0;
    return {hudWidth - 16.0 - width, top, width, std::min(contentHeight, std::max(120.0, hudHeight - 240.0 - top))};
}

// _layout_inspector. The rail's three shapes: creature details at the right edge
// under the badge; alliance or company details beside the bust.
inline Box railBox(double hudWidth, double hudHeight, bool companyDetails, bool creatureDetails, double badgeBottom,
                   double benchBarTop, double portraitTop, double contentHeight) {
    const double width = companyDetails ? 400.0 : 320.0;
    double right = companyDetails ? 216.0 : 16.0;
    if (creatureDetails) right = 16.0;
    else if (companyDetails) right = std::max(right, PortraitWidth + 8.0);
    const double top = creatureDetails ? badgeBottom + 12.0 : 174.0;
    double bottom = hudHeight - 24.0;
    if (creatureDetails) bottom = std::min(std::min(bottom, benchBarTop - 8.0), portraitTop - 8.0);
    else if (!companyDetails) bottom = std::min(std::min(bottom, benchBarTop - 8.0), portraitTop - 8.0);
    const double maximum = std::max(120.0, bottom - top);
    return {hudWidth - right - width, top, width, std::clamp(contentHeight + 20.0, 80.0, maximum)};
}

// CL-585: the standings give way only to a rail in their column: the creature details and a hover's help stand at
// the right edge over them; the company details (the level button's hover) stand beside the bust and leave them in
// view. Godot hid them under any rail, so hovering the level button emptied the corner.
inline bool railCoversStandings(double hudWidth, double hudHeight, bool companyDetails, bool creatureDetails, bool expanded) {
    const Box rail = railBox(hudWidth, hudHeight, companyDetails, creatureDetails, 0, hudHeight, hudHeight, 0);
    const Box list = standingsBox(hudWidth, hudHeight, 0, expanded, 0);
    return rail.x < list.right() && list.x < rail.right();
}

// _layout_outcome: a camp reward is centred; the round and game results stay under the badge.
inline Box outcomeBox(const std::string& stage, double hudWidth, double hudHeight, double contentHeight) {
    const double width = std::min(stage == "reward" ? 900.0 : stage == "result" ? 248.0 : 292.0, hudWidth - 48.0);
    if (stage == "reward") return {(hudWidth - width) / 2, (hudHeight - contentHeight) / 2, width, contentHeight};
    return {hudWidth - width - 16.0, std::min(158.0, hudHeight - contentHeight - 120.0), width, contentHeight};
}

// _layout_landing: never wider than 940 and scaled down rather than clipped.
struct LandingFit { double width = 0, scale = 1, portraitHeight = 220; };
inline LandingFit landingFit(double layerWidth, double layerHeight, double panelHeightWithoutPortrait) {
    const double availableX = std::max(1.0, layerWidth - 48.0), availableY = std::max(1.0, layerHeight - 24.0);
    LandingFit fit;
    fit.portraitHeight = std::clamp(availableY - panelHeightWithoutPortrait, 112.0, 220.0);
    fit.width = std::min(940.0, availableX);
    const double height = panelHeightWithoutPortrait + fit.portraitHeight;
    fit.scale = std::min(1.0, std::min(availableX / fit.width, availableY / std::max(1.0, height)));
    return fit;
}

// ArenaWinterTerrain.DeploymentFire as drawn tongues: ArenaRun.DEPLOY's far edge, x 30.5,
// y 20..44, 0.2 short of each end. Index and time give each its place and flicker.
// ArenaWinterTerrain.set_deployment_guide: FireWall 0x2010 along DEPLOY's far edge, on the original atlas.
struct DeployGuide {
    static constexpr double X = 30.5, CentreY = 32, HalfY = 11.8, Z = 0.01, Size = 0.46;
    static constexpr int MaxParticles = 256, EmitEvery = 2, PrewarmTicks = 16;
    static constexpr double Rise = 0, Damping = 0.97;
    // Godot writes the colour through; this renderer's filmic curve runs a saturated orange into yellow,
    // so the flame goes in with that curve undone at the flame's level (read from the pair at 2560 x 1440).
    static constexpr float TintR = 1.5f, TintG = 0.45f, TintB = 0.2f;
    // DeploymentFire's rooted shader, on a particle's half extent: upright, foot on the snow.
    static double halfWidth(double size) { return size * 0.65; }
    static double height(double size) { return size * 2.2; }
    static double centreLift(double size) { return size * 1.1 + 0.015; }
    static double phase(double x, double godotZ) { return x * 3.7 + godotZ * 7.1; }
};

// ArenaTooltips: pointer + (18, 24), flipped above near the bottom, kept 12 inside.
inline Box tooltipBox(double pointerX, double pointerY, double measuredTextWidth, double height, bool hasIcon, double hudWidth, double hudHeight) {
    const double width = std::min(hasIcon ? 350.0 : 310.0, std::max(80.0, measuredTextWidth + 24.0));
    double x = pointerX + 18.0, y = pointerY + 24.0;
    if (y + height > hudHeight - 12.0) y = pointerY - height - 16.0;
    x = std::clamp(x, 12.0, std::max(12.0, hudWidth - width - 12.0));
    y = std::clamp(y, 12.0, std::max(12.0, hudHeight - height - 12.0));
    return {x, y, width, height};
}

// _process: the round banner, centred between the panels.
inline double bannerWidth(double hudWidth) { return std::max(240.0, std::min(460.0, hudWidth - 580.0)); }
inline double bannerTop(bool shopOpen) { return shopOpen ? 204.0 : 28.0; }

// The overview's camera frame sits under this bar.
constexpr double OverviewBarLeft = 24, OverviewBarTop = 16, OverviewBarGap = 16;

// _hover_inspector: 0.25 s before details open; 0.22 s (0.8 s from an alliance) before they close.
// Hovering the rail itself holds it. A pinned alliance stays until cancelled.
class HoverTracker {
public:
    std::string key, dismissed, shown;
    double wait = 0, missing = 0;
    bool pinned = false;
    // Returns true when `shown` changed.
    bool update(double dt, const std::string& hovered, bool overRail) {
        const std::string before = shown;
        if (overRail && !shown.empty()) { missing = 0; return false; }
        if (pinned) return false;
        if (hovered != dismissed) dismissed.clear();
        if (!hovered.empty() && hovered == dismissed) return before != shown;
        if (hovered.empty()) {
            missing += dt;
            if (missing > (key.rfind("alliance:", 0) == 0 ? 0.8 : 0.22)) { key.clear(); shown.clear(); wait = 0; }
            return before != shown;
        }
        missing = 0;
        if (hovered != key) { key = hovered; wait = 0; shown.clear(); }
        wait += dt;
        if (wait >= 0.25 && shown.empty()) shown = key;
        return before != shown;
    }
    void pin(const std::string& value) { pinned = true; key = shown = value; missing = wait = 0; }
    void clear(bool dismiss = false) {
        if (dismiss) dismissed = key;
        key.clear(); shown.clear(); wait = missing = 0; pinned = false;
    }
};

// ArenaTooltips: a hint appears after 350 ms over the same control; pressing restarts it.
class TooltipTimer {
public:
    std::string key;
    double since = 0;
    bool update(double dt, const std::string& hovered, bool pressed) {
        if (hovered != key || pressed) { key = hovered; since = 0; return false; }
        since += dt;
        return !hovered.empty() && since >= 0.35;
    }
};

// ArenaRoundBanner.update_round. Text is the caller's; this owns the timing.
struct BannerEvent { std::string kind; int result = -2; int healthLost = 0; double duration = 0; };
class RoundBanner {
public:
    BannerEvent current, pending;
    double age = 0;
    bool hasPending = false, visible = false;
    double opacity = 1;
    std::string shownKey;
    void reset() { *this = RoundBanner(); }
    // winner: -1 draw, 0 win, 1 loss. resolved: this round's result is known.
    void update(int wave, const std::string& stage, bool resolved, int winner, int healthLost, double dt, bool covered) {
        age += std::max(0.0, dt);
        const std::string kind = resolved ? "result" : stage;
        const std::string key = std::to_string(wave) + ":" + kind;
        if (key != shownKey) {
            shownKey = key;
            BannerEvent event;
            event.kind = kind; event.duration = 2.6;
            if (resolved) { event.result = winner; event.duration = 2.0; event.healthLost = healthLost; }
            else if (kind == "fight") event.duration = 1.0;
            else if (kind != "prepare") event.duration = 0.0;
            // A short opening battle must not replace the start title on the same frame.
            if (resolved && current.kind == "fight" && age < 1.0) { pending = event; hasPending = true; }
            else { hasPending = false; present(event); }
        }
        if (hasPending && age >= 1.0) { present(pending); hasPending = false; }
        visible = !covered && age < current.duration;
        opacity = std::clamp((current.duration - age) / 0.25, 0.0, 1.0);
    }
private:
    void present(const BannerEvent& event) { current = event; age = 0; }
};

// ArenaUnitInfo._series: the current rank in bold among the three.
inline std::string series(const std::vector<std::string>& parts, int rank) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += "/";
        out += int(i) == rank ? "<b>" + parts[i] + "</>" : parts[i];
    }
    return out;
}
// ArenaUnitInfo._armor_base: a group's common value; other types are named beside it.
inline int armorBase(double a, double b, double c) {
    const int x = int(std::lround(a)), y = int(std::lround(b)), z = int(std::lround(c));
    if (x == y || x == z) return x;
    if (y == z) return y;
    return std::min(x, std::min(y, z));
}
// ArenaUnitInfo._number: whole values without decimals, else one decimal.
inline std::string number(double value) {
    if (std::abs(value - std::round(value)) < 1e-5) return std::to_string(int(std::lround(value)));
    char text[32]; std::snprintf(text, sizeof text, "%.1f", value); return text;
}
// ArenaCreatureCard.cost_accent as 0xRRGGBB: colour helps scan the price bands.
inline unsigned costAccent(int price) {
    if (price <= 1) return 0xf0eadc;
    if (price == 2) return 0xa6d5b0;
    if (price == 3) return 0x8fc8ee;
    if (price == 4) return 0xc9afe6;
    return 0xd6b66f;
}
// ArenaItemTray.limit_height: whole rows, the stash control never cuts a picture.
constexpr double TraySize = 40, TargetSize = 34, BadgeSize = 28, TrayGap = 4;
constexpr int TrayColumns = 4;
inline int trayVisibleRows(double available, int items) {
    const int rows = std::max(1, int(std::ceil(double(items) / TrayColumns)));
    return std::clamp(int(std::floor((available + TrayGap) / (TraySize + TrayGap))), 1, rows);
}

// ArenaCommanders.skins: a character's appearances, the first its own.
inline std::vector<std::string> commanderSkins(const std::string& who) {
    if (who == "hero") return {"hero", "hero:jun"};
    if (who == "lia_hero") return {"lia_hero", "lia_hero:unmasked", "lia_hero:wrapped"};
    return {who};
}

// ArenaMatch.placement_point: the point, else the nearest clear place around it, ring by ring.
template <class Clear>
inline bool placementPoint(double x, double y, Clear clear, double& outX, double& outY, double reach = 1.5) {
    if (clear(x, y)) { outX = x; outY = y; return true; }
    for (int ring = 1; ring < 7; ++ring) {
        const double distance = reach * double(ring) / 6.0;
        const int steps = 8 + ring * 4;
        for (int step = 0; step < steps; ++step) {
            const double a = 6.283185307179586 * double(step) / double(steps);
            const double cx = x + std::cos(a) * distance, cy = y + std::sin(a) * distance;
            if (clear(cx, cy)) { outX = cx; outY = cy; return true; }
        }
    }
    return false;
}
// ArenaField.select_creature: the placing model. transparency 0.55.
constexpr double GhostOpacity = 0.45, GhostRingRadius = 0.9;

struct V3 { double x = 0, y = 0, z = 0; };
// A Godot DirectionalLight3D's rotation_degrees (x, y, 0), towards the light, in the frame where
// the figure's slot capture looks along -Y with Z up (Godot x, y, z is capture x, z, y).
inline V3 figureLight(double pitchDegrees, double yawDegrees) {
    const double a = pitchDegrees * 3.14159265358979 / 180, b = yawDegrees * 3.14159265358979 / 180;
    const double y = -std::sin(a), z = std::cos(a);
    return {z * std::sin(b), z * std::cos(b), y};
}
// Paperdoll._ready: light (-30, -35) at 0.65, ambient sRGB 0.7. ArenaCommanderPortrait._ready:
// light (-25, -20) at 1, ambient sRGB 0.65, and the detailed face portrait_unlit.
inline double srgbToLinear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
struct FigureLighting { double ambient = 1, key = 0; V3 towards; };
inline FigureLighting figureLighting(bool bust, bool face) {
    if (face) return {1.0, 0.0, figureLight(-25, -20)};
    if (bust) return {srgbToLinear(0.65), 1.0, figureLight(-25, -20)};
    return {srgbToLinear(0.7), 0.65, figureLight(-30, -35)};
}

// ArenaCommanderPortrait: the bust's result and upgrade reactions, its expression blend and idle
// glances. Its own random stream: looking around never advances the game's.
struct PortraitPose { double pitch = 0, yaw = 0, roll = 0, gesture = 0, smile = 0, frown = 0; bool nod = false; };
class PortraitMotion {
public:
    static constexpr double ReactionSeconds = 1.8, GestureSeconds = 1.4, ExpressionSeconds = 0.28;
    void reset(unsigned seed) {
        *this = PortraitMotion();
        state_ = seed | 1u;
        glanceWait_ = range(2.5, 4.5);
    }
    void setResult(int winner, const std::string& event, bool animate) {
        if (animate && reaction_ == winner && event_ == event) return;
        reaction_ = winner; event_ = event;
        const bool reacting = animate && (winner == 0 || winner == 1);
        motionAge_ = reacting ? 0.0 : 10.0;
        reactionLeft_ = reacting ? ReactionSeconds : 0.0;
        upgradeLeft_ = 0;
        applyExpression(!animate);
    }
    void celebrate() { upgradeLeft_ = ReactionSeconds; reactionLeft_ = 0; motionAge_ = 0; applyExpression(false); }
    PortraitPose update(double seconds) {
        age_ += seconds; motionAge_ += seconds;
        if (reactionLeft_ > 0) { reactionLeft_ = std::max(0.0, reactionLeft_ - seconds); if (reactionLeft_ == 0) applyExpression(false); }
        if (upgradeLeft_ > 0) { upgradeLeft_ = std::max(0.0, upgradeLeft_ - seconds); if (upgradeLeft_ == 0) applyExpression(false); }
        if (smile_ != targetSmile_ || frown_ != targetFrown_) {
            expressionAge_ = std::min(ExpressionSeconds, expressionAge_ + seconds);
            const double t = smooth(0, ExpressionSeconds, expressionAge_);
            smile_ = fromSmile_ + (targetSmile_ - fromSmile_) * t;
            frown_ = fromFrown_ + (targetFrown_ - fromFrown_) * t;
        }
        const bool reacting = upgradeLeft_ > 0 || reactionLeft_ > 0;
        double px = 0, py = 0;
        idle(seconds, reacting, px, py);
        const bool happy = upgradeLeft_ > 0 || (reactionLeft_ > 0 && reaction_ == 0);
        const double pi = 3.14159265358979, tau = 2 * pi;
        const double envelope = reacting ? std::sin(pi * std::clamp(motionAge_ / GestureSeconds, 0.0, 1.0)) : 0.0;
        PortraitPose out;
        out.pitch = px; out.yaw = py; out.roll = std::sin(age_ * 0.65) * 0.008;
        out.nod = happy;
        out.gesture = happy ? (1.0 - std::cos(motionAge_ * tau / 0.7)) * 0.09 * envelope : std::sin(motionAge_ * tau / 0.6) * 0.20 * envelope;
        out.smile = smile_; out.frown = frown_;
        return out;
    }
    int reaction() const { return reaction_; }
    // The state capture: a glance held at its full angle.
    void holdGlance(double pitch, double yaw) { glanceDuration_ = 1000; glanceLeft_ = 500; glanceX_ = pitch; glanceY_ = yaw; }
    bool glancing() const { return glanceLeft_ > 0; }
private:
    static double smooth(double a, double b, double x) { const double t = std::clamp((x - a) / (b - a), 0.0, 1.0); return t * t * (3 - 2 * t); }
    double unit() { state_ ^= state_ << 13; state_ ^= state_ >> 17; state_ ^= state_ << 5; return double(state_) / 4294967296.0; }
    double range(double a, double b) { return a + (b - a) * unit(); }
    void applyExpression(bool immediate) {
        const double smile = (upgradeLeft_ > 0 || (reactionLeft_ > 0 && reaction_ == 0)) ? 1 : 0;
        const double frown = (smile == 0 && reactionLeft_ > 0 && reaction_ == 1) ? 1 : 0;
        if (!immediate && smile == targetSmile_ && frown == targetFrown_) return;
        fromSmile_ = smile_; fromFrown_ = frown_; targetSmile_ = smile; targetFrown_ = frown; expressionAge_ = 0;
        if (immediate) { smile_ = smile; frown_ = frown; }
    }
    void idle(double seconds, bool reacting, double& x, double& y) {
        const double step = seconds * 5.0, want = reacting ? 0.0 : 1.0;
        idleWeight_ = std::abs(want - idleWeight_) <= step ? want : idleWeight_ + (want > idleWeight_ ? step : -step);
        if (!reacting) {
            if (glanceLeft_ > 0) glanceLeft_ = std::max(0.0, glanceLeft_ - seconds);
            else {
                glanceWait_ -= seconds;
                if (glanceWait_ <= 0) {
                    const double degree = 3.14159265358979 / 180;
                    glanceDuration_ = range(2.4, 3.4);
                    glanceLeft_ = glanceDuration_;
                    glanceWait_ = range(3.0, 6.0);
                    glanceX_ = range(-4.0, 4.0) * degree;
                    glanceY_ = range(9.0, 15.0) * degree;
                    if (unit() < 0.5) glanceY_ = -glanceY_;
                }
            }
        }
        const double progress = 1.0 - glanceLeft_ / std::max(glanceDuration_, 0.001);
        const double glance = smooth(0, 0.32, progress) * (1.0 - smooth(0.65, 1.0, progress));
        x = (glanceX_ * glance + std::sin(age_ * 0.9) * 0.009) * idleWeight_;
        y = (glanceY_ * glance + std::sin(age_ * 0.7) * 0.012) * idleWeight_;
    }
    int reaction_ = -2;
    std::string event_;
    unsigned state_ = 1;
    double age_ = 0, motionAge_ = 10, upgradeLeft_ = 0, reactionLeft_ = 0;
    double smile_ = 0, frown_ = 0, fromSmile_ = 0, fromFrown_ = 0, targetSmile_ = 0, targetFrown_ = 0, expressionAge_ = 0;
    double glanceWait_ = 0, glanceLeft_ = 0, glanceDuration_ = 0, glanceX_ = 0, glanceY_ = 0, idleWeight_ = 1;
};
// The head's turn: Basis.from_euler(x, y, z) * Basis(axis, gesture), in the head's own axes, as a
// quaternion (w, x, y, z) in EI axes. Godot x is EI x, Godot y EI z, Godot z EI -y.
struct HeadQuat { double w = 1, x = 0, y = 0, z = 0; };
inline HeadQuat mul(const HeadQuat& a, const HeadQuat& b) {
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z, a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x, a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
inline HeadQuat headTurn(const PortraitPose& p) {
    const auto about = [](double ax, double ay, double az, double angle) { const double s = std::sin(angle * 0.5); return HeadQuat{std::cos(angle * 0.5), ax * s, ay * s, az * s}; };
    const HeadQuat euler = mul(mul(about(0, 0, 1, p.yaw), about(1, 0, 0, p.pitch)), about(0, -1, 0, p.roll));
    return mul(euler, p.nod ? about(1, 0, 0, p.gesture) : about(0, 0, 1, p.gesture));
}

// ArenaResultVolley: arrows of native missile particles on a flat 64 px per metre plane, EI x to
// the right and EI y up the screen, one launch every 65 ms, 0.6667 m a tick (ParticleFx._missile_tick).
constexpr double VolleyPixelsPerMetre = 64, VolleyGap = 0.065, VolleyStep = 0.6667, VolleyTick = 0.055, VolleyMissileSize = 0.36, VolleyStarSize = 0.7, VolleyTail = 3.0;
constexpr int VolleyMaxTicks = 400;
struct VolleyPoint { double x = 0, y = 0; };
inline VolleyPoint volleyMetres(double px, double py) { return {px / VolleyPixelsPerMetre, -py / VolleyPixelsPerMetre}; }
inline VolleyPoint volleyPixels(double x, double y) { return {x * VolleyPixelsPerMetre, -y * VolleyPixelsPerMetre}; }
// true when it has arrived; at is then the destination.
// ArenaResultVolley.clear on landing and on a new session (AUD-614cba0): the results' effects belong to the run they
// came from. Before, the landing page kept advancing them after their standings were gone, and a new run inherited them.
// arena_pve_screen.gd _open_wiki: a hovered card's or the rail's creature ("preview:<prototype>:...") is its creature
// page (AUD-4ee5a66); another key names none here.
inline std::string previewCreature(const std::string& key) {
    if (key.rfind("preview:", 0) != 0) return std::string();
    const size_t end = key.find(':', 8);
    return key.substr(8, end == std::string::npos ? std::string::npos : end - 8);
}
inline bool volleyOutlived(bool landing, const void* runNow, const void* runShown) {
    return landing || runNow != runShown;
}
inline bool volleyStep(VolleyPoint& at, const VolleyPoint& to, int& ticks) {
    const double dx = to.x - at.x, dy = to.y - at.y, d = std::sqrt(dx * dx + dy * dy);
    ++ticks;
    if (d < VolleyStep || ticks > VolleyMaxTicks) { at = to; return true; }
    at.x += dx / d * VolleyStep; at.y += dy / d * VolleyStep;
    return false;
}
// present: the number beside the name, in room for the native up and right motion. UiScale.fit: 800 x 600.
inline double glyphScale(double width, double height) { return std::max(1.5, std::min(width / 800.0, height / 600.0)); }
inline VolleyPoint volleyPopupAt(double targetX, double targetY, int digits, double hudK, double width, double height) {
    const double g = glyphScale(width, height);
    return {std::min(targetX - 30 * hudK, width - (124 + digits * 4) * g), std::max(targetY - 12 * hudK, 106 * g)};
}

// The composite of ArenaResultVolley: additive atlases have opaque black quads; coverage comes from the colour.
inline void additiveToStraight(unsigned char* rgba, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i, rgba += 4) {
        const int m = std::max({int(rgba[0]), int(rgba[1]), int(rgba[2])});
        if (m == 0) { rgba[3] = 0; continue; }
        for (int c = 0; c < 3; ++c) rgba[c] = (unsigned char)(std::min(255, int(rgba[c]) * 255 / m));
        rgba[3] = (unsigned char)m;
    }
}

// Crisp at any resolution: no low-resolution bitmap blown up. The original "numbers" sprites are resampled to the next
// whole multiple of their displayed size (smallest k >= displayed / texel) and their edge steepened, so
// a digit keeps its drawn shape with an edge about a screen pixel wide at any scale.
inline int spriteFactor(double displayedPixels, double texels) { return std::max(1, int(std::ceil(displayedPixels / texels - 1e-9))); }
inline std::vector<unsigned char> resampleSprite(const unsigned char* src, int w, int h, int k) {
    std::vector<float> pre(size_t(w) * h * 4);
    for (int i = 0; i < w * h; ++i) {
        const float a = src[i * 4 + 3] / 255.0f;
        for (int c = 0; c < 3; ++c) pre[i * 4 + c] = src[i * 4 + c] / 255.0f * a;
        pre[i * 4 + 3] = a;
    }
    const auto weight = [](double t) { t = std::abs(t); return t < 1 ? 1.5 * t * t * t - 2.5 * t * t + 1 : t < 2 ? -0.5 * t * t * t + 2.5 * t * t - 4 * t + 2 : 0.0; };
    std::vector<unsigned char> out(size_t(w * k) * (h * k) * 4);
    const double edge = 0.5 / k + 0.08;
    for (int y = 0; y < h * k; ++y) {
        const double sy = (y + 0.5) / k - 0.5;
        const int y0 = int(std::floor(sy));
        for (int x = 0; x < w * k; ++x) {
            const double sx = (x + 0.5) / k - 0.5;
            const int x0 = int(std::floor(sx));
            double v[4] = {0, 0, 0, 0};
            for (int j = -1; j <= 2; ++j) for (int i = -1; i <= 2; ++i) {
                const int px = std::clamp(x0 + i, 0, w - 1), py = std::clamp(y0 + j, 0, h - 1);
                const double f = weight(sx - (x0 + i)) * weight(sy - (y0 + j));
                for (int c = 0; c < 4; ++c) v[c] += f * pre[size_t(py * w + px) * 4 + c];
            }
            const double a = std::clamp(v[3], 0.0, 1.0);
            const double t = std::clamp((a - (0.5 - edge)) / (2 * edge), 0.0, 1.0);
            const double steep = k > 1 ? t * t * (3 - 2 * t) : a;
            unsigned char* o = &out[size_t(y * (w * k) + x) * 4];
            for (int c = 0; c < 3; ++c) o[c] = (unsigned char)(std::clamp(a > 1e-4 ? v[c] / a : 0.0, 0.0, 1.0) * 255.0 + 0.5);
            o[3] = (unsigned char)(steep * 255.0 + 0.5);
        }
    }
    return out;
}
// ArenaDamagePanel.update_damage: the deployed round roster, most damage first, then by uid (AUD-8c6c399).
struct DamageRow { int uid = 0; double amount = 0; };
inline std::vector<DamageRow> damageRows(const std::vector<int>& deployed, const std::map<int, double>& amounts) {
    std::vector<DamageRow> rows;
    for (int uid : deployed) { const auto it = amounts.find(uid); rows.push_back({uid, it == amounts.end() ? 0.0 : it->second}); }
    std::stable_sort(rows.begin(), rows.end(), [](const DamageRow& a, const DamageRow& b) {
        return std::abs(a.amount - b.amount) > 1e-8 ? a.amount > b.amount : a.uid < b.uid; });
    return rows;
}
// ArenaPveMatch.damage_report: while preparing, the finished battle's roster stays with its totals until the next
// fight starts; else the army now. AUD-e66d1a7: the sidebar took the new roster beside the old damage, so a sold or
// benched contributor's row went and a new recruit showed with nothing.
template <class Army> const Army& damageArmy(bool preparing, const Army* fought, const Army& now) {
    return preparing && fought ? *fought : now;
}
// What the panel shows: order and whole numbers. A change redraws it.
inline std::string damageSignature(const std::vector<DamageRow>& rows) {
    std::string out;
    for (const auto& r : rows) out += std::to_string(r.uid) + ":" + std::to_string(int(std::lround(r.amount))) + ";";
    return out;
}
// ArenaPveScreen._update_phase: the watched board's own phase. A guest's replica never simulates; its
// board fights while the host says so (AUD-a761373). Returns the English key.
inline const char* phaseKey(const std::string& stage, bool paused, bool active, int winner) {
    if (stage == "prepare") return "Preparing";
    if (paused) return "Paused";
    if (active) return "Battle";
    return winner == -1 ? "Draw" : winner == 0 ? "Victory" : "Defeat";
}
inline bool boardActive(bool fighting, bool finished, bool guestCombat, bool guestDone) {
    return guestCombat ? !guestDone : fighting && !finished;
}
// CL-584: ArenaUnitInfo.summary's spell line: each damaging spell's title with its hit (or per-pulse) amount at every
// rank, the current one bold, after the translated "Spells: ". Rows are one per rank (three) or the unit's own one;
// each row holds .code, .damage and .pulsed. Empty when the current row has no damaging spell.
template <class Row, class Title>
std::string spellLine(const std::vector<Row>& rows, int rank, Title title, const std::string& spellsWord, const std::string& perPulse) {
    if (rows.empty()) return {};
    const auto& current = rows[rows.size() == 3 ? size_t(rank) : 0];
    if (current.empty()) return {};
    std::string out = spellsWord;
    for (size_t index = 0; index < current.size(); ++index) {
        std::vector<std::string> parts;
        for (const auto& row : rows) parts.push_back(index < row.size() ? number(row[index].damage) : "-");
        if (index) out += "; ";
        out += title(current[index].code) + " (" + (rows.size() == 3 ? series(parts, rank) : parts[0])
            + (current[index].pulsed ? " \xC2\xB7 " + perPulse : "") + ")";
    }
    return out;
}

// ArenaPveScreen's round and defeat cues (arena_pve_screen.gd:2590-2626, PAR-f2edecc): the shown
// battle's end plays buttons/subcomplete.wav when its home side won and buttons/gameover.wav otherwise; a defeated run
// (lost, or a tournament placement past first) plays gameover.wav once, unless this wave's lose cue already sounded.
// Both seats keep one RoundCues and ask these with the run they show.
struct RoundCues {
    bool defeatPlayed = false;
    int lossCueWave = -1;
};
inline const char* CueWin = "buttons\\subcomplete.wav";
inline const char* CueLose = "buttons\\gameover.wav";
inline bool runDefeated(const std::string& stage, int lives, int placement) {
    return stage == "lost" || lives <= 0 || placement > 1;
}
// _sync_defeat_sound: the cue to play now (nullptr none). Landing or a run no longer defeated rearms it.
inline const char* defeatCue(RoundCues& cues, bool defeated, bool landing, int wave) {
    if (landing || !defeated) { cues.defeatPlayed = false; return nullptr; }
    if (cues.defeatPlayed) return nullptr;
    cues.defeatPlayed = true;
    return cues.lossCueWave == wave ? nullptr : CueLose;
}
// arena_pve_screen.gd _standings: a standings row's number (health, "#place" or "Out") and its tooltip, nullptr none:
// an eliminated player not yet placed is told when the place comes (PAR-bd090e1).
inline const char* standingNumberHelp(int health, int place) {
    return health <= 0 && place == 0 ? "Final place is determined when the round ends." : nullptr;
}
// _round_finished(side): the shown battle ended with `winner` (0 the board's owner).
inline const char* roundCue(RoundCues& cues, int winner, bool defeated, bool landing, int wave) {
    if (defeated) return defeatCue(cues, defeated, landing, wave);
    if (winner != 0) cues.lossCueWave = wave;
    return winner == 0 ? CueWin : CueLose;
}
} // namespace ei::arena::ui
