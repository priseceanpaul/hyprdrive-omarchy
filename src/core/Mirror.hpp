#pragma once

// dock:mirror, island:mirror, a custom island's mirror flag (docs/CONFIG.md): the dock and the island zones are laid out as seen on a
// non-mirrored monitor; on one right of the screens' common centre they are flipped sideways.
#include "Config.hpp"

#include <hyprland/src/output/Monitor.hpp>
#include <hyprland/src/state/MonitorState.hpp>

#include <algorithm>
#include <string>

namespace Hyprdrive::Mirror {

// True when the island's own flag (KEY, e.g. dock:mirror) is on and the monitor's logical centre x lies right of the axis
// (min left x + max right x) / 2 over all enabled monitors; never for a single monitor.
inline bool mirrored(const PHLMONITOR& monitor, bool enabled) {
    if (!monitor || !enabled)
        return false;
    double lo = 1e18, hi = -1e18;
    for (const auto& M : State::monitorState()->monitors()) {
        if (!M || !M->m_enabled)
            continue;
        const auto B = M->logicalBox();
        lo           = std::min(lo, B.x);
        hi           = std::max(hi, B.x + B.w);
    }
    if (lo > hi)
        return false;
    const auto B = monitor->logicalBox();
    return B.x + B.w / 2.0 > (lo + hi) / 2.0;
}

// The effective edge name: left and right swap, top and bottom stay.
inline std::string edge(bool mirror, const std::string& e) {
    return !mirror ? e : e == "left" ? "right" : e == "right" ? "left" : e;
}

// The effective position along that (unmirrored) edge: 1 - p on a top or bottom edge, unchanged on a side.
inline double position(bool mirror, const std::string& e, double p) {
    return mirror && e != "left" && e != "right" ? 1.0 - p : p;
}

} // namespace Hyprdrive::Mirror
