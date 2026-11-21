/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcTestRepull.h"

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
        return f.alive && !f.inCombat && !f.returning;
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
        engaged = false;
        allDeadMs = 0;
        overMs = 0;
    }

    void Tracker::PullStarted()
    {
        ++pulls;
        Enter(Phase::Pulling);
    }

    Action Tracker::Step(Sample const& s, std::uint32_t dtMs, std::uint32_t cap, bool gossipStart,
                         std::uint32_t wipeGraceMs)
    {
        phaseMs += dtMs;
        bool const bossFighting = s.encounterInProgress || (s.focus.alive && s.focus.inCombat);

        switch (phase)
        {
            case Phase::Prepare:
            {
                if (bossFighting)
                {
                    PullStarted();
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
                    return Action::Revive;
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
                if (phaseMs - refreshedAtMs < kSettleMs)
                    return Action::None;
                if (pulls == 0 && phaseMs < firstStartMs)
                    return Action::None;
                if (!FocusReady(s.focus, gossipStart) || !s.gossipReady)
                    return Action::None;
                return Action::Start;
            }
            case Phase::Pulling:
            {
                engaged = engaged || bossFighting;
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
                    return Action::None;
                Action const ended = pulls >= cap ? Action::CapSpent : Action::Wipe;
                Enter(Phase::Resolving);
                return ended;
            }
            case Phase::Resolving:
            {
                // a gossip NPC coming back is how some encounters say they reset
                if (bossFighting || (s.focus.alive && s.focus.returning) || (gossipStart && !s.gossipReady))
                    return Action::None;
                Enter(Phase::Prepare);
                revived = true;
                return Action::Revive;
            }
        }
        return Action::None;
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
