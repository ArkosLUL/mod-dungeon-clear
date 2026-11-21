/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include "TestRun/DcTestRepull.h"

using DcTestRepull::Action;
using DcTestRepull::Focus;
using DcTestRepull::FocusReady;
using DcTestRepull::kEncounterOverMs;
using DcTestRepull::kReviveRetryMs;
using DcTestRepull::kSettleMs;
using DcTestRepull::ParsePullCap;
using DcTestRepull::Phase;
using DcTestRepull::RefreshPacer;
using DcTestRepull::RefreshTally;
using DcTestRepull::Sample;
using DcTestRepull::Tracker;

namespace
{
    constexpr std::uint32_t kStep = 1000;
    constexpr std::uint32_t kWipeGrace = 15000;
    constexpr std::uint32_t kCap = 3;

    Focus BossHome()
    {
        Focus f;
        f.present = true;
        f.alive = true;
        return f;
    }

    // The raid standing at the drop point, everyone up, the boss home.
    Sample Ready()
    {
        Sample s;
        s.focus = BossHome();
        s.allReady = true;
        return s;
    }

    Sample Fighting()
    {
        Sample s = Ready();
        s.encounterInProgress = true;
        s.focus.inCombat = true;
        return s;
    }

    // Members of the raid still waiting for their turn in the refresh.
    Sample Refreshing()
    {
        Sample s = Ready();
        s.refreshPending = true;
        return s;
    }

    Action StepAggro(Tracker& t, Sample const& s, std::uint32_t cap = kCap)
    {
        return t.Step(s, kStep, cap, /*gossipStart*/ false, kWipeGrace);
    }

    // Drive a fresh tracker from Prepare to the first pull. The refresh is done
    // by the step after Refresh, which starts the settle.
    void StartFirstPull(Tracker& t)
    {
        ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
        for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
            ASSERT_EQ(StepAggro(t, Ready()), Action::None);
        ASSERT_EQ(StepAggro(t, Ready()), Action::Start);
        t.PullStarted();
    }

    // Steps `s` until the tracker answers something other than None.
    Action StepUntil(Tracker& t, Sample const& s, std::uint32_t limitMs, std::uint32_t cap = kCap)
    {
        for (std::uint32_t ms = 0; ms < limitMs; ms += kStep)
            if (Action const a = StepAggro(t, s, cap); a != Action::None)
                return a;
        return Action::None;
    }
}

// ---- which runs re-pull -------------------------------------------------------------

TEST(DcTestRepullTest, OnlyRaidScenariosWhoseSuccessIsTheKillRepull)
{
    // successIsKill: no predicate, or a boss state reaching DONE (Northrend Beasts)
    EXPECT_TRUE(DcTestRepull::Applies(/*scenario*/ true, /*raid*/ true, /*successIsKill*/ true));
    EXPECT_FALSE(DcTestRepull::Applies(true, true, false));  // chess
    EXPECT_FALSE(DcTestRepull::Applies(true, false, true));  // a 5-man scenario
    EXPECT_FALSE(DcTestRepull::Applies(false, true, true));  // a full raid clear
    EXPECT_FALSE(DcTestRepull::Applies(false, false, false));
}

TEST(DcTestRepullTest, AKillPredicateEndsThePullWithoutAWipe)
{
    // A summoned focus leaves no boss creature home after the kill, and the
    // encounter is over: only killSeen keeps that from reading as a wipe.
    auto const step = [](Tracker& t, Sample const& s)
    { return t.Step(s, kStep, kCap, /*gossipStart*/ true, kWipeGrace); };

    Tracker t;
    t.PullStarted();
    Sample fight = Ready();
    fight.focus = Focus{};
    fight.encounterInProgress = true;
    ASSERT_EQ(step(t, fight), Action::None);

    Sample done = Ready();
    done.focus = Focus{};
    done.killSeen = true;
    for (std::uint32_t ms = 0; ms < kEncounterOverMs * 10; ms += kStep)
        ASSERT_EQ(step(t, done), Action::None) << ms;
    EXPECT_EQ(t.phase, Phase::Pulling);
}

TEST(DcTestRepullTest, AKillPredicateRowIgnoresTheCreditBit)
{
    using DcTestRepull::KillCredited;
    EXPECT_TRUE(KillCredited(/*killPredicate*/ false, /*held*/ false, /*fresh bits*/ 1u));
    EXPECT_FALSE(KillCredited(false, false, 0u));
    // heroic Beasts: Icehowl's credit with the worms still up
    EXPECT_FALSE(KillCredited(true, false, 1u));
    EXPECT_TRUE(KillCredited(true, true, 0u));
}

