/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcTestRunManager.h"

#include <algorithm>
#include <ctime>
#include <fstream>
#include <limits>

#include "CharacterCache.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "ObjectGuid.h"
#include "ObjectMgr.h"
#include "Player.h"

#include "Playerbots.h"
#include "PlayerbotMgr.h"
#include "RandomPlayerbotMgr.h"

#include "Ai/Dungeon/DungeonClear/Settings/DcSettings.h"

#include "TestRun/DcRosterManager.h"
#include "TestRun/DcRosterPick.h"
#include "TestRun/DcTestComp.h"
#include "TestRun/DcTestDungeonRegistry.h"
#include "TestRun/DcTestPlanManager.h"
#include "TestRun/DcTestRunJob.h"
#include "TestRun/DcTestRoster.h"
#include "TestRun/DcTestRunLiveJson.h"
#include "TestRun/DcTestRunRecord.h"
#include "TestRun/DcTestRunSelect.h"
#include "Util/DcBotProvisioning.h"

namespace
{
    uint64 NowUnixMs()
    {
        return static_cast<uint64>(std::time(nullptr)) * 1000;
    }

    constexpr uint32 kStrayLoginWaitMs = 15 * 60 * 1000;
    constexpr uint32 kStraySweepMs = 1000;
}

DcTestRunManager& DcTestRunManager::Instance()
{
    static DcTestRunManager instance;
    return instance;
}

bool DcTestRunManager::Start(Player* gm, std::string const& dungeonToken,
                             uint32 levelOverride, uint32 seed, bool heroic,
                             DcTestGearTiers::Spec const& gear, std::string* msg,
                             std::string const& planId, StartErr* errOut, std::string* runIdOut,
                             uint32 size, std::optional<DcTestDifficulty::Raid> raidDiff, uint32 pullCap)
{
    if (errOut)
        *errOut = StartErr::None;

    auto fail = [&](StartErr kind, std::string const& why) -> bool
    {
        if (msg)
            *msg = "Test run not started: " + why;
        if (errOut)
            *errOut = kind;
        return false;
    };

    DcTestDungeonRegistry::Row const* row = DcTestDungeonRegistry::Find(dungeonToken);
    if (!row)
        return fail(StartErr::UnknownDungeon,
                    "unknown dungeon '" + dungeonToken + "' — see .dc test list");

    DcTestDifficulty::Resolved const difficulty =
        DcTestDungeonRegistry::ResolveDifficulty(*row, heroic, raidDiff);
    if (!difficulty.err.empty())
        return fail(StartErr::UnknownDungeon, difficulty.err);

    // The instance's own player cap at this difficulty (Karazhan 10, Gruul 25,
    // Ulduar 10 or 25 by diff=): the core refuses entry past it, so an
    // oversized run would strand the overflow at the door.
    uint32 const cap = DcTestDungeonRegistry::MaxPlayers(*row, difficulty.value);
    size = DcTestDifficulty::DefaultSize(size, raidDiff, cap, static_cast<uint32>(DcTestComp::kMaxPartySize));
    uint32 const runSize = size ? size : static_cast<uint32>(DcTestComp::kPartySize);
    if (!DcTestDungeonRegistry::SizeFits(runSize, cap))
        return fail(StartErr::UnknownDungeon,
                    "'" + std::string(row->token) + "' admits at most " + std::to_string(cap) +
                    " players" + DcTestDifficulty::Label(false, raidDiff) +
                    " (size=" + std::to_string(runSize) + ")");

    if (!gm || !GET_PLAYERBOT_MGR(gm))
        return fail(StartErr::NoMgr, "no playerbot manager on this account");

    // Concurrency cap (0 = unlimited). World-thread read, no lock.
    uint32 const maxConcurrent = DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.MaxConcurrent");
    if (maxConcurrent != 0 && _runs.size() >= maxConcurrent)
        return fail(StartErr::CapHit,
                    "max concurrent test runs reached (" + std::to_string(maxConcurrent) +
                    ") — .dc test stop <run> first");

    // No Playerbots.MaxAddedBots check: the harness's own adds are exempt
    // from it (see DcTestRunJob::Create), so it no longer bounds how many runs
    // can be in flight.

    // Create picks slot guids skipping _reservedGuids (all synchronous on the
    // world thread — no TOCTOU with other runs).
    std::string err;
    std::unique_ptr<DcTestRunJob> job =
        DcTestRunJob::Create(gm, *row, levelOverride, seed, size, heroic, gear, _reservedGuids,
                             planId, &err, raidDiff);
    if (!job)
        return fail(StartErr::PoolExhausted, err);
    job->SetPullCap(pullCap);

    if (runIdOut)
        *runIdOut = job->RunId();

    // Reserve the slot guids for the life of the run (covers both the async
    // login and the async logout windows — released only at job erase).
    Reserve(job->BotGuids());

    std::string const started = "Test run started: " + job->StatusLine();
    {
        std::lock_guard<std::mutex> lock(_runsMutex);
        _runs.push_back(std::move(job));
    }
    if (msg)
        *msg = started;
    return true;
}

