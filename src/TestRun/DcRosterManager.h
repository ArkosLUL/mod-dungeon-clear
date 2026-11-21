/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCROSTERMANAGER_H
#define _PLAYERBOT_DCROSTERMANAGER_H

#include <memory>
#include <string>
#include <vector>

#include "Define.h"
#include "ObjectGuid.h"
#include "TestRun/DcRosterPool.h"

// `.dc test roster create|gear|list`: builds and re-gears roster pools (DcRosterPool) and
// hands a run its pool's record. One job at a time, ticked from the world tick, one factory
// pass per tick through DcProvisionBudget.
//
// Files live in DungeonClear.TestRun.RosterDir (default: the worldserver's working
// directory): the template dc_roster_<pool>.conf and the record dc_roster_<pool>.json, which
// is the pool once created. A create run again resumes where it stopped and adds members the
// template gained; the record's target ilvl wins over the template's once set, its tier
// follows the template.
class DcRosterManager
{
public:
    static DcRosterManager& Instance();

    bool Create(std::string const& pool, std::string* msg);
    bool Gear(std::string const& pool, uint32 ilvl, std::string* msg);
    std::vector<std::string> List(std::string const& pool) const;

    enum class LoadResult : uint8
    {
        Ok,
        Missing,  // no record, or it doesn't parse
        Busy,     // a create or gear job is working on it
    };
    LoadResult LoadForRun(std::string const& pool, DcRosterPool::Record* out, std::string* why) const;

    void Tick(uint32 diff);

    // a file name resolved against DungeonClear.TestRun.RosterDir
    static std::string PathOf(std::string const& file);

    struct Job;

    ~DcRosterManager();

private:
    DcRosterManager();

    bool StartJob(std::unique_ptr<Job> job, std::string* msg);
    void EndJob(std::string const& outcome);

    std::unique_ptr<Job> _job;
    std::string _lastOutcome;
};

#endif  // _PLAYERBOT_DCROSTERMANAGER_H
