/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCROSTERMANAGER_H
#define _PLAYERBOT_DCROSTERMANAGER_H

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "Define.h"
#include "ObjectGuid.h"
#include "TestRun/DcRosterPool.h"

// `.dc test roster create|gear|respec|professions|list`: builds, re-gears and re-specs roster pools
// (DcRosterPool) and hands a run its pool's record. One job at a time, ticked from the world
// tick, one factory pass per tick through DcProvisionBudget.
//
// Files live in DungeonClear.TestRun.RosterDir (default: the worldserver's working
// directory): the template dc_roster_<pool>.conf and the record dc_roster_<pool>.json, which
// is the pool once created. A create run again resumes where it stopped and adds members the
// template gained; the record's target ilvl wins over the template's once set, its tier
// follows the template.
//
// Every job moves a death knight standing or bound on Ebon Hold to its faction capital before
// touching it, and rebinds it there if it was bound on Ebon Hold (DcRosterPool::PlanPlacement).
class DcRosterManager
{
public:
    static DcRosterManager& Instance();

    // A member either one rolls (DcRosterPool::Work::fullRoll) is rolled once its login save is in
    // the character database, gets its tier quests back (each reward saves it) once the roll's own
    // save is too, and is saved for the last time once those have landed. It is not geared from
    // the roll until that last save has landed, and fails if a save never does; one that drops
    // offline mid-roll is rolled again.
    bool Create(std::string const& pool, std::string* msg);
    bool Gear(std::string const& pool, uint32 ilvl, std::string* msg);
    // Every geared member, death knights off Ebon Hold first. One whose talents disagree with its
    // recorded spec (DcRosterPool::SpecDrift) learns that spec's talents and glyphs again, once
    // its login save is in the character database, and is done once the new talents are too; the
    // rest are left alone. List shows each member's result once the job ends.
    bool Respec(std::string const& pool, std::string* msg);
    bool Professions(std::string const& pool, std::string* msg);
    std::vector<std::string> List(std::string const& pool) const;

    enum class LoadResult : uint8
    {
        Ok,
        Missing,  // no record, or it doesn't parse
        Busy,     // a roster job is working on it
    };
    LoadResult LoadForRun(std::string const& pool, DcRosterPool::Record* out, std::string* why) const;

    bool Holds(ObjectGuid guid) const;

    void Tick(uint32 diff);

    // a file name resolved against DungeonClear.TestRun.RosterDir
    static std::string PathOf(std::string const& file);

    struct Job;

    ~DcRosterManager();

private:
    DcRosterManager();

    bool StartJob(std::unique_ptr<Job> job, std::string* msg);
    void EndJob(std::string const& outcome, std::vector<std::string> members = {});

    struct LastJob
    {
        std::string outcome;
        std::vector<std::string> members;  // one line per member, respec and professions only
    };

    std::unique_ptr<Job> _job;
    std::map<std::string, LastJob> _lastJobs;  // by pool
};

#endif  // _PLAYERBOT_DCROSTERMANAGER_H