TEST(DcTestRepullTest, PullCapParses)
{
    EXPECT_EQ(ParsePullCap("3"), 3u);
    EXPECT_EQ(ParsePullCap("1"), 1u);
    EXPECT_EQ(ParsePullCap("50"), 50u);
    EXPECT_FALSE(ParsePullCap("0"));
    EXPECT_FALSE(ParsePullCap("51"));
    EXPECT_FALSE(ParsePullCap(""));
    EXPECT_FALSE(ParsePullCap("-1"));
    EXPECT_FALSE(ParsePullCap("3x"));
    EXPECT_FALSE(ParsePullCap("99999999999"));
}

// ---- when a pull may start ------------------------------------------------------------

TEST(DcTestRepullTest, FocusReadyNeedsTheBossUpHomeAndOutOfCombat)
{
    EXPECT_TRUE(FocusReady(BossHome(), false));

    Focus f = BossHome();
    f.inCombat = true;
    EXPECT_FALSE(FocusReady(f, false));
    f = BossHome();
    f.returning = true;
    EXPECT_FALSE(FocusReady(f, false));
    f = BossHome();
    f.alive = false;
    EXPECT_FALSE(FocusReady(f, false));

    // Not there at all: an aggro start has nothing to pull, a gossip start
    // brings the boss in itself.
    EXPECT_FALSE(FocusReady(Focus{}, false));
    EXPECT_TRUE(FocusReady(Focus{}, true));
}

TEST(DcTestRepullTest, FirstPullWaitsForTheRaidThenRefreshesAndSettles)
{
    Tracker t;
    EXPECT_TRUE(t.HoldsDc());

    Sample arriving = Ready();
    arriving.allReady = false;
    EXPECT_EQ(StepAggro(t, arriving), Action::None);

    EXPECT_EQ(StepAggro(t, Ready()), Action::Refresh);
    // Bots get kSettleMs to buff from the first step that finds the refresh
    // done, boss ready or not.
    for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
        EXPECT_EQ(StepAggro(t, Ready()), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);

    // Start repeats until the glue confirms the step really ran.
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
    EXPECT_EQ(t.pulls, 0u);
    t.PullStarted();
    EXPECT_EQ(t.pulls, 1u);
    EXPECT_EQ(t.phase, Phase::Pulling);
    EXPECT_FALSE(t.HoldsDc());
}

TEST(DcTestRepullTest, ARowsFirstPullWaitHoldsOnlyTheFirstPull)
{
    // Twin Val'kyr: the Barrett summon a preDone kill schedules lands ~50s in
    Tracker t;
    t.firstStartMs = 60000;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    for (std::uint32_t ms = 2 * kStep; ms < t.firstStartMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Ready()), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
    t.PullStarted();

    // after a wipe the next pull is back on the plain settle
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);
    Sample dead = Fighting();
    dead.anyAlive = false;
    dead.anyDead = true;
    ASSERT_EQ(StepUntil(t, dead, kWipeGrace * 2), Action::Wipe);
    Sample quiet = dead;
    quiet.encounterInProgress = false;
    quiet.focus.inCombat = false;
    ASSERT_EQ(StepAggro(t, quiet), Action::Revive);
    StartFirstPull(t);
    EXPECT_EQ(t.pulls, 2u);

    // a wait shorter than the settle changes nothing
    Tracker shorter;
    shorter.firstStartMs = kSettleMs / 2;
    StartFirstPull(shorter);
    EXPECT_EQ(shorter.pulls, 1u);
}

TEST(DcTestRepullTest, StartWaitsForTheBossToFinishWalkingHome)
{
    Tracker t;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    Sample s = Ready();
    s.focus.returning = true;
    EXPECT_EQ(StepUntil(t, s, kSettleMs * 3), Action::None);
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
}

TEST(DcTestRepullTest, GossipStartWaitsForTheNpcAndNeedsNoBoss)
{
    Tracker t;
    Sample s = Ready();
    s.focus = Focus{};
    s.gossipReady = false;
    ASSERT_EQ(t.Step(s, kStep, kCap, /*gossipStart*/ true, kWipeGrace), Action::Refresh);
    for (std::uint32_t ms = 0; ms < kSettleMs * 2; ms += kStep)
        ASSERT_EQ(t.Step(s, kStep, kCap, true, kWipeGrace), Action::None);
    s.gossipReady = true;
    EXPECT_EQ(t.Step(s, kStep, kCap, true, kWipeGrace), Action::Start);
}

TEST(DcTestRepullTest, ABossThatEngagesFirstIsThePull)
{
    Tracker t;
    EXPECT_EQ(StepAggro(t, Fighting()), Action::Engaged);
    EXPECT_EQ(t.phase, Phase::Pulling);
    EXPECT_EQ(t.pulls, 1u);
}

