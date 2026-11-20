#pragma once

// Every bridge header at once, for xrRazom's own files. Engine files include the
// bridge/ headers of the areas they call instead, so a bridge edit recompiles few of them.

#include "../bridge/xrr_bridge_core.h"
#include "../bridge/xrr_bridge_creatures.h"
#include "../bridge/xrr_bridge_world.h"
#include "../bridge/xrr_bridge_items.h"
#include "../bridge/xrr_bridge_social.h"
#include "../bridge/xrr_bridge_session.h"
#include "../bridge/xrr_bridge_player.h"
#include "../bridge/xrr_bridge_vehicles.h"
