/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCTESTREPULL_H
#define _PLAYERBOT_DCTESTREPULL_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Pure kernel for re-pulling one raid boss in the same instance until the kill
// or `pulls=N`. DcTestRunJob feeds it a Sample per monitor step and carries out
// the Action it returns.
//
//   Prepare   DC held at the drop point: revive, refresh member by member,
//             settle once the last one is done, then start once the boss is
//             home, every member seated when the start asks for that, and the
//             paladins done with their blessings or kBlessWaitMs gone. A boss
//             that engages first is the pull.
//   Pulling   DC runs the fight, or stays held when the start summons the
//             focus. A kill ends the run; a wipe is everyone dead past the
//             grace, or the encounter over with no kill. A row whose gossip
//             intro leaves the focus waiting for a player's pull has it set on
//             the tank once it turns attackable, once per pull.
//   Resolving nobody is revived until the encounter lets go, the boss is home
//             and a gossip start's NPC is back, or the boss gets fresh targets.
namespace DcTestRepull
{
    inline constexpr std::uint32_t kDefaultPullCap = 3;
    inline constexpr std::uint32_t kMaxPullCap = 50;

    // bots rebuff themselves after a rez, this is their window, counted from the
    // last member's refresh
    inline constexpr std::uint32_t kSettleMs = 30 * 1000;
    // lets a kill's encounter credit land before a quiet encounter counts as a wipe
    inline constexpr std::uint32_t kEncounterOverMs = 5 * 1000;
    inline constexpr std::uint32_t kReviveRetryMs = 10 * 1000;
    // a settled Prepare that still can't start logs why at most this often
    inline constexpr std::uint32_t kStartHeldLogMs = 30 * 1000;
    inline constexpr std::uint32_t kEnterAidRetryMs = 15 * 1000;
    inline constexpr std::uint32_t kStartRetryMs = 10 * 1000;
    inline constexpr std::uint32_t kPackRespawnRetryMs = 10 * 1000;
    // how long missing blessings hold a start, counted from the first step of the
    // preparation that found the raid, its refresh, the settle and the focus ready
    inline constexpr std::uint32_t kBlessWaitMs = 60 * 1000;
    inline constexpr std::uint32_t kTransportBoardRetryMs = 15 * 1000;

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
        // Every living one can be attacked (visible, no non-attackable, immune-to-players or
        // not-selectable flag). The start reads it only when requireAttackable, the engage after a gossip start
        // always: a summoned boss plays an intro that engaging it breaks.
        bool attackable = true;
        bool requireAttackable = false;
        bool packWhole = true;
    };

    // a gossip start may open with no focus creature, the gossip brings it in
    bool FocusReady(Focus const& f, bool gossipStart);

    // the engage after a gossip start: up, attackable, not walking home, and nobody fights it yet
    bool EngageReady(Focus const& f);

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
        bool refreshPending = false;  // members the last Refresh queued are still waiting
        // the row's once-per-run steps (its object use) have not all run yet, so no pull starts
        bool preStepPending = false;
        // every member sits in a vehicle; always true unless the start waits for it
        bool seatedReady = true;
        // BlessingLacks came back empty; always true until AsksBlessings
        bool blessed = true;
        bool transportReady = true;
        bool allAboard = true;
        bool itemEquipped = true;
    };

    bool BossFighting(Sample const& s);

    // the start conditions a settled Prepare still waits on
    struct StartHold
    {
        bool members = false;  // !allReady
        bool focus = false;    // !FocusReady
        bool gossip = false;   // !gossipReady
        bool preStep = false;  // preStepPending
        bool seated = false;   // !seatedReady
        bool retry = false;
        bool blessings = false;  // !blessed, with kBlessWaitMs not gone yet
        bool transport = false;
        bool aboard = false;
        bool item = false;

        bool Any() const
        {
            return members || focus || gossip || preStep || seated || retry || blessings || transport || aboard || item;
        }
        bool OnlyBlessings() const
        {
            return blessings &&
                   !(members || focus || gossip || preStep || seated || retry || transport || aboard || item);
        }
    };

    // "focus, blessings (3 missing, 12s of 60s)"; empty when nothing holds
    std::string DescribeHold(StartHold const& hold, std::size_t lacks, std::uint32_t blessWaitMs);

    struct PlannedBlessing
    {
        std::string blessing;
        std::string member;
        bool given = false;  // on the member, or nothing this paladin could add to what is
    };

    // what a paladin bot's own plan says at one sample
    struct PaladinPlan
    {
        std::string paladin;
        std::vector<PlannedBlessing> planned;  // everything it owes the raid's members
        std::string castBlessing;              // its next cast, "" with none due
        std::string castTarget;                // a member or a pet
    };

    struct BlessingLack
    {
        std::string blessing;
        std::string paladin;
        std::string target;
    };

    // Every planned blessing not given, and every cast still due that is not one of those (a pet's).
    // The raid is blessed when there is none, so one with no paladin always is.
    std::vector<BlessingLack> BlessingLacks(std::vector<PaladinPlan> const& plans);

    // "blessing of kings from A: B, C; blessing of might from D: E"
    std::string DescribeLacks(std::vector<BlessingLack> const& lacks);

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
        Revive,    // everyone up at the drop point, out of combat; drops a refresh underway
        // queue every member for maintenance, cooldowns, Sated/Exhaustion, health
        // and mana, pets; report refreshPending until the queue is empty
        Refresh,
        Start,     // run the start step; call PullStarted once it really ran
        Engaged,   // the boss engaged before the start step: that is the pull; drops a refresh underway
        // engageAfterGossip: set the focus on the tank; call FocusEngaged once it really ran
        Engage,
        Wipe,      // the pull ended without a kill and another one follows
        CapSpent   // the pull ended without a kill and it was the last allowed
    };

    enum class EnterAid : std::uint8_t
    {
        None,
        Replay,
        Nudge
    };

    struct Tracker
    {
        Phase phase = Phase::Prepare;
        std::uint32_t pulls = 0;  // pulls started, the current one included
        std::uint32_t phaseMs = 0;
        // the first pull starts no earlier into its Prepare (the row's firstPullAfterS)
        std::uint32_t firstStartMs = 0;
        // the row's StartStep::engageAfterGossip
        bool engageAfterGossip = false;
        bool focusOnEnter = false;
        std::uint32_t itemWaitMs = 0;

        // Prepare
        bool revived = false;
        std::uint32_t revivedAtMs = 0;
        bool refreshed = false;   // Refresh handed out
        bool refreshing = false;  // and not yet seen finished
        // the first step that saw it finished, so the settle never starts before the last member
        std::uint32_t refreshedAtMs = 0;
        std::uint32_t startRetryAtMs = 0;

        // Pulling
        bool engaged = false;     // the boss has fought this pull
        // the focus was set on the tank or seen fighting this pull, so no engage follows
        bool focusEngaged = false;
        std::uint32_t allDeadMs = 0;
        std::uint32_t overMs = 0;

        bool enterAided = false;
        std::uint32_t enterAidedAtMs = 0;

        bool packRespawned = false;
        std::uint32_t packRespawnedAtMs = 0;

        bool boardSent = false;

        bool transportBoardSent = false;
        std::uint32_t transportBoardSentAtMs = 0;
        bool aboardSeen = false;
        std::uint32_t aboardFromMs = 0;

        // the first step of this preparation with everything but the blessings ready
        bool blessWaiting = false;
        std::uint32_t blessWaitFromMs = 0;

        Action Step(Sample const& s, std::uint32_t dtMs, std::uint32_t cap, bool gossipStart,
                    std::uint32_t wipeGraceMs);

        void PullStarted(bool fighting = false);
        void StartRefused();
        std::uint32_t StartRetryInMs() const;
        void FocusEngaged() { focusEngaged = true; }

        bool BoardDue(Sample const& s) const;
        void MarkBoardSent() { boardSent = true; }

        bool TransportBoardDue(Sample const& s) const;
        void MarkTransportBoardSent();
        std::uint32_t AboardForMs() const { return aboardSeen ? phaseMs - aboardFromMs : 0; }
        bool ItemHolds(Sample const& s) const { return !s.itemEquipped && AboardForMs() < itemWaitMs; }

        // the steps whose sample has to say whether the raid is blessed
        bool AsksBlessings(Sample const& s) const;
        std::uint32_t BlessWaitMs() const { return blessWaiting ? phaseMs - blessWaitFromMs : 0; }
        bool BlessingsHold(Sample const& s) const { return !s.blessed && BlessWaitMs() < kBlessWaitMs; }

        EnterAid EnterAidDue(Sample const& s) const;
        void EnterAidGiven();

        bool PackRespawnDue(Sample const& s) const;
        void MarkPackRespawned();

        bool HoldsDc() const { return phase != Phase::Pulling; }

        // Prepare with the refresh, its settle and any first-pull wait done
        bool Settled() const;
        std::uint32_t SettledForMs() const;
        // nothing unless Settled
        StartHold Holds(Sample const& s, bool gossipStart) const;

    private:
        void Enter(Phase p);
    };

    // a point on the run's map, facing included
    struct Spot
    {
        float x = 0.f, y = 0.f, z = 0.f, o = 0.f;
    };

    // `count` spots spread evenly from `from` to `to`, both ends included and facing as `from`;
    // a single one stands midway
    std::vector<Spot> LineSlots(Spot const& from, Spot const& to, std::size_t count);

    // the slot each of `at` takes on the line: ranked by how far along from->to it stands, so the
    // line keeps the order they already had; a tie keeps their order in `at`
    std::vector<std::size_t> LineRanks(Spot const& from, Spot const& to, std::vector<Spot> const& at);

    struct VehicleSeen
    {
        std::uint32_t entry = 0;
        float distance = 0.f;
        bool spellClick = false;
        bool inUse = false;
        std::uint32_t freeSeats = 0;
        bool inSight = false;
    };

    std::string DescribeVehiclesSeen(std::vector<VehicleSeen> const& seen);

    std::string CountEntries(std::vector<std::uint32_t> const& entries);

    // lets a due report through, then nothing for periodMs, due or not
    struct ReportGate
    {
        std::uint32_t sinceMs = 0;
        bool passed = false;

        bool Pass(bool due, std::uint32_t dtMs, std::uint32_t periodMs);
    };

    // A member's maintenance runs on the world thread, and every other raid on the
    // realm waits for it. After a member that took c ms, the next one of any run
    // waits RefreshGapMs(c, share), so refreshing holds at most share percent of
    // the world thread (DungeonClear.TestRun.RefreshShare). At 100 the only limit
    // left is one member per world tick (DcProvisionBudget).
    inline constexpr std::uint32_t kMaxRefreshSharePct = 100;

    // c * (100 - share) / share, share clamped to 1..100: 25 waits 3c, 50 waits c, 100 none
    std::uint64_t RefreshGapMs(std::uint32_t costMs, std::uint32_t sharePct);

    struct RefreshPacer
    {
        std::uint64_t readyAtMs = 0;

        bool Ready(std::uint64_t nowMs) const { return nowMs >= readyAtMs; }

        void Spent(std::uint64_t endMs, std::uint32_t costMs, std::uint32_t sharePct)
        {
            readyAtMs = endMs + RefreshGapMs(costMs, sharePct);
        }
    };

    // what one refresh cost, for its log line
    struct RefreshTally
    {
        std::uint32_t queued = 0;
        std::uint32_t refreshed = 0;
        std::uint32_t skipped = 0;  // gone when their turn came
        std::uint64_t totalMs = 0;
        std::uint32_t slowestMs = 0;
        std::string slowest;

        void Add(std::string const& member, std::uint32_t costMs);
    };
}

#endif  // _PLAYERBOT_DCTESTREPULL_H