TEST(DcTestRepullTest, DeadMembersInPrepareAreRevivedAtMostEveryRetryWindow)
{
    Tracker t;
    Sample s = Ready();
    s.anyDead = true;
    s.allReady = false;
    EXPECT_EQ(StepAggro(t, s), Action::Revive);
    for (std::uint32_t ms = kStep; ms < kReviveRetryMs; ms += kStep)
        EXPECT_EQ(StepAggro(t, s), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, s), Action::Revive);

    // Once everyone stands, the raid is refreshed again before any start.
    EXPECT_EQ(StepAggro(t, Ready()), Action::Refresh);
}

// ---- the refresh, a member at a time ----------------------------------------------------

TEST(DcTestRepullTest, AStartWaitsForTheWholeRefreshAndAFullSettleAfterIt)
{
    Tracker t;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    // a refresh still going after a settle's worth of time holds the start by itself
    for (std::uint32_t ms = 0; ms < 2 * kSettleMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Refreshing()), Action::None) << ms;

    // the last member is done: the settle counts from here, not from the Refresh
    for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Ready()), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
}

TEST(DcTestRepullTest, AMemberDyingMidRefreshGetsTheRaidRevivedAndRefreshedAgain)
{
    Tracker t;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    ASSERT_EQ(StepAggro(t, Refreshing()), Action::None);

    Sample died = Refreshing();
    died.anyDead = true;
    died.allReady = false;
    EXPECT_EQ(StepAggro(t, died), Action::Revive);

    // the glue drops the queue with the revive, so nothing is left pending
    EXPECT_EQ(StepAggro(t, Ready()), Action::Refresh);
    for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Ready()), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
}

TEST(DcTestRepullTest, ABossThatEngagesMidRefreshIsThePull)
{
    Tracker t;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    Sample s = Fighting();
    s.refreshPending = true;
    EXPECT_EQ(StepAggro(t, s), Action::Engaged);
    EXPECT_EQ(t.phase, Phase::Pulling);
    EXPECT_EQ(t.pulls, 1u);
}

TEST(DcTestRepullTest, ThePacerKeepsTheRefreshToAQuarterOfTheWorldThread)
{
    RefreshPacer p;
    EXPECT_TRUE(p.Ready(0));

    // a 250 ms member ending at 10.25 s: the next one waits 750 ms
    p.Spent(10250, 250);
    EXPECT_FALSE(p.Ready(10250));
    EXPECT_FALSE(p.Ready(10999));
    EXPECT_TRUE(p.Ready(11000));

    // a slower member buys a longer gap, the share stays the same
    p.Spent(12000, 1000);
    EXPECT_FALSE(p.Ready(14999));
    EXPECT_TRUE(p.Ready(15000));
}

TEST(DcTestRepullTest, TheRefreshTallyNamesTheSlowestMember)
{
    RefreshTally t;
    t.Add("Tank", 180);
    t.Add("Hunter", 410);
    t.Add("Priest", 410);
    t.Add("Mage", 0);
    EXPECT_EQ(t.refreshed, 4u);
    EXPECT_EQ(t.totalMs, 1000u);
    EXPECT_EQ(t.slowest, "Hunter");  // the first of a tie
    EXPECT_EQ(t.slowestMs, 410u);

    RefreshTally instant;
    instant.Add("Rogue", 0);
    EXPECT_EQ(instant.slowest, "Rogue");
}

// ---- how a pull ends ------------------------------------------------------------------

TEST(DcTestRepullTest, EveryoneDeadPastTheGraceIsAWipe)
{
    Tracker t;
    StartFirstPull(t);
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);

    Sample s = Fighting();
    s.anyAlive = false;
    s.anyDead = true;
    for (std::uint32_t ms = kStep; ms < kWipeGrace; ms += kStep)
        ASSERT_EQ(StepAggro(t, s), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, s), Action::Wipe);
    EXPECT_EQ(t.phase, Phase::Resolving);
    EXPECT_TRUE(t.HoldsDc());
}

TEST(DcTestRepullTest, ABattleRezInsideTheGraceKeepsThePullGoing)
{
    Tracker t;
    StartFirstPull(t);
    Sample dead = Fighting();
    dead.anyAlive = false;
    for (std::uint32_t ms = kStep; ms < kWipeGrace; ms += kStep)
        ASSERT_EQ(StepAggro(t, dead), Action::None);
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);
    EXPECT_EQ(StepUntil(t, dead, kWipeGrace - kStep), Action::None);
}

TEST(DcTestRepullTest, AnEncounterThatEndsWithoutAKillIsAWipe)
{
    Tracker t;
    StartFirstPull(t);
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);

    // The boss let go and walks home; survivors may still stand.
    Sample over = Ready();
    over.focus.returning = true;
    for (std::uint32_t ms = kStep; ms < kEncounterOverMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, over), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, over), Action::Wipe);
}

