/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonEventTables.h"
#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonRosterBuilders.h"

// --- Trial of the Crusader (map 649) ------------------------------------------
//
// Every boss is a script summon started from Barrett Ramsey's gossip, so
// BossSpawnIndex finds no spawn to anchor on. The Beasts anchor completes on the
// instance's boss-state slot, not DBC bit 0: Icehowl's kill credit sets that bit
// even when he dies before the worms on heroic, mid-encounter.

void RegisterTrialOfTheCrusaderRoster(std::vector<BossRosterPatch>& t)
{
    using namespace DcRoster;
    namespace T = DcTrialOfTheCrusader;

    int32 const beasts = static_cast<int32>(T::BOSS_NORTHREND_BEASTS);

    BossRosterPatch p;
    p.mapId = T::MAP;
    p.add.push_back(MakeBoss(T::NPC_ICEHOWL, T::MAP, "Northrend Beasts",
                             T::ARENA_CENTER_X, T::ARENA_CENTER_Y, T::ARENA_CENTER_Z,
                             /*completionFrom*/ 0, /*orderOverride*/ beasts, /*doneBossStateIndex*/ beasts));
    t.push_back(std::move(p));
}
