/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCTESTZONEBUFF_H
#define _PLAYERBOT_DCTESTZONEBUFF_H

#include <cstdint>
#include <map>
#include <string>

#include "TestRun/DcTestDungeonRegistry.h"

namespace DcTestZoneBuff
{
    inline DcTestDungeonRegistry::FactionSpell ForRun(DcTestDungeonRegistry::FactionSpell const& rowBuff, bool heroic)
    {
        return heroic ? rowBuff : DcTestDungeonRegistry::FactionSpell{};
    }

    struct OwnedUnit
    {
        bool ownedByMember = false;
        bool minionOrGuardian = false;
        bool totem = false;
        bool alive = false;
    };

    inline bool Covers(OwnedUnit const& unit)
    {
        return unit.ownedByMember && unit.minionOrGuardian && !unit.totem && unit.alive;
    }

    struct Tally
    {
        std::uint32_t memberAdds = 0;
        std::uint32_t minionAdds = 0;
        std::map<std::string, std::uint32_t> minionsByName;

        void AddMember() { ++memberAdds; }

        void AddMinion(std::string const& name)
        {
            ++minionsByName[name];
            ++minionAdds;
        }

        std::string Describe() const
        {
            std::string out = std::to_string(memberAdds) + " time(s) to members and " + std::to_string(minionAdds) +
                              " to pets and guardians";
            if (minionsByName.empty())
                return out;
            out += " (";
            bool first = true;
            for (auto const& [name, count] : minionsByName)
            {
                out += (first ? "" : ", ") + name + " x" + std::to_string(count);
                first = false;
            }
            return out + ")";
        }
    };

    struct Census
    {
        std::uint32_t members = 0;
        std::uint32_t membersBuffed = 0;
        std::uint32_t minions = 0;
        std::uint32_t minionsBuffed = 0;
    };

    inline std::string Describe(Census const& c)
    {
        return std::to_string(c.membersBuffed) + "/" + std::to_string(c.members) + " member(s), " +
               std::to_string(c.minionsBuffed) + "/" + std::to_string(c.minions) + " pet(s) and guardian(s)";
    }
}

#endif  // _PLAYERBOT_DCTESTZONEBUFF_H
