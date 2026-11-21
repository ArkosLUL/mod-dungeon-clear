/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCPROGRESSIONTIER_H
#define _PLAYERBOT_DCPROGRESSIONTIER_H

#include <cstdint>

class Player;

// mod-individual-progression's per-character tier: the highest rewarded hidden quest
// 66000 + tier. Read and written through the quest log, so this needs nothing from that
// module and does nothing on a realm without it (no quest 66001).
namespace DcProgressionTier
{
    inline constexpr std::uint32_t kQuestBase = 66000;
    inline constexpr std::uint8_t kMaxTier = 18;

    bool Available();
    std::uint8_t Get(Player* player);

    // Exactly `tier`: rewards 1..tier, drops anything above. 0 leaves the character alone.
    // True when it changed something.
    bool Hold(Player* player, std::uint8_t tier);
}

#endif  // _PLAYERBOT_DCPROGRESSIONTIER_H
