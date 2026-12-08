// See DockRoom.hpp.
#include "DockRoom.hpp"

#include "ConfigureHold.hpp"
#include "Dock.hpp"

#include <hyprland/src/config/ConfigValue.hpp>
#include <hyprland/src/config/shared/complex/ComplexDataTypes.hpp>
#include <hyprland/src/desktop/view/Window.hpp>
#include <hyprland/src/layout/LayoutManager.hpp>
#include <hyprland/src/layout/target/Target.hpp>
#include <hyprland/src/managers/eventLoop/EventLoopManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/state/MonitorState.hpp>

#include <unordered_map>

namespace Hyprdrive::DockRoom {
    namespace {
        std::unordered_map<MONITORID, CBox> g_lastPill;
        uint64_t                            g_relayoutSeq = 0;

        bool overlapsX(const CBox& a, const CBox& b) {
            return a.x < b.x + b.w && a.x + a.w > b.x;
        }
        bool overlapsY(const CBox& a, const CBox& b) {
            return a.y < b.y + b.h && a.y + a.h > b.y;
        }
    }

    void place(void* target, const Layout::STargetBox& box, uint8_t flags, PlaceFn original) {
        // Every pass below sends the client a size; it hears only the last one.
        ConfigureHold::CHold oneResize;
        original(target, box, flags);

        auto* const T = sc<Layout::ITarget*>(target);
        const auto  W = T ? T->window() : PHLWINDOW{};
        if (!W || T->floating() || Fullscreen::controller()->isFullscreen(W))
            return;
        const auto MONITOR = W->m_monitor.lock();
        const Dock::SDockScope dockScope{MONITOR};
        const CBox PILL    = Dock::roomPillGlobal(MONITOR);
        if (PILL.w < 1 || PILL.h < 1)
            return;

        // THE TILING GAP (user, 2026-09-30: "the same gap as between windows,
        // adopt Hyprland's tiling setting"). Two stacked tiles sit the upper's
        // bottom gaps_in plus the lower's top gaps_in apart, border to border;
        // the window box excludes its border, so add that once.
        static auto PGAPSIN = CConfigValue<::Config::IComplexConfigValue>("general:gaps_in");
        static auto PBORDER = CConfigValue<::Config::INTEGER>("general:border_size");
        const auto* GAPSIN  = sc<::Config::CCssGapData*>(PGAPSIN.ptr());
        const bool   VERT   = Dock::dockVertical();
        const double GAP    = std::max<double>(0.0, (GAPSIN ? (VERT ? GAPSIN->m_left + GAPSIN->m_right : GAPSIN->m_bottom + GAPSIN->m_top) : 0) + std::max<int64_t>(0, *PBORDER));
        const auto   EDGE   = Dock::dockEdge();
        // TRAILING: the dock is on the top or left, so the window loses its leading side.
        const bool   TRAILING = EDGE == Dock::EDockEdge::Top || EDGE == Dock::EDockEdge::Left;
        const double LIMIT    = VERT ? (TRAILING ? PILL.x + PILL.w + GAP : PILL.x - GAP) : (TRAILING ? PILL.y + PILL.h + GAP : PILL.y - GAP);

        // Twice: trimming the box can change which gaps Hyprland puts at its
        // bottom (screen edge vs. inner), so the first trim can land a few px
        // off; the second corrects it.
        Layout::STargetBox trimmed = box;
        for (int pass = 0; pass < 2; ++pass) {
            const CBox GOAL{W->position(Desktop::View::IGeometric::GEOMETRIC_GOAL), W->size(Desktop::View::IGeometric::GEOMETRIC_GOAL)};
            if (!(VERT ? overlapsY(GOAL, PILL) : overlapsX(GOAL, PILL)))
                return;
            const double OVER = VERT ? (TRAILING ? LIMIT - GOAL.x : GOAL.x + GOAL.w - LIMIT) : (TRAILING ? LIMIT - GOAL.y : GOAL.y + GOAL.h - LIMIT);
            if (OVER <= 0.5)
                return;
            if ((VERT ? trimmed.logicalBox.w : trimmed.logicalBox.h) - OVER < 80.0) // never crush a window to nothing
                return;
            const auto TRIM = [&](CBox& b) {
                (VERT ? b.w : b.h) -= OVER;
                if (TRAILING)
                    (VERT ? b.x : b.y) += OVER;
            };
            TRIM(trimmed.logicalBox);
            if (!trimmed.visualBox.empty())
                TRIM(trimmed.visualBox);
            original(target, trimmed, flags);
        }
    }

    void shutdown() {
        if (g_relayoutSeq && g_pEventLoopManager)
            g_pEventLoopManager->removeDoLater(g_relayoutSeq);
        g_relayoutSeq = 0;
        g_lastPill.clear();
    }

    void watch(PHLMONITOR monitor) {
        if (!monitor)
            return;
        const CBox PILL = Dock::roomPillGlobal(monitor);
        auto&      last = g_lastPill[monitor->m_id];
        if (PILL == last)
            return;
        last = PILL;
        if (g_relayoutSeq || !g_pEventLoopManager)
            return;
        // Not from inside the render pass that noticed it.
        g_relayoutSeq = g_pEventLoopManager->doLater([] {
            g_relayoutSeq = 0;
            if (!g_layoutManager)
                return;
            for (const auto& [id, pill] : g_lastPill) {
                (void)pill;
                for (const auto& M : State::monitorState()->monitors())
                    if (M && M->m_id == id)
                        g_layoutManager->recalculateMonitor(M);
            }
        });
    }
}
