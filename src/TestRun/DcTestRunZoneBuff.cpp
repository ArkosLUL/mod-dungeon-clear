/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcTestRunJob.h"

#include "Log.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "TestRun/DcTestZoneBuff.h"

namespace
{
    bool Covered(Player const* member, Unit const* unit)
    {
        return unit &&
               DcTestZoneBuff::Covers({unit->GetOwnerGUID() == member->GetGUID(),
                                       unit->HasUnitTypeMask(UNIT_MASK_MINION | UNIT_MASK_GUARDIAN |
                                                             UNIT_MASK_CONTROLLABLE_GUARDIAN) != 0,
                                       unit->IsTotem(), unit->IsAlive()});
    }

    uint32 SpellFor(DcTestDungeonRegistry::FactionSpell const& buff, Player const* member)
    {
        return buff.For(member->GetTeamId(true) == TEAM_HORDE);
    }
}

Player* DcTestRunJob::MemberInInstance(ObjectGuid guid) const
{
    Player* bot = ObjectAccessor::FindPlayer(guid);
    if (!bot || !bot->IsInWorld() || bot->GetMapId() != _mapId || bot->GetInstanceId() != _destInstanceId)
        return nullptr;
    return bot;
}

void DcTestRunJob::KeepZoneBuff()
{
    if (!_zoneBuff.IsSet())
        return;
    for (Slot const& slot : _slots)
    {
        Player* bot = MemberInInstance(slot.guid);
        if (!bot || !bot->IsAlive())
            continue;
        uint32 const spell = SpellFor(_zoneBuff, bot);
        if (!bot->HasAura(spell) && bot->AddAura(spell, bot))
            _zoneBuffTally.AddMember();
        for (Unit* unit : bot->m_Controlled)
            if (Covered(bot, unit) && !unit->HasAura(spell) && unit->AddAura(spell, unit))
                _zoneBuffTally.AddMinion(unit->GetName());
    }
}

DcTestZoneBuff::Census DcTestRunJob::ZoneBuffCensus() const
{
    DcTestZoneBuff::Census census;
    for (Slot const& slot : _slots)
    {
        Player* bot = MemberInInstance(slot.guid);
        if (!bot || !bot->IsAlive())
            continue;
        uint32 const spell = SpellFor(_zoneBuff, bot);
        ++census.members;
        if (bot->HasAura(spell))
            ++census.membersBuffed;
        for (Unit* unit : bot->m_Controlled)
            if (Covered(bot, unit))
            {
                ++census.minions;
                if (unit->HasAura(spell))
                    ++census.minionsBuffed;
            }
    }
    return census;
}

void DcTestRunJob::LogZoneBuffCensus() const
{
    if (!_zoneBuff.IsSet())
        return;
    LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}/{}: zone buff on {}", _record.runId, _pullTracker.pulls,
             _pullCap, DcTestZoneBuff::Describe(ZoneBuffCensus()));
}

void DcTestRunJob::LogZoneBuffTally(uint32 pull)
{
    if (!_zoneBuff.IsSet())
        return;
    LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}: zone buff added {} over its preparation and fight",
             _record.runId, pull, _zoneBuffTally.Describe());
    _zoneBuffTally = DcTestZoneBuff::Tally{};
}