bool DcTestRunManager::StartLab(Player* gm, std::string const& dungeonToken, uint32 levelOverride, uint32 seed,
                                bool heroic, DcTestGearTiers::Spec const& gear,
                                std::vector<DcTestComp::Slot> const& comp,
                                std::shared_ptr<DcTestRunJob::LabDriver> driver, std::string* msg,
                                StartErr* errOut, std::string* runIdOut)
{
    if (errOut)
        *errOut = StartErr::None;
    auto fail = [&](StartErr kind, std::string const& why) -> bool
    {
        if (msg)
            *msg = "Lab party not started: " + why;
        if (errOut)
            *errOut = kind;
        return false;
    };

    DcTestDungeonRegistry::Row const* row = DcTestDungeonRegistry::Find(dungeonToken);
    if (!row)
        return fail(StartErr::UnknownDungeon, "unknown dungeon '" + dungeonToken + "' — see .dc test list");
    if (heroic && row->heroicLevel == 0)
        return fail(StartErr::UnknownDungeon, "'" + std::string(row->token) + "' has no heroic mode");
    if (uint32 const cap = DcTestDungeonRegistry::MaxPlayers(*row, heroic ? 1u : 0u);
        !DcTestDungeonRegistry::SizeFits(static_cast<uint32>(comp.size()), cap))
        return fail(StartErr::UnknownDungeon, "'" + std::string(row->token) + "' admits at most " +
                                                  std::to_string(cap) + " players");
    if (!gm || !GET_PLAYERBOT_MGR(gm))
        return fail(StartErr::NoMgr, "no playerbot manager on this account");
    uint32 const maxConcurrent = DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.MaxConcurrent");
    if (maxConcurrent != 0 && _runs.size() >= maxConcurrent)
        return fail(StartErr::CapHit, "max concurrent test runs reached (" + std::to_string(maxConcurrent) + ")");

    uint32 const level = levelOverride ? std::min<uint32>(levelOverride, 80u)
                                       : (heroic ? row->heroicLevel : row->recommendedLevel);
    std::string err;
    std::unique_ptr<DcTestRunJob> job =
        DcTestRunJob::CreateLab(gm, *row, level, seed, heroic, gear, comp, std::move(driver), _reservedGuids, &err);
    if (!job)
        return fail(StartErr::PoolExhausted, err);
    if (runIdOut)
        *runIdOut = job->RunId();
    Reserve(job->BotGuids());
    std::string const started = "Lab party started: " + job->StatusLine();
    {
        std::lock_guard<std::mutex> lock(_runsMutex);
        _runs.push_back(std::move(job));
    }
    if (msg)
        *msg = started;
    return true;
}

