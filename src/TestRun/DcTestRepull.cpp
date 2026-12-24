/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcTestRepull.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <utility>

namespace DcTestRepull
{
    std::optional<std::uint32_t> ParsePullCap(std::string_view text)
    {
        if (text.empty() || text.size() > 3)
            return std::nullopt;
        std::uint32_t n = 0;
        for (char c : text)
        {
            if (c < '0' || c > '9')
                return std::nullopt;
            n = n * 10 + static_cast<std::uint32_t>(c - '0');
        }
        if (n < 1 || n > kMaxPullCap)
            return std::nullopt;
        return n;
    }

    bool FocusReady(Focus const& f, bool gossipStart)
    {
        if (!f.present)
            return gossipStart;
        return f.alive && f.packWhole && !f.inCombat && !f.returning && (!f.requireAttackable || f.attackable);
    }

    bool EngageReady(Focus const& f)
    {
        return f.alive && f.attackable && !f.inCombat && !f.returning;
    }

    bool BossFighting(Sample const& s)
    {
        return s.encounterInProgress || (s.focus.alive && s.focus.inCombat);
    }

    char const* PhaseName(Phase p)
    {
        switch (p)
        {
            case Phase::Prepare:   return "preparing";
            case Phase::Pulling:   return "pulling";
            case Phase::Resolving: return "resetting";
        }
        return "?";
    }

    void Tracker::Enter(Phase p)
    {
        phase = p;
        phaseMs = 0;
        revived = false;
        revivedAtMs = 0;
        refreshed = false;
        refreshing = false;
        refreshedAtMs = 0;
        startRetryAtMs = 0;
        engaged = false;
        focusEngaged = false;
        allDeadMs = 0;
        overMs = 0;
        enterAided = false;
        enterAidedAtMs = 0;
        packRespawned = false;
        packRespawnedAtMs = 0;
        boardSent = false;
        transportBoardSent = false;
        transportBoardSentAtMs = 0;
        aboardSeen = false;
        aboardFromMs = 0;
        blessWaiting = false;
        blessWaitFromMs = 0;
    }

    void Tracker::PullStarted(bool fighting)
    {
        ++pulls;
        Enter(Phase::Pulling);
        engaged = fighting;
    }

    void Tracker::StartRefused()
    {
        startRetryAtMs = phaseMs + kStartRetryMs;
    }

    std::uint32_t Tracker::StartRetryInMs() const
    {
        return phaseMs < startRetryAtMs ? startRetryAtMs - phaseMs : 0;
    }

    Action Tracker::Step(Sample const& s, std::uint32_t dtMs, std::uint32_t cap, bool gossipStart,
                         std::uint32_t wipeGraceMs)
    {
        phaseMs += dtMs;
        bool const bossFighting = BossFighting(s);

        switch (phase)
        {
            case Phase::Prepare:
            {
                if (bossFighting)
                {
                    PullStarted();
                    focusEngaged = s.focus.inCombat;
                    return Action::Engaged;
                }
                if (s.anyDead)
                {
                    if (revived && phaseMs - revivedAtMs < kReviveRetryMs)
                        return Action::None;
                    revived = true;
                    revivedAtMs = phaseMs;
                    refreshed = false;
                    refreshing = false;
                    boardSent = false;
                    transportBoardSent = false;
                    aboardSeen = false;
                    blessWaiting = false;
                    return Action::Revive;
                }
                if (s.transportReady && s.allAboard && !aboardSeen)
                {
                    aboardSeen = true;
                    aboardFromMs = phaseMs;
                }
                if (!s.allReady)
                    return Action::None;
                if (!refreshed)
                {
                    refreshed = true;
                    refreshing = true;
                    return Action::Refresh;
                }
                if (refreshing)
                {
                    if (s.refreshPending)
                        return Action::None;
                    refreshing = false;
                    refreshedAtMs = phaseMs;
                }
                if (!Settled())
                    return Action::None;
                if (!FocusReady(s.focus, gossipStart))
                    return Action::None;
                if (!blessWaiting)
                {
                    blessWaiting = true;
                    blessWaitFromMs = phaseMs;
                }
                if (!s.gossipReady || s.preStepPending || !s.seatedReady || !s.transportReady || !s.allAboard ||
                    StartRetryInMs() != 0 || ItemHolds(s) || BlessingsHold(s))
                    return Action::None;
                return Action::Start;
            }
            case Phase::Pulling:
            {
                engaged = engaged || bossFighting;
                // a focus somebody else pulled is never engaged again this pull, even out of combat
                focusEngaged = focusEngaged || s.focus.inCombat;
                if (s.killSeen)
                {
                    allDeadMs = 0;
                    overMs = 0;
                    return Action::None;
                }
                allDeadMs = s.anyAlive ? 0 : allDeadMs + dtMs;
                // a focus corpse with the encounter over is a kill whose credit
                // is late, not a wipe
                bool const focusCorpse = s.focus.present && !s.focus.alive;
                overMs = (engaged && !bossFighting && !focusCorpse) ? overMs + dtMs : 0;
                if (allDeadMs < wipeGraceMs && overMs < kEncounterOverMs)
                    return engageAfterGossip && gossipStart && !focusEngaged && EngageReady(s.focus)
                               ? Action::Engage
                               : Action::None;
                Action const ended = pulls >= cap ? Action::CapSpent : Action::Wipe;
                Enter(Phase::Resolving);
                return ended;
            }
            case Phase::Resolving:
            {
                // a gossip NPC coming back is how some encounters say they reset
                if (bossFighting || (s.focus.alive && s.focus.returning) || (gossipStart && !s.gossipReady) ||
                    !s.transportReady)
                    return Action::None;
                Enter(Phase::Prepare);
                revived = true;
                return Action::Revive;
            }
        }
        return Action::None;
    }

