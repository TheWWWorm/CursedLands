#pragma once

#include "EICoopGuestTypes.h"

class AEIUnit;

// The same calculated rows are used by the host's panel and a guest's private view.
// Viewer: the viewing seat's first own unit (the original's player unit list's first, 0x647000), for the consider
// line's level; none leaves it at 1 (the line is not drawn without an own unit).
FEICoopPanelDetails EIBuildPanelDetails(const AEIUnit& Unit, bool bParty, const AEIUnit* Viewer = nullptr);