bool DcTestRunManager::StartRoster(Player* gm, std::string const& dungeonToken,
                                   std::string const& partySpec, bool heroic, std::string* msg,
                                   std::string const& planId, StartErr* errOut,
                                   std::string* runIdOut,
                                   std::optional<DcTestDifficulty::Raid> raidDiff, uint32 pullCap)
{
    if (errOut)
        *errOut = StartErr::None;

    auto fail = [&](StartErr kind, std::string const& why) -> bool
    {
        if (msg)
            *msg = "Test run not started: " + why;
        if (errOut)
            *errOut = kind;
        return false;
    };

    DcTestDungeonRegistry::Row const* row = DcTestDungeonRegistry::Find(dungeonToken);
    if (!row)
        return fail(StartErr::UnknownDungeon,
                    "unknown dungeon '" + dungeonToken + "' — see .dc test list");

    DcTestDifficulty::Resolved const difficulty =
        DcTestDungeonRegistry::ResolveDifficulty(*row, heroic, raidDiff);
    if (!difficulty.err.empty())
        return fail(StartErr::UnknownDungeon, difficulty.err);

    if (!gm || !GET_PLAYERBOT_MGR(gm))
        return fail(StartErr::NoMgr, "no playerbot manager on this account");

    uint32 const maxConcurrent = DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.MaxConcurrent");
    if (maxConcurrent != 0 && _runs.size() >= maxConcurrent)
        return fail(StartErr::CapHit,
                    "max concurrent test runs reached (" + std::to_string(maxConcurrent) +
                    ") — .dc test stop <run> first");

    // Roster members log in masterless (AddPlayerBot with masterAccountId 0),
    // which Playerbots.MaxAddedBots never applied to in the first place.

    DcTestRoster::Result const parsed = DcTestRoster::Parse(partySpec);
    if (parsed.kind != DcTestRoster::Kind::Ok)
        return fail(StartErr::BadRoster, parsed.detail);

    if (uint32 const cap = DcTestDungeonRegistry::MaxPlayers(*row, difficulty.value);
        !DcTestDungeonRegistry::SizeFits(parsed.members.size(), cap))
        return fail(StartErr::BadRoster,
                    "'" + std::string(row->token) + "' admits at most " + std::to_string(cap) +
                    " players" + DcTestDifficulty::Label(false, raidDiff) + " (the roster names " +
                    std::to_string(parsed.members.size()) + ")");

    std::vector<DcTestRunJob::RosterEntry> roster;
    roster.reserve(parsed.members.size());
    uint32 team = 0;
    bool teamKnown = false;

    for (DcTestRoster::Member const& m : parsed.members)
    {
        // The cache is keyed by the stored (capitalised) name; accept whatever
        // case the Command Deck or the typist used.
        std::string name = m.name;
        normalizePlayerName(name);
        ObjectGuid const guid = sCharacterCache->GetCharacterGuidByName(name);
        if (!guid)
            return fail(StartErr::BadRoster, "no character named '" + m.name + "'");

        // A human playing the character wins: AddPlayerBot no-ops on a connected
        // character, so without this the run would sit out its spawn timeout.
        if (ObjectAccessor::FindConnectedPlayer(guid))
            return fail(StartErr::CharacterOnline,
                        "'" + name + "' is logged in — a roster character must be offline");

        if (_reservedGuids.find(guid) != _reservedGuids.end())
            return fail(StartErr::CharacterBusy,
                        "'" + name + "' is already in another live test run");

        // GetCharacterTeamByGuid returns TeamId, and 0 both for Alliance and for
        // an unknown guid — safe here only because the guid resolved above.
        uint32 const memberTeam = sCharacterCache->GetCharacterTeamByGuid(guid);
        if (!teamKnown)
        {
            team = memberTeam;
            teamKnown = true;
        }
        else if (memberTeam != team)
            return fail(StartErr::FactionMismatch,
                        "'" + name + "' is not the same faction as the rest of the roster — "
                        "a cross-faction party cannot be grouped");

        roster.push_back({guid, name, m.role});
    }

    std::string err;
    std::unique_ptr<DcTestRunJob> job =
        DcTestRunJob::CreateFromRoster(gm, *row, heroic, roster, planId, &err, raidDiff);
    if (!job)
        return fail(StartErr::BadRoster, err);
    job->SetPullCap(pullCap);

    if (runIdOut)
        *runIdOut = job->RunId();

    Reserve(job->BotGuids());

    DcTestRunJob const* const started = job.get();
    {
        std::lock_guard<std::mutex> lock(_runsMutex);
        _runs.push_back(std::move(job));
    }
    AdmitLogins();
    if (msg)
        *msg = "Test run started: " + started->StatusLine();
    return true;
}

