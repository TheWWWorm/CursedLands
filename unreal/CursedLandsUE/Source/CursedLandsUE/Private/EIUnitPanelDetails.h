#pragma once

#include "EICoopGuestTypes.h"

class AEIUnit;

// The same calculated rows are used by the host's panel and a guest's private view.
FEICoopPanelDetails EIBuildPanelDetails(const AEIUnit& Unit, bool bParty);
