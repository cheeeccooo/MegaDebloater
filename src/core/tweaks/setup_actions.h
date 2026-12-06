#pragma once

// The checks of Sistema that can be fixed from the app (plan, 5.6: "casella, se è applicabile
// da qui"). Each one becomes a catalog-like item built from the snapshot, applied and undone by the
// same engine. Pure functions, for tests.

#include "core/snapshot.h"
#include "core/tweaks/catalog.h"

#include <string>
#include <vector>

namespace md::tweaks {

struct SetupAction {
    std::wstring check_id;  // CheckItem::id it fixes ("power.scheme", "display:<path>.refresh")
    Item item;              // group "setup"
};

// One action per check that needs fixing and can be fixed here: Balanced plan, processor boost,
// refresh rate, TRIM, Game Mode, System Protection.
std::vector<SetupAction> setup_actions(const SystemSnapshot& s);

// Sleep or display timeout (both power sources on laptops): the user chooses the value.
Item power_timeout_item(const SystemSnapshot& s, bool display, unsigned seconds);

// Choices offered for the timeouts, in seconds (0 = never).
const std::vector<unsigned>& timeout_choices();

} // namespace md::tweaks