bool DcTestRunManager::StartPool(Player* gm, std::string const& dungeonToken, std::string const& pool,
                                 bool heroic, std::string* msg, std::string const& planId, StartErr* errOut,
                                 std::string* runIdOut, uint32 size,
                                 std::optional<DcTestDifficulty::Raid> raidDiff, uint32 pullCap)
{
    if (errOut)
        *errOut = StartErr::None;

    auto fail = [&](StartErr kind, std::string const& why) -> bool
    {
        if (msg)
            *msg = "Test run not started: " + why;
        if (errOut)
            *errOut = kind;
        return false;
    };

    if (std::string const bad = DcRosterPool::ValidatePoolName(pool); !bad.empty())
        return fail(StartErr::BadPool, bad);

    DcTestDungeonRegistry::Row const* row = DcTestDungeonRegistry::Find(dungeonToken);
    if (!row)
        return fail(StartErr::UnknownDungeon,
                    "unknown dungeon '" + dungeonToken + "' — see .dc test list");

    DcTestDifficulty::Resolved const difficulty =
        DcTestDungeonRegistry::ResolveDifficulty(*row, heroic, raidDiff);
    if (!difficulty.err.empty())
        return fail(StartErr::UnknownDungeon, difficulty.err);

    if (!gm || !GET_PLAYERBOT_MGR(gm))
        return fail(StartErr::NoMgr, "no playerbot manager on this account");

    uint32 const maxConcurrent = DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.MaxConcurrent");
    if (maxConcurrent != 0 && _runs.size() >= maxConcurrent)
        return fail(StartErr::CapHit,
                    "max concurrent test runs reached (" + std::to_string(maxConcurrent) +
                    ") — .dc test stop <run> first");

    uint32 const cap = DcTestDungeonRegistry::MaxPlayers(*row, difficulty.value);
    uint32 runSize = DcTestDifficulty::DefaultSize(size, raidDiff, cap,
                                                   static_cast<uint32>(DcTestComp::kMaxPartySize));
    if (!runSize)
        runSize = cap ? std::min<uint32>(cap, static_cast<uint32>(DcTestComp::kMaxPartySize))
                      : static_cast<uint32>(DcTestComp::kPartySize);
    if (!DcTestDungeonRegistry::SizeFits(runSize, cap))
        return fail(StartErr::BadPool,
                    "'" + std::string(row->token) + "' admits at most " + std::to_string(cap) +
                    " players" + DcTestDifficulty::Label(false, raidDiff) + " (size=" + std::to_string(runSize) + ")");

    DcRosterPool::Record rec;
    std::string why;
    switch (DcRosterManager::Instance().LoadForRun(pool, &rec, &why))
    {
        case DcRosterManager::LoadResult::Ok:
            break;
        case DcRosterManager::LoadResult::Busy:
            return fail(StartErr::PoolBusy, why);
        case DcRosterManager::LoadResult::Missing:
            return fail(StartErr::BadPool, why);
    }

    DcRosterPick::Comp const* declared = DcRosterPick::CompFor(row->comps, runSize, difficulty.heroic);
    DcRosterPick::Comp const comp = declared ? *declared : DcRosterPick::DefaultComp(runSize);

    std::vector<DcRosterPick::Member> members;
    members.reserve(rec.members.size());
    for (DcRosterPool::MemberRecord const& m : rec.members)
    {
        DcRosterPick::Member pm;
        pm.name = m.name;
        pm.classId = m.classId;
        pm.spec = m.spec;
        std::optional<DcRosterPick::Role> const role = DcRosterPick::ParseRole(m.role);
        pm.role = role.value_or(DcRosterPick::Role::Dps);
        pm.usable = m.provisioned && m.guid && role.has_value();
        members.push_back(pm);
    }

    DcRosterPick::Result const picked = DcRosterPick::Pick(members, comp, runSize);
    if (!picked.ok)
        return fail(StartErr::BadPool, "pool '" + pool + "' cannot field " + row->token + " at " +
                                           std::to_string(runSize) + " (" + (declared ? "row" : "default") +
                                           " comp): " + picked.err);

    std::vector<DcTestRunJob::RosterEntry> roster;
    roster.reserve(picked.picked.size());
    for (std::size_t idx : picked.picked)
    {
        DcRosterPool::MemberRecord const& m = rec.members[idx];
        ObjectGuid const guid(m.guid);
        if (ObjectAccessor::FindConnectedPlayer(guid))
            return fail(StartErr::CharacterOnline, "pool member '" + m.name + "' is logged in");
        if (_reservedGuids.find(guid) != _reservedGuids.end())
            return fail(StartErr::CharacterBusy, "pool member '" + m.name + "' is already in another live test run");
        roster.push_back({guid, m.name, DcRosterPick::RoleToken(members[idx].role)});
    }

    std::string err;
    std::unique_ptr<DcTestRunJob> job =
        DcTestRunJob::CreateFromRoster(gm, *row, heroic, roster, planId, &err, raidDiff);
    if (!job)
        return fail(StartErr::BadPool, err);
    job->AttachPool(pool, rec.ilvl, rec.tier);
    job->SetPullCap(pullCap);

    if (runIdOut)
        *runIdOut = job->RunId();

    Reserve(job->BotGuids());

    DcTestRunJob const* const started = job.get();
    {
        std::lock_guard<std::mutex> lock(_runsMutex);
        _runs.push_back(std::move(job));
    }
    AdmitLogins();
    if (msg)
        *msg = "Test run started: " + started->StatusLine() + ", " + (declared ? "row" : "default") + " comp " +
               std::to_string(comp.tanks) + "T/" + std::to_string(comp.healers) + "H";
    return true;
}

