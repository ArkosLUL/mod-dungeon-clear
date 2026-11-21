/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonEventTables.h"
#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonRosterBuilders.h"

// --- Ulduar (map 603) ------------------------------------------------------
//
// The Assembly of Iron and Hodir are credited by a spell cast (65195, 64899), so
// BossSpawnIndex finds no credit entry to anchor on. Each gets its real DBC bit,
// the same value as its boss-state slot, set by that spell. The three council
// members share the one bit.

void RegisterUlduarRoster(std::vector<BossRosterPatch>& t)
{
    using namespace DcRoster;
    namespace U = DcUlduar;

    BossRosterPatch p;
    p.mapId = U::MAP;
    // creature spawns
    p.add.push_back(MakeBossWithBit(U::NPC_STEELBREAKER, U::MAP, "Steelbreaker", 1587.18f, 121.027f, 427.268f,
                                    U::BOSS_ASSEMBLY));
    p.add.push_back(MakeBossWithBit(U::NPC_MOLGEIM, U::MAP, "Runemaster Molgeim", 1589.54f, 106.986f, 427.419f,
                                    U::BOSS_ASSEMBLY));
    p.add.push_back(MakeBossWithBit(U::NPC_BRUNDIR, U::MAP, "Stormcaller Brundir", 1567.86f, 129.128f, 427.268f,
                                    U::BOSS_ASSEMBLY));
    // Thorim is credited by spell, Yogg-Saron and Algalon have no spawn row: Sara stands in for
    // Yogg-Saron, whom she summons, and a console summons Algalon. Each is anchored where its
    // fight is held.
    p.add.push_back(MakeBossWithBit(U::NPC_THORIM, U::MAP, "Thorim", 2131.0f, -297.6f, 438.3f, U::BOSS_THORIM));
    p.add.push_back(MakeBossWithBit(U::NPC_SARA, U::MAP, "Sara", 1980.28f, -25.587f, 329.397f, U::BOSS_YOGGSARON));
    p.add.push_back(MakeBossWithBit(U::NPC_ALGALON, U::MAP, "Algalon the Observer", 1632.7f, -302.8f, 417.3f,
                                    U::BOSS_ALGALON));
    p.add.push_back(MakeBossWithBit(U::NPC_HODIR, U::MAP, "Hodir", 2000.85f, -204.335f, 432.758f, U::BOSS_HODIR));

    // Freya is credited by spell 65074 too
    p.add.push_back(MakeBossWithBit(U::NPC_FREYA, U::MAP, "Freya", 2338.46f, -52.3255f, 425.552f, U::BOSS_FREYA));
    t.push_back(std::move(p));
}
