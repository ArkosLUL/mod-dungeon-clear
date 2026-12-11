/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonEventTables.h"
#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonRosterBuilders.h"

void RegisterIcecrownCitadelRoster(std::vector<BossRosterPatch>& t)
{
    using namespace DcRoster;
    namespace I = DcIcecrownCitadel;

    BossRosterPatch p;
    p.mapId = I::MAP;
    p.add.push_back(MakeBossWithBit(I::NPC_PRINCE_KELESETH, I::MAP, "Prince Keleseth", 4682.73f, 2783.42f, 364.17f,
                                    I::BIT_BLOOD_PRINCE_COUNCIL));
    p.add.push_back(MakeBossWithBit(I::NPC_PRINCE_TALDARAM, I::MAP, "Prince Taldaram", 4682.89f, 2755.11f, 364.17f,
                                    I::BIT_BLOOD_PRINCE_COUNCIL));
    p.add.push_back(MakeBossWithBit(I::NPC_GREEN_DRAGON_COMBAT_TRIGGER, I::MAP, "Valithria Dreamwalker", 4203.89f,
                                    2484.23f, 364.96f, I::BIT_VALITHRIA_DREAMWALKER));
    p.add.push_back(MakeBossWithBit(I::NPC_SINDRAGOSA, I::MAP, "Sindragosa", 4419.19f, 2484.57f, 203.385f,
                                    I::BIT_SINDRAGOSA));
    t.push_back(std::move(p));
}