bool DcTestRunManager::WatchTarget(std::string const& selector, ObjectGuid* tankOut,
                                   std::string* msg, std::string* tokenOut) const
{
    std::vector<DcTestRunSelect::RunRef> refs;
    refs.reserve(_runs.size());
    for (auto const& job : _runs)
        refs.push_back({job->RunId(), job->DungeonToken()});

    DcTestRunSelect::Result const res = DcTestRunSelect::Resolve(selector, refs);
    switch (res.kind)
    {
        case DcTestRunSelect::Kind::NoRuns:
            if (msg)
                *msg = "no test run active";
            return false;
        case DcTestRunSelect::Kind::Ambiguous:
            if (msg)
                *msg = "multiple test runs active — specify a runId or dungeon token:\n" +
                       ListActiveRuns();
            return false;
        case DcTestRunSelect::Kind::NotFound:
            if (msg)
                *msg = "no run matches '" + selector + "' — active runs:\n" + ListActiveRuns();
            return false;
        case DcTestRunSelect::Kind::All:
        case DcTestRunSelect::Kind::Matched:
            break;
    }

    // A camera can only sit in one instance. "all", or a token matching several
    // runs, is a question with no single answer — say so instead of guessing.
    if (res.indices.size() != 1)
    {
        if (msg)
            *msg = "'" + selector + "' matches " + std::to_string(res.indices.size()) +
                   " runs — watch one at a time:\n" + ListActiveRuns();
        return false;
    }

    DcTestRunJob const* job = _runs[res.indices.front()].get();
    if (tankOut)
        *tankOut = job->TankGuid();
    if (tokenOut)
        *tokenOut = job->DungeonToken();
    if (msg)
        *msg = job->RunId() + " (" + job->DungeonToken() + ")";
    return true;
}