    EnterAid Tracker::EnterAidDue(Sample const& s) const
    {
        if (!focusOnEnter || phase != Phase::Prepare || !s.allReady)
            return EnterAid::None;
        if (enterAided && phaseMs - enterAidedAtMs < kEnterAidRetryMs)
            return EnterAid::None;
        if (!s.focus.present)
            return pulls > 0 || Settled() ? EnterAid::Replay : EnterAid::None;
        return s.focus.alive && !s.focus.attackable && !s.focus.inCombat ? EnterAid::Nudge : EnterAid::None;
    }

    bool Tracker::BoardDue(Sample const& s) const
    {
        return phase == Phase::Prepare && !boardSent && s.allReady && !s.seatedReady;
    }

    bool Tracker::TransportBoardDue(Sample const& s) const
    {
        return phase == Phase::Prepare && s.allReady && s.transportReady && !s.allAboard &&
               (!transportBoardSent || phaseMs - transportBoardSentAtMs >= kTransportBoardRetryMs);
    }

    void Tracker::MarkTransportBoardSent()
    {
        transportBoardSent = true;
        transportBoardSentAtMs = phaseMs;
    }

    bool Tracker::AsksBlessings(Sample const& s) const
    {
        return phase == Phase::Prepare && refreshed && s.allReady && !s.refreshPending;
    }

    void Tracker::EnterAidGiven()
    {
        enterAided = true;
        enterAidedAtMs = phaseMs;
    }

    bool Tracker::PackRespawnDue(Sample const& s) const
    {
        return phase == Phase::Prepare && !s.focus.packWhole &&
               (!packRespawned || phaseMs - packRespawnedAtMs >= kPackRespawnRetryMs);
    }

    void Tracker::MarkPackRespawned()
    {
        packRespawned = true;
        packRespawnedAtMs = phaseMs;
    }

    bool Tracker::Settled() const
    {
        return phase == Phase::Prepare && refreshed && !refreshing && phaseMs - refreshedAtMs >= kSettleMs &&
               (pulls > 0 || phaseMs >= firstStartMs);
    }

    std::uint32_t Tracker::SettledForMs() const
    {
        if (!Settled())
            return 0;
        return phaseMs - std::max(refreshedAtMs + kSettleMs, pulls > 0 ? 0u : firstStartMs);
    }

    StartHold Tracker::Holds(Sample const& s, bool gossipStart) const
    {
        StartHold h;
        if (!Settled())
            return h;
        h.members = !s.allReady;
        h.focus = !FocusReady(s.focus, gossipStart);
        h.gossip = !s.gossipReady;
        h.preStep = s.preStepPending;
        h.seated = !s.seatedReady;
        h.retry = StartRetryInMs() != 0;
        h.blessings = BlessingsHold(s);
        h.transport = !s.transportReady;
        h.aboard = !s.allAboard;
        h.item = ItemHolds(s);
        return h;
    }

    std::string DescribeHold(StartHold const& hold, std::size_t lacks, std::uint32_t blessWaitMs)
    {
        std::string out;
        auto const add = [&out](bool held, std::string const& what)
        {
            if (held)
                out += (out.empty() ? "" : ", ") + what;
        };
        add(hold.members, "members");
        add(hold.focus, "focus");
        add(hold.gossip, "gossip NPC");
        add(hold.preStep, "object use");
        add(hold.seated, "vehicles");
        add(hold.transport, "transport");
        add(hold.aboard, "members aboard");
        add(hold.item, "equipped item");
        add(hold.retry, "start retry");
        add(hold.blessings, "blessings (" + std::to_string(lacks) + " missing, " +
                                std::to_string(blessWaitMs / 1000) + "s of " + std::to_string(kBlessWaitMs / 1000) +
                                "s)");
        return out;
    }

