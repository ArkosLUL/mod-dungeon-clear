/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCTESTREPULL_H
#define _PLAYERBOT_DCTESTREPULL_H

#include <cstdint>
#include <optional>
#include <string_view>

// Pure kernel for re-pulling one raid boss in the same instance until the kill
// or `pulls=N`. DcTestRunJob feeds it a Sample per monitor step and carries out
// the Action it returns.
//
//   Prepare   DC held at the drop point: revive, refresh, settle, then start
//             once the boss is home. A boss that engages first is the pull.
//   Pulling   DC runs the fight, or stays held when the start summons the
//             focus. A kill ends the run; a wipe is everyone dead past the
//             grace, or the encounter over with no kill.
//   Resolving nobody is revived until the encounter lets go, the boss is home
//             and a gossip start's NPC is back, or the boss gets fresh targets.
namespace DcTestRepull
{
    inline constexpr std::uint32_t kDefaultPullCap = 3;
    inline constexpr std::uint32_t kMaxPullCap = 50;

    // bots rebuff themselves after a rez, this is their window
    inline constexpr std::uint32_t kSettleMs = 30 * 1000;
    // lets a kill's encounter credit land before a quiet encounter counts as a wipe
    inline constexpr std::uint32_t kEncounterOverMs = 5 * 1000;
    inline constexpr std::uint32_t kReviveRetryMs = 10 * 1000;

    inline constexpr char kOutcomeKill[] = "kill";
    inline constexpr char kOutcomeWipe[] = "wipe";

    // 5-mans, full clears and scenarios whose success is an event's state (chess)
    // still end on their first wipe. successIsKill: DcTestDungeonRegistry::SuccessIsKill.
    inline bool Applies(bool isScenario, bool isRaidMap, bool successIsKill)
    {
        return isScenario && isRaidMap && successIsKill;
    }

    // A kill predicate row goes by the predicate only: its encounter's credit bit can land
    // mid-fight (Icehowl dying before the worms on heroic Northrend Beasts).
    inline bool KillCredited(bool killPredicate, bool predicateHeld, std::uint32_t freshCreditBits)
    {
        return killPredicate ? predicateHeld : freshCreditBits != 0;
    }

    // `pulls=N`: 1..kMaxPullCap, digits only
    std::optional<std::uint32_t> ParsePullCap(std::string_view text);

    struct Focus
    {
        bool present = false;    // one is on the map, alive or dead
        bool alive = false;      // one of them is alive
        bool inCombat = false;   // a living one is in combat
        bool returning = false;  // a living one is evading or walking home
    };

    // a gossip start may open with no focus creature, the gossip brings it in
    bool FocusReady(Focus const& f, bool gossipStart);

    struct Sample
    {
        bool encounterInProgress = false;
        Focus focus;
        bool killSeen = false;   // encounter credit landed or the kill predicate held, this pull
        bool anyAlive = true;    // a member in the run's instance is alive
        bool anyDead = false;    // a member is dead or a ghost
        // every member alive, in world, in the run's instance, not mid-teleport
        bool allReady = false;
        bool gossipReady = true; // gossip NPC up with its gossip flag; always true for aggro
    };

    enum class Phase : std::uint8_t
    {
        Prepare,
        Pulling,
        Resolving
    };

    char const* PhaseName(Phase p);

    enum class Action : std::uint8_t
    {
        None,
        Revive,    // everyone up at the drop point, out of combat
        Refresh,   // maintenance, cooldowns, Sated/Exhaustion, health and mana, pets
        Start,     // run the start step; call PullStarted once it really ran
        Engaged,   // the boss engaged before the start step: that is the pull
        Wipe,      // the pull ended without a kill and another one follows
        CapSpent   // the pull ended without a kill and it was the last allowed
    };

    struct Tracker
    {
        Phase phase = Phase::Prepare;
        std::uint32_t pulls = 0;  // pulls started, the current one included
        std::uint32_t phaseMs = 0;
        // the first pull starts no earlier into its Prepare (the row's firstPullAfterS)
        std::uint32_t firstStartMs = 0;

        // Prepare
        bool revived = false;
        std::uint32_t revivedAtMs = 0;
        bool refreshed = false;
        std::uint32_t refreshedAtMs = 0;

        // Pulling
        bool engaged = false;     // the boss has fought this pull
        std::uint32_t allDeadMs = 0;
        std::uint32_t overMs = 0;

        Action Step(Sample const& s, std::uint32_t dtMs, std::uint32_t cap, bool gossipStart,
                    std::uint32_t wipeGraceMs);

        void PullStarted();

        bool HoldsDc() const { return phase != Phase::Pulling; }

    private:
        void Enter(Phase p);
    };
}

#endif  // _PLAYERBOT_DCTESTREPULL_H
