// Fits only whole pinned tray slots in the remaining Dock width.
#pragma once

#include <algorithm>

namespace atrium::tray {

// The Dock's right-hand slots (tray chevron, tray pin) follow DESIGN.md §12's visible-gap rule:
// the glyph's ink plus the plate's air (Bar::ComputeRightWidths, bar_right_ink.h). Only the fit
// calculation below is shared here.

// The chevron and existing bar items are already reserved. Take whole slots only.
inline int FitTrayPins(int pinCount, int available, int slotWidth, int gap) { return std::min(pinCount, std::max(0, available) / (slotWidth + gap)); }

} // namespace atrium::tray
