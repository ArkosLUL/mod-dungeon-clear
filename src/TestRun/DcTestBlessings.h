/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCTESTBLESSINGS_H
#define _PLAYERBOT_DCTESTBLESSINGS_H

#include <vector>

#include "TestRun/DcTestRepull.h"

class Player;

// Who owes whom which blessing, asked of playerbots' own planner, the one behind every paladin
// bot's "cast blessing". DC has no opinion of its own on what a class should get.
namespace DcTestBlessings
{
    // World thread. A paladin in a seat the action refuses to cast from has no plan.
    std::vector<DcTestRepull::PaladinPlan> Plans(std::vector<Player*> const& members);
}

#endif  // _PLAYERBOT_DCTESTBLESSINGS_H