TEST(DcTestRepullTest, TheWalkInIsNotAnEncounterThatEnded)
{
    Tracker t;
    StartFirstPull(t);
    // DC is still walking up: nothing has fought, so a quiet encounter is no wipe.
    EXPECT_EQ(StepUntil(t, Ready(), kEncounterOverMs * 10), Action::None);
}

TEST(DcTestRepullTest, AKillIsNeverAWipe)
{
    Tracker t;
    StartFirstPull(t);
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);

    Sample killed = Ready();
    killed.focus.alive = false;
    killed.killSeen = true;
    killed.anyAlive = false;  // the raid died with the boss
    EXPECT_EQ(StepUntil(t, killed, kWipeGrace * 4), Action::None);
}

TEST(DcTestRepullTest, ABossCorpseWithLateCreditIsNotReadAsAWipe)
{
    Tracker t;
    StartFirstPull(t);
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);

    Sample corpse = Ready();
    corpse.focus.alive = false;
    EXPECT_EQ(StepUntil(t, corpse, kEncounterOverMs * 10), Action::None);
}

TEST(DcTestRepullTest, TheLastAllowedPullEndsTheRun)
{
    Tracker t;
    StartFirstPull(t);
    ASSERT_EQ(StepAggro(t, Fighting(), 1), Action::None);
    Sample dead = Fighting();
    dead.anyAlive = false;
    EXPECT_EQ(StepUntil(t, dead, kWipeGrace * 2, 1), Action::CapSpent);
}

// ---- the reset between pulls -----------------------------------------------------------

TEST(DcTestRepullTest, RevivesOnlyOnceTheEncounterHasLetGo)
{
    Tracker t;
    StartFirstPull(t);
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);
    Sample dead = Fighting();
    dead.anyAlive = false;
    dead.anyDead = true;
    ASSERT_EQ(StepUntil(t, dead, kWipeGrace * 2), Action::Wipe);

    // Still fighting nobody, then evading home: no revive yet.
    EXPECT_EQ(StepUntil(t, dead, kWipeGrace), Action::None);
    Sample evading = dead;
    evading.encounterInProgress = false;
    evading.focus.inCombat = false;
    evading.focus.returning = true;
    EXPECT_EQ(StepUntil(t, evading, kWipeGrace), Action::None);

    Sample home = evading;
    home.focus.returning = false;
    EXPECT_EQ(StepAggro(t, home), Action::Revive);
    EXPECT_EQ(t.phase, Phase::Prepare);
    EXPECT_TRUE(t.HoldsDc());
}

TEST(DcTestRepullTest, AGossipStartRevivesOnlyOnceItsNpcIsBack)
{
    auto const step = [](Tracker& t, Sample const& s)
    { return t.Step(s, kStep, kCap, /*gossipStart*/ true, kWipeGrace); };

    Tracker t;
    t.PullStarted();
    Sample fight = Fighting();
    fight.gossipReady = false;
    ASSERT_EQ(step(t, fight), Action::None);

    // The encounter reset and despawned its creatures; the NPC is not back yet.
    Sample cleaned;
    cleaned.anyAlive = false;
    cleaned.anyDead = true;
    cleaned.gossipReady = false;
    Action a = Action::None;
    for (std::uint32_t ms = 0; ms < kWipeGrace * 2 && a == Action::None; ms += kStep)
        a = step(t, cleaned);
    ASSERT_EQ(a, Action::Wipe);
    for (std::uint32_t ms = 0; ms < kWipeGrace; ms += kStep)
        ASSERT_EQ(step(t, cleaned), Action::None) << ms;

    cleaned.gossipReady = true;
    EXPECT_EQ(step(t, cleaned), Action::Revive);
}

TEST(DcTestRepullTest, ASecondPullFollowsTheResetAndCountsOn)
{
    Tracker t;
    StartFirstPull(t);
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);
    Sample dead = Fighting();
    dead.anyAlive = false;
    dead.anyDead = true;
    ASSERT_EQ(StepUntil(t, dead, kWipeGrace * 2), Action::Wipe);

    Sample quiet = dead;
    quiet.encounterInProgress = false;
    quiet.focus.inCombat = false;
    ASSERT_EQ(StepAggro(t, quiet), Action::Revive);

    // Teleports land, then the same preparation as the first pull.
    Sample landing = Ready();
    landing.allReady = false;
    EXPECT_EQ(StepAggro(t, landing), Action::None);
    StartFirstPull(t);
    EXPECT_EQ(t.pulls, 2u);
    EXPECT_EQ(t.phase, Phase::Pulling);
}