bool DcTestRunManager::NextWatchTarget(Player* watcher, ObjectGuid* tankOut,
                                       std::string* msg, std::string* tokenOut) const
{
    if (!watcher)
    {
        if (msg)
            *msg = "no watcher";
        return false;
    }

    // Watchable = the tank is in world and can be sat on right now. A run that
    // is still logging its party in is simply not in the tour yet.
    std::vector<DcTestRunJob const*> watchable;
    std::size_t current = DcTestRunSelect::kNone;
    watchable.reserve(_runs.size());
    for (auto const& job : _runs)
    {
        Player* tank = ObjectAccessor::FindConnectedPlayer(job->TankGuid());
        if (!tank || !tank->IsInWorld())
            continue;

        // Same map copy = this is the run the watcher is on. Compared by
        // Map*, which is per-instance, so two runs of the same dungeon are
        // never confused for each other.
        if (watcher->IsInWorld() && tank->GetMap() == watcher->GetMap())
            current = watchable.size();
        watchable.push_back(job.get());
    }

    std::size_t const next = DcTestRunSelect::NextWatchIndex(watchable.size(), current);
    if (next == DcTestRunSelect::kNone)
    {
        if (msg)
            *msg = watchable.empty()
                       ? (_runs.empty() ? "no test run active"
                                        : "no test run has a tank in world yet — try again in a moment")
                       : "only one test run is live and you are already watching it";
        return false;
    }

    DcTestRunJob const* job = watchable[next];
    if (tankOut)
        *tankOut = job->TankGuid();
    if (tokenOut)
        *tokenOut = job->DungeonToken();
    if (msg)
        *msg = job->RunId() + " (" + job->DungeonToken() + ")" +
               " — run " + std::to_string(next + 1) + " of " +
               std::to_string(watchable.size());
    return true;
}

bool DcTestRunManager::Stop(std::string const& selector, std::string* msg)
{
    std::vector<DcTestRunSelect::RunRef> refs;
    refs.reserve(_runs.size());
    for (auto const& job : _runs)
        refs.push_back({job->RunId(), job->DungeonToken()});

    DcTestRunSelect::Result const res = DcTestRunSelect::Resolve(selector, refs);
    switch (res.kind)
    {
        case DcTestRunSelect::Kind::NoRuns:
            if (msg)
                *msg = "no test run active";
            return false;
        case DcTestRunSelect::Kind::Ambiguous:
            if (msg)
                *msg = "multiple test runs active — specify a runId, dungeon token, or 'all':\n" +
                       ListActiveRuns();
            return false;
        case DcTestRunSelect::Kind::NotFound:
            if (msg)
                *msg = "no run matches '" + selector + "' — active runs:\n" + ListActiveRuns();
            return false;
        case DcTestRunSelect::Kind::All:
        case DcTestRunSelect::Kind::Matched:
            break;
    }

    std::string acc;
    for (std::size_t idx : res.indices)
    {
        DcTestRunJob* job = _runs[idx].get();
        if (job->Done())
            continue;  // already torn down this tick, awaiting erase
        if (job->IsMonitoring() || job->InLabStage())
            job->RequestAbort("aborted by .dc test stop");
        else
            job->AbortSetup("aborted by .dc test stop");  // synchronous FailSetup -> Teardown
        if (!acc.empty())
            acc += '\n';
        acc += "aborting " + job->RunId() + " (" + job->DungeonToken() + ")";
    }
    if (msg)
        *msg = acc;
    return true;
}

void DcTestRunManager::Reserve(std::vector<ObjectGuid> const& guids)
{
    std::lock_guard<std::mutex> lock(_reservedMutex);
    for (ObjectGuid const& g : guids)
        _reservedGuids.insert(g);
}

std::string DcTestRunManager::ListActiveRuns() const
{
    std::string out;
    for (auto const& job : _runs)
    {
        if (!out.empty())
            out += '\n';
        out += "  " + job->StatusLine();
    }
    return out;
}

bool DcTestRunManager::EnableTrace(std::string const& runId)
{
    for (std::unique_ptr<DcTestRunJob> const& job : _runs)
        if (job->RunId() == runId)
        {
            job->EnableTrace();
            return true;
        }
    return false;
}