    std::vector<BlessingLack> BlessingLacks(std::vector<PaladinPlan> const& plans)
    {
        std::vector<BlessingLack> lacks;
        for (PaladinPlan const& plan : plans)
        {
            bool castListed = plan.castBlessing.empty();
            for (PlannedBlessing const& planned : plan.planned)
            {
                if (planned.given)
                    continue;
                lacks.push_back({planned.blessing, plan.paladin, planned.member});
                castListed = castListed ||
                             (planned.blessing == plan.castBlessing && planned.member == plan.castTarget);
            }
            if (!castListed)
                lacks.push_back({plan.castBlessing, plan.paladin, plan.castTarget});
        }
        return lacks;
    }

    std::string DescribeLacks(std::vector<BlessingLack> const& lacks)
    {
        std::map<std::pair<std::string, std::string>, std::vector<std::string>> targets;
        for (BlessingLack const& lack : lacks)
            targets[{lack.blessing, lack.paladin}].push_back(lack.target);
        if (targets.empty())
            return "none";

        std::string out;
        for (auto& [from, names] : targets)
        {
            std::sort(names.begin(), names.end());
            out += (out.empty() ? "" : "; ") + from.first + " from " + from.second + ":";
            for (std::size_t i = 0; i < names.size(); ++i)
                out += (i ? ", " : " ") + names[i];
        }
        return out;
    }

    std::vector<Spot> LineSlots(Spot const& from, Spot const& to, std::size_t count)
    {
        std::vector<Spot> slots;
        slots.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            float const t = count == 1 ? 0.5f : static_cast<float>(i) / static_cast<float>(count - 1);
            slots.push_back(Spot{from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t,
                                 from.z + (to.z - from.z) * t, from.o});
        }
        return slots;
    }

    std::vector<std::size_t> LineRanks(Spot const& from, Spot const& to, std::vector<Spot> const& at)
    {
        float const dx = to.x - from.x;
        float const dy = to.y - from.y;
        std::vector<std::size_t> order(at.size());
        for (std::size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        auto const along = [&](std::size_t i) { return (at[i].x - from.x) * dx + (at[i].y - from.y) * dy; };
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return along(a) < along(b); });

        std::vector<std::size_t> rank(at.size());
        for (std::size_t slot = 0; slot < order.size(); ++slot)
            rank[order[slot]] = slot;
        return rank;
    }

    std::string DescribeVehiclesSeen(std::vector<VehicleSeen> const& seen)
    {
        struct Tally
        {
            std::uint32_t count = 0;
            std::uint32_t click = 0;
            std::uint32_t empty = 0;
            std::uint32_t sight = 0;
            float nearest = -1.f;
        };
        std::map<std::uint32_t, Tally> byEntry;
        for (VehicleSeen const& v : seen)
        {
            Tally& t = byEntry[v.entry];
            bool const empty = !v.inUse && v.freeSeats > 0;
            ++t.count;
            t.click += v.spellClick ? 1 : 0;
            t.empty += empty ? 1 : 0;
            t.sight += v.inSight ? 1 : 0;
            if (v.spellClick && empty && v.inSight && (t.nearest < 0.f || v.distance < t.nearest))
                t.nearest = v.distance;
        }
        if (byEntry.empty())
            return "none";

        std::string out;
        for (auto const& [entry, t] : byEntry)
        {
            out += (out.empty() ? "" : ", ") + std::to_string(entry) + " x" + std::to_string(t.count) + " (click " +
                   std::to_string(t.click) + ", empty " + std::to_string(t.empty) + ", in sight " +
                   std::to_string(t.sight);
            if (t.nearest >= 0.f)
            {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(t.nearest));
                out += std::string(", nearest boardable ") + buf + "yd";
            }
            out += ")";
        }
        return out;
    }

    std::string CountEntries(std::vector<std::uint32_t> const& entries)
    {
        std::map<std::uint32_t, std::uint32_t> counts;
        for (std::uint32_t entry : entries)
            ++counts[entry];
        if (counts.empty())
            return "none";

        std::string out;
        for (auto const& [entry, n] : counts)
            out += (out.empty() ? "" : ", ") + std::to_string(entry) + " x" + std::to_string(n);
        return out;
    }

    bool ReportGate::Pass(bool due, std::uint32_t dtMs, std::uint32_t periodMs)
    {
        sinceMs = std::min(periodMs, sinceMs + dtMs);
        if (!due || (passed && sinceMs < periodMs))
            return false;
        passed = true;
        sinceMs = 0;
        return true;
    }

    std::uint64_t RefreshGapMs(std::uint32_t costMs, std::uint32_t sharePct)
    {
        std::uint64_t const share = std::clamp<std::uint32_t>(sharePct, 1, kMaxRefreshSharePct);
        return static_cast<std::uint64_t>(costMs) * (kMaxRefreshSharePct - share) / share;
    }

    void RefreshTally::Add(std::string const& member, std::uint32_t costMs)
    {
        ++refreshed;
        totalMs += costMs;
        if (refreshed == 1 || costMs > slowestMs)
        {
            slowestMs = costMs;
            slowest = member;
        }
    }
}
