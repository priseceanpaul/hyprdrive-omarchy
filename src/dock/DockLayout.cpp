// Geometry: autohide reveal, the arrangement animation, the base layout
// and layout().
#include "DockParts.hpp"
#include "MotionSites.hpp"
#include "MotionClock.hpp"
#include "IOverview.hpp"
#include "Keyboard.hpp"

namespace Hyprdrive::Dock {
using namespace DockDetail;
namespace DockDetail {

// ----------------------------------------------------------------------------

// X75 (user, 2026-08-06: "behave exactly like the autohide behavior in the
// dash to dock gnome extension"). dash-to-dock eases the slider with
// Clutter's EASE_OUT_QUAD in BOTH directions -- `_animateIn` and `_animateOut`
// pass the same mode -- so the hide does NOT accelerate away the way this
// rice's house exit curve does. Matching the reference means dropping the
// house asymmetry here; that is the instruction, not an oversight. The curve is
// Motion::ESite::DOCK_REVEAL (MotionSites.hpp); direction is not a parameter,
// because the curve does not depend on it.

// dock:autohide and dock:autohide_ms, hot reads (Config.hpp): every frame.
bool autohideOn() {
    if (!Config::g_pluginKeysRegistered)
        return false;
    static auto& VAL = Config::valueRef<Hyprlang::INT>(KEY_AUTOHIDE);
    return *VAL != 0;
}
int autohideMs() {
    if (!Config::g_pluginKeysRegistered)
        return 0;
    static auto& VAL = Config::valueRef<Hyprlang::INT>(KEY_AUTOHIDE_MS);
    return sc<int>(*VAL);
}

bool growOn() {
    return Config::getValue<bool>(KEY_GROW);
}

// Island style: on the bottom edge itself, as the island hangs from the top one.
bool islandStyle() {
    return Config::getValue<bool>(KEY_ISLAND_STYLE);
}

float edgeMargin() {
    return islandStyle() ? 0.F : EDGE_MARGIN;
}

float dockPosition() {
    return sc<float>(Hyprdrive::Mirror::position(g_dockMirror, Config::getValue<std::string>(KEY_EDGE), std::clamp(Config::getValue<float>(KEY_POSITION), 0.F, 1.F)));
}

// The pill's extent across its edge: its height on a horizontal dock, its width on a vertical one.
static double thickness(const CBox& pill) {
    return dockVertical() ? pill.width : pill.height;
}

// Moves a box along the slide axis (y for a top or bottom dock, x for a left or right one).
static void slideBy(CBox& box, double d) {
    (dockVertical() ? box.x : box.y) += d;
}

// The pill's reach, grown by the margin on its edge side (it still counts as on the pill).
CBox withEdgeMargin(PHLMONITOR monitor, CBox box) {
    const SDockScope dockScope{monitor};
    const double M = edgeMargin() * monitor->m_scale;
    switch (dockEdge()) {
        case EDockEdge::Top: box.y -= M; box.height += M; break;
        case EDockEdge::Left: box.x -= M; box.width += M; break;
        case EDockEdge::Right: box.width += M; break;
        default: box.height += M; break;
    }
    return box;
}

// The pointer is on the dock's edge of `box`, within `band` px of it.
bool atDockEdge(const CBox& box, const Vector2D& p, double band) {
    if (!box.containsPoint(p))
        return false;
    switch (dockEdge()) {
        case EDockEdge::Top: return p.y <= box.y + band;
        case EDockEdge::Left: return p.x <= box.x + band;
        case EDockEdge::Right: return p.x >= box.x + box.w - band;
        default: return p.y >= box.y + box.h - band;
    }
}

// dock:zone_width: the pointer is within that band along the edge, centred on the pill.
bool inDockZone(PHLMONITOR monitor, const Vector2D& p) {
    const SDockScope dockScope{monitor};
    const bool   V      = dockVertical();
    const double SCALE  = std::max<double>(monitor->m_scale, 0.01);
    double       centre = dockPosition() * (V ? monitor->m_size.y : monitor->m_size.x);
    if (const auto& PILL = baseLayout(monitor).pill; !PILL.empty())
        centre = (V ? PILL.y + PILL.h / 2.0 : PILL.x + PILL.w / 2.0) / SCALE;
    const double ALONG = V ? p.y - monitor->m_position.y : p.x - monitor->m_position.x;
    return std::abs(ALONG - centre) <= std::clamp(Config::getValue<int>(KEY_ZONE_WIDTH), 80, 4000) / 2.0;
}

// The island's spring, critically damped, from rest: its omega, and how long it
// takes to land (omega * t = 9 is within 0.15% of the target).
float growOmega() {
    return 2.F * 3.14159265F / (0.3667F / std::clamp(Config::getValue<float>(KEY_GROW_SPEED), 0.25F, 4.F));
}

float revealMs() {
    return growOn() ? 9000.F / growOmega() : sc<float>(std::max(1, autohideMs()));
}

float revealProgress(const SReveal& r) {
    const float MS = Motion::Clock::animMs(r.changedAt);
    if (!growOn())
        return Motion::curve(Motion::ESite::DOCK_REVEAL, std::clamp(MS / revealMs(), 0.F, 1.F));
    const float WT = growOmega() * MS / 1000.F;
    return WT >= 9.F ? 1.F : 1.F - (1.F + WT) * std::exp(-WT);
}

// 0 = fully out, 1 = fully tucked past its edge.
float hiddenFraction(PHLMONITOR monitor) {
    const SDockScope dockScope{monitor};
    if (!monitor)
        return 0.F;

    // The on-screen keyboard takes the pill's place: it slides away by the
    // keyboard's own reveal, and back as that leaves. NixOs-dots docs/manual.md#the-keyboard-in-hyprdrives-search
    // Only a bottom dock gives way to it; on any other edge it is out of the dock's way.
    const float KEYBOARD = dockEdge() == EDockEdge::Bottom ? Hyprdrive::Keyboard::reveal(monitor) : 0.F;

    // Overview owns the slide while it exists: the 3-finger swipe warps
    // openProgress every update, so the pill tracks the fingers the same way
    // the cards do. Super-tap uses the scale animation, same number.
    if (const auto OV = scrollOverviewForMonitor(monitor); OV && autohideOn())
        return std::max(1.F - OV->openProgress(), KEYBOARD);

    const auto& R = g_reveal[monitor->m_id];
    const float E = revealProgress(R);

    // From wherever it WAS to wherever it is going, which is what makes a
    // reversal continuous instead of a jump to the far end.
    return std::max(R.from + ((R.shown ? 0.F : 1.F) - R.from) * E, KEYBOARD);
}

// How far down the pill currently sits, mid-slide included. Shared with
// layout() below so the HIT TEST and the RENDER can never disagree about where
// the pill is -- which is the whole bug X77 fixes.
double slideOffsetPx(PHLMONITOR monitor, double pillHeight) {
    const SDockScope dockScope{monitor};
    if (!monitor)
        return 0.0;

    const auto E = dockEdge();
    return (E == EDockEdge::Top || E == EDockEdge::Left ? -1.0 : 1.0) * std::round((pillHeight + edgeMargin() * monitor->m_scale) * hiddenFraction(monitor));
}

// Grown rather than slid: out of its edge, from a third of its length and no
// thickness, as the island drops from the top. Icons scale about the pill's centre.
void growLayout(PHLMONITOR monitor, SLayout& out, float hidden) {
    const SDockScope dockScope{monitor};
    const CBox   REST   = out.pill;
    const double P      = std::clamp(1.0 - hidden, 0.0, 1.0);
    const bool   V      = dockVertical();
    const auto   E      = dockEdge();
    const bool   LOW    = E == EDockEdge::Top || E == EDockEdge::Left; // the edge is at the low coordinate
    const double LO     = V ? REST.x : REST.y, THICK = V ? REST.w : REST.h, ALONG = V ? REST.h : REST.w;
    const double EDGE   = LOW ? LO - edgeMargin() * monitor->m_scale : LO + THICK + edgeMargin() * monitor->m_scale;
    // Never under 2 px: Hyprland's renderBorder takes a 0-thick box down with the session.
    const double L = ALONG * (0.3 + 0.7 * P), T = std::max(2.0, THICK * P);
    // The pill's face on the edge side: it moves out from the edge as the pill grows.
    const double FACE   = EDGE + ((LOW ? LO : LO + THICK) - EDGE) * P;
    const double CENTRE = LOW ? FACE + T / 2.0 : FACE - T / 2.0;
    const Vector2D FROM = REST.middle(), TO = V ? Vector2D{CENTRE, REST.y + REST.h / 2.0} : Vector2D{REST.x + REST.w / 2.0, CENTRE};
    const auto     MOVE = [&](CBox& b) {
        if (b.empty())
            return;
        b = CBox{TO.x + (b.x - FROM.x) * P, TO.y + (b.y - FROM.y) * P, std::max(2.0, b.w * P), std::max(2.0, b.h * P)};
    };
    out.pill     = V ? CBox{CENTRE - T / 2.0, TO.y - L / 2.0, T, L} : CBox{TO.x - L / 2.0, CENTRE - T / 2.0, L, T};
    out.rounding = std::min<int>(out.rounding, sc<int>(T / 2.0));
    for (auto& item : out.items)
        MOVE(item.iconBox);
    MOVE(out.showApps);
}

// The pill WHERE IT IS, not where it rests. Empty once it is fully away.
CBox slidPill(PHLMONITOR monitor) {
    const SDockScope dockScope{monitor};
    auto pill = baseLayout(monitor).pill;
    const float F = hiddenFraction(monitor);
    if (pill.empty() || F >= 1.F)
        return CBox{};

    if (growOn() && F > 0.F) {
        SLayout l{.pill = pill};
        growLayout(monitor, l, F);
        return l.pill;
    }
    slideBy(pill, slideOffsetPx(monitor, thickness(pill)));
    return pill;
}

bool autohideAnimating(PHLMONITOR monitor) {
    const SDockScope dockScope{monitor};
    if (!monitor)
        return false;

    const auto& R = g_reveal[monitor->m_id];

    // AN IDLE OVERVIEW IS NOT AN ANIMATION. While an overview is open over this
    // monitor the pill's position is openProgress, not this timer -- and
    // updateAutohide stamps changedAt on EVERY call to keep the close hand-off
    // continuous. The elapsed test below therefore read "still sliding" forever,
    // so an overview left sitting open pumped a frame per monitor per frame,
    // for as long as it was open (user, 2026-09-14). The overview's own scale
    // animation asks for the frames openProgress actually needs while it moves;
    // a flight still asks for its own.
    if (const auto OV = scrollOverviewForMonitor(monitor); OV && autohideOn())
        return R.pending || Flight::anyOn(monitor);

    // X54. A flight counts as animating: the window is mid-air toward the icon
    // and nothing else on an idle desktop would ask for the frames it needs.
    return R.pending || Flight::anyOn(monitor) || Motion::Clock::animMs(R.changedAt) < revealMs();
}

// The glide is Motion::ESite::DOCK_ARRANGE (ease-out cubic) and a new icon
// Motion::ESite::DOCK_SPAWN (ease-out back): MotionSites.hpp.

CBox scaledAboutCentre(const CBox& box, float s) {
    const double W = box.width * s, H = box.height * s;
    return CBox{box.x + (box.width - W) / 2.0, box.y + (box.height - H) / 2.0, W, H};
}

// The resting layout as it is to be DISPLAYED right now. Pure apart from
// retiring an arrangement that has finished.
SLayout arranged(MONITORID id, const SLayout& resting) {
    const auto IT = g_arrange.find(id);
    if (IT == g_arrange.end() || !IT->second.active)
        return resting;

    auto&       A = IT->second;
    // On the animation clock, so plugin:hyprdrive:anim_scale (the panel's
    // speed) stretches it too; 0 finishes it at once.
    const float T = Hyprdrive::Config::animElapsedMs(A.since) / ARRANGE_MS;
    if (T >= 1.F) {
        A.active = false;
        A.fromBoxes.clear();
        A.kicks.clear();
        A.pillKick = A.showAppsKick = {};
        return resting;
    }

    const float E   = Motion::curve(Motion::ESite::DOCK_ARRANGE, T);
    SLayout     out = resting;
    out.pill        = Motion::withBoxKick(Motion::lerp(A.fromPill, resting.pill, E), A.pillKick, T);
    if (!A.fromShowApps.empty() && !resting.showApps.empty())
        out.showApps = Motion::withBoxKick(Motion::lerp(A.fromShowApps, resting.showApps, E), A.showAppsKick, T);

    for (auto& item : out.items) {
        if (const auto FROM = A.fromBoxes.find(item.subject); FROM != A.fromBoxes.end()) {
            item.iconBox = Motion::lerp(FROM->second, item.iconBox, E);
            if (const auto K = A.kicks.find(item.subject); K != A.kicks.end())
                item.iconBox = Motion::withBoxKick(item.iconBox, K->second, T);
            continue;
        }
        const float S = std::max(0.F, Motion::curve(Motion::ESite::DOCK_SPAWN, T));
        item.iconBox  = scaledAboutCentre(item.iconBox, S);
        item.appear   = std::clamp(T * 2.F, 0.F, 1.F); // opaque by half-way
    }

    return out;
}

// Called by baseLayout() with the layout that is ABOUT TO BE REPLACED, before
// it is: what is on screen is computed from the old resting layout.
void beginArrangement(MONITORID id, const SLayout& oldResting, const SLayout& newResting) {
    if (oldResting.pill.empty() || newResting.pill.empty())
        return; // from or to nothing is the dock appearing, which has its own slide

    const SLayout SHOWN = arranged(id, oldResting);

    // Most item-list changes move nothing: a window changing desktop bumps the
    // generation with the same icons in the same slots. Asking for 320ms of
    // frames to lerp a box onto itself is waste, so only a real difference
    // starts one.
    const auto SAMEBOX = [](const CBox& a, const CBox& b) {
        return std::abs(a.x - b.x) < 0.5 && std::abs(a.y - b.y) < 0.5 && std::abs(a.width - b.width) < 0.5 && std::abs(a.height - b.height) < 0.5;
    };
    if (SAMEBOX(SHOWN.pill, newResting.pill) && SHOWN.items.size() == newResting.items.size() &&
        std::ranges::equal(SHOWN.items, newResting.items, [&](const SItem& a, const SItem& b) { return a.subject == b.subject && SAMEBOX(a.iconBox, b.iconBox); }))
        return;

    auto& A = g_arrange[id];
    // B6. Turned while gliding: each box that was moving leaves at the speed
    // it had, toward its new place (MotionRetarget.hpp). The old glide is
    // read BEFORE it is replaced: its from, its target (the old resting
    // layout) and its kick, at its progress now.
    const auto  NOW     = Time::steadyNow();
    const float OLDT    = A.active ? Hyprdrive::Config::animElapsedMs(A.since) / ARRANGE_MS : 1.F;
    const bool  TURNING = A.active && OLDT >= 0.F && OLDT < 1.F;
    // One event re-arranges the items two or three times within a frame or
    // two (a window closing): that is one turn, matched again each time.
    const bool  BURST   = OLDT * ARRANGE_MS < ARRANGE_BURST_MS;
    const auto  CURVE   = [](float t) { return Motion::curve(Motion::ESite::DOCK_ARRANGE, t); };
    const Motion::SKickLimits LIM{.legMs = ARRANGE_MS, .maxCarry = ARRANGE_CARRY_PX, .arrive = 2.0};
    const auto  turn    = [&](const CBox& oldFrom, const CBox& oldTo, const Motion::SBoxKick& oldKick, const CBox& cur, const CBox& to) {
        return TURNING ? Motion::matchBoxKick(CURVE, oldFrom, oldTo, oldKick, OLDT, 1.0, cur, to, LIM, BURST ? 0.0 : Motion::REAIM_MIN_PX, !BURST) : Motion::SBoxKick{};
    };
    Motion::SBoxKick                                  pillKick = turn(A.fromPill, oldResting.pill, A.pillKick, SHOWN.pill, newResting.pill);
    Motion::SBoxKick                                  showKick{};
    std::unordered_map<std::string, Motion::SBoxKick> kicks;
    if (TURNING) {
        if (!A.fromShowApps.empty() && !oldResting.showApps.empty() && !SHOWN.showApps.empty() && !newResting.showApps.empty())
            showKick = turn(A.fromShowApps, oldResting.showApps, A.showAppsKick, SHOWN.showApps, newResting.showApps);
        for (const auto& NEW : newResting.items) {
            const auto FROM = A.fromBoxes.find(NEW.subject); // a box that was gliding (not spawning)
            if (NEW.subject.empty() || FROM == A.fromBoxes.end())
                continue;
            const auto OLDTO = std::ranges::find_if(oldResting.items, [&](const SItem& i) { return i.subject == NEW.subject; });
            const auto CUR   = std::ranges::find_if(SHOWN.items, [&](const SItem& i) { return i.subject == NEW.subject; });
            if (OLDTO == oldResting.items.end() || CUR == SHOWN.items.end())
                continue;
            const auto OLDK = A.kicks.find(NEW.subject);
            const auto K    = turn(FROM->second, OLDTO->iconBox, OLDK == A.kicks.end() ? Motion::SBoxKick{} : OLDK->second, CUR->iconBox, NEW.iconBox);
            if (Motion::boxKicked(K))
                kicks.emplace(NEW.subject, K);
        }
    }

    A.active       = true;
    A.since        = NOW;
    A.fromPill     = SHOWN.pill;
    A.fromShowApps = SHOWN.showApps;
    A.pillKick     = pillKick;
    A.showAppsKick = showKick;
    A.kicks        = std::move(kicks);
    A.fromBoxes.clear();

    std::unordered_set<std::string> staying;
    for (const auto& ITEM : newResting.items)
        staying.insert(ITEM.subject);

    for (const auto& ITEM : SHOWN.items) {
        if (ITEM.subject.empty())
            continue;
        if (staying.contains(ITEM.subject))
            A.fromBoxes[ITEM.subject] = ITEM.iconBox;
        else if (ITEM.appear > 0.05F && !ITEM.icon.empty())
            A.exits.push_back({ITEM, Time::steadyNow()});
    }
}

bool arrangeAnimating(MONITORID id) {
    const auto IT = g_arrange.find(id);
    if (IT == g_arrange.end())
        return false;
    auto& A = IT->second;
    std::erase_if(A.exits, [](const SArrangeExit& X) { return Hyprdrive::Config::animElapsedMs(X.since) >= EXIT_MS; });
    return (A.active && Hyprdrive::Config::animElapsedMs(A.since) < ARRANGE_MS) || !A.exits.empty();
}

SLayout buildBaseLayout(PHLMONITOR monitor) {
    const SDockScope dockScope{monitor};
    SLayout out;

    if (!monitor || !onMonitor(monitor) || monitor->m_size.x < 1 || monitor->m_size.y < 1)
        return out;

    auto items = dockItems();

    // X46. A minimized window used to be appended to the pill as a preview slot
    // of its own. It is not any more: the pill's cells, centres and width must
    // not move when something is minimized, because the user asked for the
    // window to go INTO its icon rather than to sprout a second entry. Live
    // previews still exist -- X47 raises them on HOVER, out of its own layout.
    //
    // The slot's machinery outlived the decision by an empty vector: baseLayout
    // built `previews` from a list that was `const std::vector<PHLWINDOW>` and
    // never assigned, so every reader of SLayout::previews -- the slide offset,
    // the click hit-test, the render, the frame-pump predicate -- was walking a
    // container that could not have an element in it. Deleted, with the struct.

    // X32. The button is a slot of its own, so it widens the pill and competes
    // for icon size with everything else -- and it is the ONE thing that can put
    // a pill on screen by itself, on a desktop with nothing running and nothing
    // pinned. That is the reference's behaviour: `show-show-apps-button` does
    // not go away when the dash is empty.
    const bool SHOWAPPS = Config::getValue<bool>(KEY_SHOW_APPS);
    if (items.empty() && !SHOWAPPS)
        return out;

    const float SLOTS    = sc<float>(items.size()) + (SHOWAPPS ? 1.F : 0.F);
    const float SCALE    = std::max(monitor->m_scale, 0.01F);
    const float ICONMAX  = sc<float>(std::clamp(Config::getValue<int>(KEY_ICON_SIZE), 8, 512));
    const float FRACTION = std::clamp(Config::getValue<float>(KEY_FRACTION), 0.05F, 1.F);
    const auto  M        = metrics(items.size() + (SHOWAPPS ? 1 : 0), SLOTS, ICONMAX, FRACTION * sc<float>(dockVertical() ? monitor->m_size.y : monitor->m_size.x));

    // `extend-height` false and `always-center-icons` false: a floating pill
    // sized to its contents, centred on the monitor, clear of the bottom edge.
    // AL runs along the edge and TL across it; a vertical dock swaps them onto y and x.
    const bool  V  = dockVertical();
    const auto  E  = dockEdge();
    const float LEN = sc<float>(V ? monitor->m_size.y : monitor->m_size.x), OTHER = sc<float>(V ? monitor->m_size.x : monitor->m_size.y);
    const float AL = std::clamp(dockPosition() * LEN - M.width / 2.F, 0.F, std::max(0.F, LEN - M.width));
    const float TL = E == EDockEdge::Top || E == EDockEdge::Left ? edgeMargin() : OTHER - edgeMargin() - M.height;
    const auto  AT = [&](float along, float across, float w, float h) { return V ? CBox{across * SCALE, along * SCALE, h * SCALE, w * SCALE} : CBox{along * SCALE, across * SCALE, w * SCALE, h * SCALE}; };

    out.pill = AT(AL, TL, M.width, M.height);
    out.pill.round();
    out.rounding = std::max(0, sc<int>(std::round(sc<float>(islandStyle() ? 22 : Hyprdrive::Config::dockCornerRadius()) * SCALE)));

    float cursor = AL + CONTAINER_PAD_X + ITEM_MARGIN_X;
    out.items = std::move(items);
    for (auto& item : out.items) {
        item.iconBox = AT(cursor, TL + ITEM_PAD_TOP, M.icon, M.icon);
        item.iconBox.round();

        cursor += M.icon + 2.F * ITEM_MARGIN_X;
    }

    // X32 Show Applications. `show-apps-at-top` FALSE puts it at the far end of
    // a bottom dock, and `show-apps-always-in-the-edge` TRUE is what keeps it
    // there rather than letting it float in with the apps -- so it lands after
    // the previews, which is the last slot the cursor has reached.
    //
    // `at_top` true is honoured by laying it out FIRST instead. The pair is the
    // reference's, and one without the other would be half a setting.
    if (SHOWAPPS) {
        const bool  FIRST = Config::getValue<bool>(KEY_SHOW_APPS_TOP) || !Config::getValue<bool>(KEY_SHOW_APPS_EDGE);
        const float X     = FIRST ? AL + CONTAINER_PAD_X + ITEM_MARGIN_X : cursor;

        out.showApps = AT(X, TL + ITEM_PAD_TOP, M.icon, M.icon);
        out.showApps.round();

        // Laid out first: everything else slides one slot right, rather than
        // being overdrawn by it.
        if (FIRST) {
            const double SHIFT = (M.icon + 2.F * ITEM_MARGIN_X) * SCALE;
            for (auto& item : out.items)
                (V ? item.iconBox.y : item.iconBox.x) += SHIFT;
        }
    }

    return out;
}

const SLayout& baseLayout(PHLMONITOR monitor) {
    const SDockScope dockScope{monitor};
    // An output that is not there has no pill, and it must not get a cache row
    // either -- MONITOR_INVALID is a key a real output could later be handed.
    static const SLayout EMPTY;
    if (!monitor)
        return EMPTY;

    // BEFORE the key is built, not inside buildBaseLayout: the key consults
    // dockItems(), which scans the app inventory and walks every window. A dock
    // that is switched off must not pay for an item model nobody will draw --
    // and damageIfChanged still runs on every pointer motion (user,
    // 2026-09-14).
    if (!onMonitor(monitor) || monitor->m_size.x < 1 || monitor->m_size.y < 1)
        return EMPTY;

    SBaseLayoutKey key;
    key.items    = itemsGeneration();
    key.width    = monitor->m_size.x;
    key.height   = monitor->m_size.y;
    key.scale    = monitor->m_scale;
    key.iconSize = Config::getValue<int>(KEY_ICON_SIZE);
    key.radius   = Hyprdrive::Config::dockCornerRadius();
    key.position = dockPosition();
    key.fraction = Config::getValue<float>(KEY_FRACTION);
    key.flags    = (Config::getValue<bool>(KEY_ENABLED) ? 1U : 0U) |          //
        (Config::getValue<bool>(KEY_SHOW_APPS) ? 2U : 0U) |                   //
        (Config::getValue<bool>(KEY_SHOW_APPS_TOP) ? 4U : 0U) |               //
        (Config::getValue<bool>(KEY_SHOW_APPS_EDGE) ? 8U : 0U) |              //
        (islandStyle() ? 16U : 0U) | (sc<uint32_t>(dockEdge()) << 5);

    // std::unordered_map, so the reference this hands back survives a later
    // call for a DIFFERENT monitor inserting its own row.
    auto& SLOT = g_baseLayouts[monitor->m_id];
    if (!SLOT.filled || !(SLOT.key == key)) {
        auto       fresh    = buildBaseLayout(monitor);
        // Only the ITEMS changed: that is a new arrangement, and it glides.
        // Anything else is a new geometry and snaps (see the arrangement note).
        auto       sameGeom = SLOT.key;
        sameGeom.items      = key.items;
        if (SLOT.filled && sameGeom == key)
            beginArrangement(monitor->m_id, SLOT.layout, fresh);
        else if (const auto IT = g_arrange.find(monitor->m_id); IT != g_arrange.end())
            IT->second = SArrange{};

        SLOT.key    = key;
        SLOT.filled = true;
        SLOT.layout = std::move(fresh);
    }

    return SLOT.layout;
}

void updateAutohide(PHLMONITOR monitor, const STally& tally) {
    const SDockScope dockScope{monitor};
    if (!monitor)
        return;

    auto& R = g_reveal[monitor->m_id];

    // Pinned: autohide switched off, or the overview is open over this monitor.
    // Neither waits out `show-delay` -- that delay belongs to the pressure
    // barrier, and making the overview's own dock crawl in behind it would be
    // reading the reference wrong.
    // While the overview exists the visual is driven by openProgress, not this
    // timer. Keep `from` at the current fraction so a later handoff (overview
    // gone) continues from wherever the swipe or scale animation left the pill.
    if (const auto OV = scrollOverviewForMonitor(monitor); OV && autohideOn()) {
        R.from = 1.F - OV->openProgress();
        // Visual is driven by openProgress while the overview exists. Pinning
        // shown=true here made a gesture close hand off as "hidden, but going
        // visible", so the pill bounced up once then autohide hid it again.
        R.shown     = false;
        R.changedAt = Time::steadyNow();
        R.pending   = false;
        R.pressure  = 0.F;
        return;
    }

    // A fullscreen window the dock keeps away from (DockFullscreen.cpp, owner
    // 2026-11-12): no reveal, and a dock already out -- held by a pointer
    // resting on it, or pinned with autohide off -- slides away now, without
    // the hide delay (that delay is for a pointer leaving). Never the
    // overview's dock: with autohide on it returned above, and with autohide
    // off it would otherwise be pulled from the overview over that desktop.
    const bool AWAY = !scrollOverviewForMonitor(monitor) && fullscreenKeepsDockAway(monitor);

    if (!autohideOn()) {
        const bool PINNED = !AWAY || overlayHoldsDock() || Flight::anyOn(monitor);
        if (R.shown != PINNED) {
            R.from      = hiddenFraction(monitor);
            R.shown     = PINNED;
            R.changedAt = Time::steadyNow();
        }
        R.pending  = false;
        R.pressure = 0.F;
        return;
    }

    // X31 `show-dock-urgent-notify` true: an app demanding attention brings the
    // dock out on its own. It is ORed into BOTH branches below, not just the
    // hidden one -- an urgent app also has to stop the pointer leaving from
    // sliding the dock away again, or the wiggle would play to nobody.
    //
    // ...WITHDRAWN (user, 2026-09-24): an urgent app no longer pins the dock
    // out. It hops from the edge instead (renderUrgentHop), and the dock stays
    // wherever autohide has it.

    bool       want      = false;
    // A reversal that catches the pill still on screen does not wait out a
    // delay; see the X77 note below.
    bool       immediate = false;

    const auto BOX   = monitor->logicalBox();
    const auto POINT = g_pInputManager->getMouseCoordsInternal();
    // A game that locked the pointer is aiming, not reaching for the dock.
    // NixOs-dots docs/manual.md#dock-under-a-locked-pointer
    // Out, the edge counts anywhere along it; hidden, only inside dock:zone_width.
    const bool ONEDGE = !g_pInputManager->isLocked() && atDockEdge(BOX, POINT, REVEAL_BAND);
    const bool ATEDGE = ONEDGE && (R.shown || inDockZone(monitor, POINT));

    if (R.shown) {
        // Up already: it stays up while the pointer is on it, or while its
        // right-click menu is -- the menu floats ABOVE the pill, so reaching for
        // a row takes the pointer off the pill and would otherwise slide the
        // dock out from under the menu the user is aiming at.
        // Y1. The hover preview panel holds the dock for the same reason the
        // menu does, and more sharply: the panel floats a gap ABOVE the pill, so
        // reaching into it necessarily takes the pointer off the pill. Without
        // this the dock slides out from under the previews the user is reaching
        // for, which is the second half of the reported bug.
        // V3. And an icon being dragged holds it too, for the third time and
        // the sharpest reason: pulling one OFF the pill takes the pointer off
        // the pill by definition, so without this the dock slides away under a
        // gesture that started on it -- and render() returns early on an empty
        // pill, so the icon under the pointer would go with it. The return
        // flight holds it for the other half: an icon cannot land in a cell
        // that has left the screen.
        //
        // Position at the bottom edge of the monitor holds the dock as well:
        // the user can trigger the reveal anywhere along the bottom edge, and
        // holding the cursor there outside the physical dock pill must keep it
        // visible rather than oscillating (hide/show loop).
        // And a FILE pulled out of a stack's fan (DockDrop): the fan folds as
        // the drag starts, and the Trash or another stack may be where it is
        // headed (user, 2026-09-24) -- the dock stays until the drag ends.
        if (dockMenuOpen() || panelHoldsDock(monitor) || Stacks::holdsDock(monitor) || dragging() || ghostFlying() || DockDrop::draggingOut() || ATEDGE)
            want = true;
        else if (CBox reach = slidPill(monitor); !reach.empty()) {
            // X77: the SLID pill, not the resting one. While it is still easing
            // out it sits BELOW its resting box, so a pointer on the part that
            // is actually on screen fell outside the resting box and read as
            // "left the dock" -- which started a hide the user never asked for.
            reach = withEdgeMargin(monitor, reach); // the margin beside the pill still counts as on it
            want = reach.containsPoint((POINT - monitor->m_position) * monitor->m_scale);
        }
    } else {
        // `require-pressure-to-show`, plus a POSITION test that every pointer
        // can satisfy.
        //
        // The pressure barrier alone was measured dead on this guest, and the
        // reason generalises: its feed hooks `CInputManager::onMouseMoved`,
        // which is the RELATIVE motion path, while the pointer here is a
        // `qemu-qemu-usb-tablet` -- an ABSOLUTE device. No relative event ever
        // arrives, so pressure never accumulates and the dock never comes out.
        // (An earlier test "passed" only because ydotool synthesised relative
        // deltas, which is not how the user's pointer moves.) Position is the
        // one thing every device agrees on; `show_delay_ms` is what keeps it
        // from being twitchy, and pressure still works for a relative mouse.
        const bool PRESSED = R.pressure >= Config::getValue<float>(KEY_PRESSURE);
        want               = Config::getValue<bool>(KEY_REQ_PRESSURE) ? (ATEDGE && PRESSED) : ATEDGE;

        // X77 (user, 2026-08-06): "if I move my cursor off it, it starts hiding
        // and I can't unhide until it's done hiding".
        //
        // `shown` flips FALSE the moment the hide begins, which switched this
        // test to the 4px screen-edge band -- while the pill was still sitting
        // on screen under the cursor, 60-odd px above that band. So coming back
        // to a dock that is visibly right there could not re-show it, and the
        // user had to wait out the slide and push into the very bottom edge
        // again. dash-to-dock has no such window: its hover lives on the actor,
        // which stays interactive for the whole slide.
        //
        // Being ON the pill that is still on screen counts, and it counts
        // IMMEDIATELY -- `show-delay` belongs to the pressure barrier, not to a
        // pointer that never really left.
        if (ATEDGE && hiddenFraction(monitor) < 1.F)
            immediate = true;

        if (!want) {
            if (CBox reach = slidPill(monitor); !reach.empty()) {
                reach = withEdgeMargin(monitor, reach);
                if (reach.containsPoint((POINT - monitor->m_position) * monitor->m_scale)) {
                    want      = true;
                    immediate = true;
                }
            }
        }
    }

    // X34 `hotkeys-show-dock`, ORed in beside URGENT for the same reason: it has
    // to HOLD the pill up as well as bring it out, or the pointer sitting
    // anywhere else would slide it away under the numbers the press just drew.
    // X54. A flight HOLDS the dock out, for the same reason X34's hotkey overlay
    // does: outside the overview the pill is normally hidden, so a minimize had
    // no icon to fly to -- the target lookup failed and the flight was dropped
    // on its first frame, which is why it teleported. The dock now comes out for
    // the flight and slides away after it.
    // A HELD POINTER (a game's lock or confinement) is parked on its lock
    // point, and Hyprland warps it back there after every motion. A point low
    // on the screen sits over the pill, and every pointer rule above read it
    // as "on the dock": the pill came out and the hover hook took the seat
    // from the game (issue #11; the native tree's fix of 2026-10-19). Under a
    // lock only the overlay or a flight hold the dock out.
    if (pointerHeldByClient())
        want = false;
    if (AWAY) {
        want      = false;
        immediate = true;
    }
    want = want || overlayHoldsDock() || Flight::anyOn(monitor);

    if (want == R.shown) {
        R.pending = false;
        return;
    }

    if (!R.pending) {
        R.pending      = true;
        R.pendingSince = Time::steadyNow();
    }

    if (!immediate && Hyprdrive::Config::realElapsedMs(R.pendingSince) < sc<float>(std::max(0, Config::getValue<int>(want ? KEY_SHOW_DELAY : KEY_HIDE_DELAY))))
        return;

    R.from      = hiddenFraction(monitor);
    R.shown     = want;
    R.changedAt = Time::steadyNow();
    R.pending   = false;
    R.pressure  = 0.F;
}
}

EDockEdge dockEdge() {
    const auto E = Hyprdrive::Mirror::edge(g_dockMirror, Config::getValue<std::string>(KEY_EDGE));
    return E == "top" ? EDockEdge::Top : E == "left" ? EDockEdge::Left : E == "right" ? EDockEdge::Right : EDockEdge::Bottom;
}

// dock:monitor names the one output that gets the dock: a connector name, or
// `desc:` + a prefix of the description, which survives a USB-C dock handing
// the same screen a different DP-N. A chosen screen that is not connected
// (the laptop off its desk) must not leave the user with no dock at all, so
// the choice only applies while it matches something.
bool onMonitor(PHLMONITOR monitor) {
    if (!monitor || !Config::getValue<bool>(KEY_ENABLED))
        return false;
    const auto WANT = Config::getValue<std::string>(KEY_MONITOR);
    if (WANT.empty())
        return true;
    const auto MATCHES = [&WANT](const PHLMONITOR& m) {
        if (!m)
            return false;
        if (WANT.starts_with("desc:"))
            return m->m_description.starts_with(std::string_view{WANT}.substr(5));
        return m->m_name == WANT;
    };
    if (MATCHES(monitor))
        return true;
    for (const auto& MON : State::monitorState()->monitors()) {
        if (MON && MON->m_enabled && MATCHES(MON))
            return false;
    }
    return true;
}

SLayout layout(PHLMONITOR monitor) {
    const SDockScope dockScope{monitor};
    SLayout out = monitor ? arranged(monitor->m_id, baseLayout(monitor)) : baseLayout(monitor);
    if (out.pill.empty())
        return out;

    const float F = hiddenFraction(monitor);
    if (F <= 0.F)
        return out;

    // Fully away: no pill and, because everything else asks this function, no
    // hit area either -- so a click lands on the window underneath instead of
    // being swallowed by a dock that is not on screen.
    if (F >= 1.F)
        return SLayout{};

    if (growOn()) {
        growLayout(monitor, out, F);
        return out;
    }

    const double DY = slideOffsetPx(monitor, thickness(out.pill));
    slideBy(out.pill, DY);
    for (auto& item : out.items)
        slideBy(item.iconBox, DY);
    if (!out.showApps.empty())
        slideBy(out.showApps, DY);

    return out;
}
}
