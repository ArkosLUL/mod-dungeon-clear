/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonEventTables.h"
#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonRosterBuilders.h"

// --- Trial of the Crusader (map 649) ------------------------------------------
//
// Every boss is a script summon started from Barrett Ramsey's gossip, so
// BossSpawnIndex finds no spawn to anchor on. Each anchor completes on the
// instance's boss-state slot, not its DBC bit: Icehowl's kill credit sets bit 0
// even when he dies before the worms on heroic, mid-encounter.

void RegisterTrialOfTheCrusaderRoster(std::vector<BossRosterPatch>& t)
{
    using namespace DcRoster;
    namespace T = DcTrialOfTheCrusader;

    auto const anchor = [](uint32 entry, char const* name, uint32 bossId)
    {
        int32 const slot = static_cast<int32>(bossId);
        return MakeBoss(entry, T::MAP, name, T::ARENA_CENTER_X, T::ARENA_CENTER_Y, T::ARENA_CENTER_Z,
                        /*completionFrom*/ 0, /*orderOverride*/ slot, /*doneBossStateIndex*/ slot);
    };

    BossRosterPatch p;
    p.mapId = T::MAP;
    p.add.push_back(anchor(T::NPC_ICEHOWL, "Northrend Beasts", T::BOSS_NORTHREND_BEASTS));
    p.add.push_back(anchor(T::NPC_JARAXXUS, "Lord Jaraxxus", T::BOSS_JARAXXUS));
    // credited by spell on a random lineup, so one champion entry stands in for all of them
    p.add.push_back(anchor(T::NPC_HORDE_WARRIOR, "Faction Champions", T::BOSS_FACTION_CHAMPIONS));
    p.add.push_back(anchor(T::NPC_EYDIS, "Twin Val'kyr", T::BOSS_TWIN_VALKYR));
    int32 const anubarakSlot = static_cast<int32>(T::BOSS_ANUBARAK);
    p.add.push_back(MakeBoss(T::NPC_ANUBARAK, T::MAP, "Anub'arak", T::ANUBARAK_X, T::ANUBARAK_Y, T::ANUBARAK_Z,
                             /*completionFrom*/ 0, /*orderOverride*/ anubarakSlot,
                             /*doneBossStateIndex*/ anubarakSlot));
    t.push_back(std::move(p));
}