std::string DcTestRunManager::StatusText() const
{
    if (_runs.empty())
        return "no test runs active";

    uint32 const maxConcurrent = DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.MaxConcurrent");
    std::string out = std::to_string(_runs.size()) +
                      (_runs.size() == 1 ? " test run active" : " test runs active") + " (max " +
                      (maxConcurrent == 0 ? std::string("unlimited") : std::to_string(maxConcurrent)) +
                      "):";
    for (auto const& job : _runs)
        out += "\n  " + job->StatusLine();
    return out;
}

uint32 DcTestRunManager::CapHeadroom() const
{
    uint32 const maxConcurrent = DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.MaxConcurrent");
    if (maxConcurrent == 0)
        return std::numeric_limits<uint32>::max();
    return maxConcurrent > _runs.size() ? maxConcurrent - static_cast<uint32>(_runs.size()) : 0;
}

void DcTestRunManager::Tick(uint32 diff)
{
    SweepStrayLogins(diff);

    // A plan in a between-runs window (backoff, or all children just finished)
    // has zero jobs here but must keep the live heartbeat fresh — otherwise
    // the dashboard reads the file as stale mid-campaign.
    bool const plansActive = DcTestPlanManager::Instance().HasActivePlans();
    if (_runs.empty() && !plansActive)
    {
        // One final active:false write on the tick everything drained, so the
        // dashboard flips at once rather than waiting out the staleness window.
        if (_liveWasActive)
        {
            _liveWasActive = false;
            WriteLiveStatus();
        }
        return;
    }
    _liveWasActive = true;

    if (!_runs.empty())
    {
        AdmitLogins();

        // One factory-provision roll per world tick realm-wide
        // (DcProvisionBudget, re-armed once per tick by the module's global
        // hook); the rotating offset gives each run a fair first crack at it.
        std::size_t const n = _runs.size();
        for (std::size_t k = 0; k < n; ++k)
            _runs[(_provisionRR + k) % n]->Tick(diff);
        _provisionRR = (_provisionRR + 1) % n;

        // Erase finished jobs, releasing their reserved guids first and handing
        // plan children's outcomes to the plan scheduler. Hold the lock across
        // the whole pass so an observer thread can't be mid-callback on a job
        // we destroy.
        std::lock_guard<std::mutex> lock(_runsMutex);
        for (auto it = _runs.begin(); it != _runs.end();)
        {
            if ((*it)->Done())
            {
                if (!(*it)->PlanId().empty())
                {
                    DcTestRunRecord::Record const& rec = (*it)->RecordData();
                    DcTestPlan::RunOutcome outcome;
                    outcome.runId = rec.runId;
                    outcome.result = rec.result;
                    outcome.failReason = rec.failReason;
                    outcome.durationS = rec.durationS;
                    outcome.bossesKilled = rec.bossesKilled;
                    outcome.bossesTotal = rec.bossesTotal;
                    outcome.bossRoster = rec.bossRoster;
                    outcome.wipeOpponent = rec.wipeOpponent;
                    outcome.wipeOnBoss = rec.wipeOnBoss;
                    for (DcTestRunRecord::BossKill const& kill : rec.bossTimeline)
                        if (kill.via == "mask")
                            outcome.bossKills.push_back(kill.name);
                    outcome.pulls.reserve(rec.pulls.size());
                    for (DcTestRunRecord::PullEntry const& p : rec.pulls)
                        outcome.pulls.push_back({p.predictedCount, p.observedMax,
                                                 p.advanced, p.wipedHere});
                    DcTestPlanManager::Instance().OnRunFinished((*it)->PlanId(),
                                                                std::move(outcome));
                }
                {
                    std::lock_guard<std::mutex> reservedLock(_reservedMutex);
                    for (ObjectGuid const& g : (*it)->BotGuids())
                        _reservedGuids.erase(g);
                }
                for (DcTestRunJob::LeftBehind const& left : (*it)->LoginsLeftBehind())
                    _strayLogins[left.guid] = {left.guildBefore, kStrayLoginWaitMs};
                it = _runs.erase(it);
            }
            else
                ++it;
        }
    }

    // Live-status throttle: every ~2s while runs or plans exist. The final
    // active:false write happens above, on the first fully-idle tick.
    _liveAccumMs += diff;
    if (_liveAccumMs >= 2000)
    {
        _liveAccumMs = 0;
        WriteLiveStatus();
    }
}

void DcTestRunManager::AdmitLogins()
{
    uint32 const window = DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.LoginWindow");
    uint32 inFlight = 0;
    for (std::unique_ptr<DcTestRunJob> const& job : _runs)
        inFlight += job->LoginsInFlight();

    for (std::unique_ptr<DcTestRunJob> const& job : _runs)
    {
        if (!job->AwaitingLogins())
            continue;
        if (window != 0 && inFlight != 0 && inFlight + job->PartySize() > window)
            return;
        job->IssueLogins(inFlight);
        inFlight += job->PartySize();
    }
}

void DcTestRunManager::SweepStrayLogins(uint32 diff)
{
    if (_strayLogins.empty())
        return;
    _strayAccumMs += diff;
    if (_strayAccumMs < kStraySweepMs)
        return;
    uint32 const elapsed = _strayAccumMs;
    _strayAccumMs = 0;

    for (auto it = _strayLogins.begin(); it != _strayLogins.end();)
    {
        ObjectGuid const guid = it->first;
        Player* bot = sRandomPlayerbotMgr.GetPlayerBot(guid);
        if (IsReserved(guid) || DcRosterManager::Instance().Holds(guid) ||
            (bot && sRandomPlayerbotMgr.IsRandomBot(bot)))
            it = _strayLogins.erase(it);
        else if (bot && bot->IsInWorld() && GET_PLAYERBOT_AI(bot))
        {
            LOG_INFO("playerbots.dungeonclear", "TESTRUN logging out {}, whose login finished after its run gave up",
                     bot->GetName());
            DcBotProvisioning::UndoLoginGuild(bot, it->second.guildBefore, "TESTRUN");
            sRandomPlayerbotMgr.LogoutPlayerBot(guid);
            it = _strayLogins.erase(it);
        }
        else if (it->second.waitMs <= elapsed)
            it = _strayLogins.erase(it);
        else
        {
            it->second.waitMs -= elapsed;
            ++it;
        }
    }
}

void DcTestRunManager::WriteLiveStatus()
{
    std::vector<DcTestRunLive::RunSnapshot> snaps;
    {
        std::lock_guard<std::mutex> lock(_runsMutex);
        snaps.reserve(_runs.size());
        for (auto const& job : _runs)
            snaps.push_back(job->Snapshot());
    }

    std::string const json = DcTestRunLive::Build(NowUnixMs() / 1000, snaps,
                                                  DcTestPlanManager::Instance().Snapshots());
    std::ofstream f(DcTestRunRecord::LivePath(), std::ios::out | std::ios::trunc);
    if (!f.is_open())
        return;
    f << json << '\n';
}

void DcTestRunManager::OnRunDisabled(Player* leader, std::string const& reason)
{
    if (!leader)
        return;
    ObjectGuid const guid = leader->GetGUID();

    std::lock_guard<std::mutex> lock(_runsMutex);
    for (auto const& job : _runs)
        if (job->TankGuid() == guid && job->IsMonitoring())
        {
            job->OnRunDisabled(reason);
            return;
        }
}

void DcTestRunManager::OnLoot(Player* looter, DcTestRunRecord::LootEntry const& entry)
{
    if (!looter)
        return;
    ObjectGuid const guid = looter->GetGUID();

    std::lock_guard<std::mutex> lock(_runsMutex);
    for (auto const& job : _runs)
    {
        if (!job->IsMonitoring())
            continue;
        std::vector<ObjectGuid> const members = job->BotGuids();
        if (std::find(members.begin(), members.end(), guid) != members.end())
        {
            job->OnLoot(entry);
            return;
        }
    }
}

void DcTestRunManager::OnStatusPayload(ObjectGuid tank, std::string const& payload)
{
    std::lock_guard<std::mutex> lock(_runsMutex);
    for (auto const& job : _runs)
        if (job->TankGuid() == tank)
        {
            job->OnStatusPayload(payload);
            return;
        }
}
