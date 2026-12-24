/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include <optional>
#include <string>
#include <vector>

#include "TestRun/DcMapUpdateWatch.h"
#include "TestRun/DcTestObjectUse.h"
#include "TestRun/DcTestRepull.h"

using DcTestRepull::Action;
using DcTestRepull::BlessingLack;
using DcTestRepull::BlessingLacks;
using DcTestRepull::DescribeHold;
using DcTestRepull::DescribeLacks;
using DcTestRepull::EngageReady;
using DcTestRepull::Focus;
using DcTestRepull::FocusReady;
using DcTestRepull::kBlessWaitMs;
using DcTestRepull::kEncounterOverMs;
using DcTestRepull::kPackRespawnRetryMs;
using DcTestRepull::kReviveRetryMs;
using DcTestRepull::kSettleMs;
using DcTestRepull::kStartHeldLogMs;
using DcTestRepull::kStartRetryMs;
using DcTestRepull::kTransportBoardRetryMs;
using DcTestRepull::PaladinPlan;
using DcTestRepull::ParsePullCap;
using DcTestRepull::Phase;
using DcTestRepull::RefreshPacer;
using DcTestRepull::RefreshTally;
using DcTestRepull::ReportGate;
using DcTestRepull::Sample;
using DcTestRepull::StartHold;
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

    // Drive a fresh tracker from Prepare to its first Start. The refresh is done
    // by the step after Refresh, which starts the settle.
    void ReachStart(Tracker& t)
    {
        ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
        for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
            ASSERT_EQ(StepAggro(t, Ready()), Action::None);
        ASSERT_EQ(StepAggro(t, Ready()), Action::Start);
    }

    void StartFirstPull(Tracker& t)
    {
        ReachStart(t);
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

// ---- saying why a settled start waits -------------------------------------------------

TEST(DcTestRepullTest, ASettledGossipStartSaysWhatHoldsIt)
{
    // Lord Jaraxxus: the raid is up and settled, but the stage's Barrett never came
    auto const step = [](Tracker& t, Sample const& s)
    { return t.Step(s, kStep, kCap, /*gossipStart*/ true, kWipeGrace); };

    Tracker t;
    Sample s = Ready();
    s.focus = Focus{};
    s.gossipReady = false;
    ASSERT_EQ(step(t, s), Action::Refresh);
    // the settle holds the start by itself, nothing to report
    for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
    {
        ASSERT_EQ(step(t, s), Action::None) << ms;
        ASSERT_FALSE(t.Holds(s, true).Any()) << ms;
    }

    ASSERT_EQ(step(t, s), Action::None);
    StartHold h = t.Holds(s, true);
    EXPECT_TRUE(h.gossip);
    EXPECT_FALSE(h.members);
    EXPECT_FALSE(h.focus);  // the gossip brings the boss
    EXPECT_EQ(t.SettledForMs(), 0u);
    ASSERT_EQ(step(t, s), Action::None);
    EXPECT_EQ(t.SettledForMs(), kStep);

    // a member off the map past the settle is named too
    Sample away = s;
    away.allReady = false;
    ASSERT_EQ(step(t, away), Action::None);
    h = t.Holds(away, true);
    EXPECT_TRUE(h.members);
    EXPECT_TRUE(h.gossip);

    Sample up = s;
    up.gossipReady = true;
    ASSERT_EQ(step(t, up), Action::Start);
    EXPECT_FALSE(t.Holds(up, true).Any());
    t.PullStarted();
    EXPECT_FALSE(t.Holds(s, true).Any());
}

TEST(DcTestRepullTest, AnAggroStartHeldByItsBossSaysSo)
{
    Tracker t;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    Sample s = Ready();
    s.focus.returning = true;
    ASSERT_EQ(StepUntil(t, s, kSettleMs * 2), Action::None);
    StartHold const h = t.Holds(s, false);
    EXPECT_TRUE(h.focus);
    EXPECT_FALSE(h.members);
    EXPECT_FALSE(h.gossip);

    // no boss on the map at all holds an aggro start just the same
    Sample gone = Ready();
    gone.focus = Focus{};
    EXPECT_TRUE(t.Holds(gone, false).focus);
}

TEST(DcTestRepullTest, AFirstPullWaitIsNoHold)
{
    auto const step = [](Tracker& t, Sample const& s)
    { return t.Step(s, kStep, kCap, /*gossipStart*/ true, kWipeGrace); };

    Tracker t;
    t.firstStartMs = 60000;
    Sample s = Ready();
    s.gossipReady = false;
    ASSERT_EQ(step(t, s), Action::Refresh);
    for (std::uint32_t ms = 2 * kStep; ms < t.firstStartMs; ms += kStep)
    {
        ASSERT_EQ(step(t, s), Action::None) << ms;
        ASSERT_FALSE(t.Holds(s, true).Any()) << ms;
    }

    // held from the end of the wait, not from the end of the settle inside it
    ASSERT_EQ(step(t, s), Action::None);
    EXPECT_TRUE(t.Holds(s, true).gossip);
    EXPECT_EQ(t.SettledForMs(), 0u);
}

TEST(DcTestRepullTest, AHeldStartIsReportedAtOnceThenAtMostOncePerPeriod)
{
    ReportGate g;
    EXPECT_FALSE(g.Pass(false, kStep, kStartHeldLogMs));
    EXPECT_TRUE(g.Pass(true, kStep, kStartHeldLogMs));
    for (std::uint32_t ms = kStep; ms < kStartHeldLogMs; ms += kStep)
        ASSERT_FALSE(g.Pass(true, kStep, kStartHeldLogMs)) << ms;
    EXPECT_TRUE(g.Pass(true, kStep, kStartHeldLogMs));

    // a hold that lifts and comes back inside the period stays quiet
    EXPECT_FALSE(g.Pass(false, kStep, kStartHeldLogMs));
    EXPECT_FALSE(g.Pass(true, kStep, kStartHeldLogMs));

    // and is reported as soon as the period is up, however long it was quiet
    for (std::uint32_t ms = 0; ms < 10 * kStartHeldLogMs; ms += kStep)
        g.Pass(false, kStep, kStartHeldLogMs);
    EXPECT_TRUE(g.Pass(true, kStep, kStartHeldLogMs));
}

TEST(DcTestRepullTest, ABossThatEngagesFirstIsThePull)
{
    Tracker t;
    EXPECT_EQ(StepAggro(t, Fighting()), Action::Engaged);
    EXPECT_EQ(t.phase, Phase::Pulling);
    EXPECT_EQ(t.pulls, 1u);
}

TEST(DcTestRepullTest, TheBossFightsWhenTheEncounterRunsOrALivingFocusIsInCombat)
{
    EXPECT_FALSE(DcTestRepull::BossFighting(Ready()));

    Sample s = Ready();
    s.encounterInProgress = true;
    EXPECT_TRUE(DcTestRepull::BossFighting(s));

    s = Ready();
    s.focus.inCombat = true;
    EXPECT_TRUE(DcTestRepull::BossFighting(s));
    s.focus.alive = false;
    EXPECT_FALSE(DcTestRepull::BossFighting(s));
}

TEST(DcTestRepullTest, AStartThatSetNothingGoingRunsAgainAfterTheRetryWait)
{
    Tracker t;
    ReachStart(t);
    t.StartRefused();
    EXPECT_EQ(t.phase, Phase::Prepare);
    EXPECT_EQ(t.pulls, 0u);
    EXPECT_EQ(t.StartRetryInMs(), kStartRetryMs);

    StartHold const h = t.Holds(Ready(), false);
    EXPECT_TRUE(h.retry);
    EXPECT_FALSE(h.members || h.focus || h.gossip || h.preStep || h.seated);

    for (std::uint32_t ms = kStep; ms < kStartRetryMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Ready()), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
    EXPECT_EQ(t.StartRetryInMs(), 0u);
    EXPECT_FALSE(t.Holds(Ready(), false).Any());

    t.PullStarted(true);
    EXPECT_EQ(t.pulls, 1u);
    EXPECT_FALSE(t.Holds(Ready(), false).retry);
}

TEST(DcTestRepullTest, ABossThatEngagesDuringTheRetryWaitIsThePull)
{
    Tracker t;
    ReachStart(t);
    t.StartRefused();
    ASSERT_EQ(StepAggro(t, Ready()), Action::None);
    EXPECT_EQ(StepAggro(t, Fighting()), Action::Engaged);
    EXPECT_EQ(t.pulls, 1u);
}

TEST(DcTestRepullTest, AStartSeenFightingEndsLikeALostFightWhenTheFightStopsUnseen)
{
    Tracker seen;
    ReachStart(seen);
    seen.PullStarted(true);
    EXPECT_EQ(StepUntil(seen, Ready(), kEncounterOverMs * 2, 1), Action::CapSpent);

    Tracker unseen;
    StartFirstPull(unseen);
    EXPECT_EQ(StepUntil(unseen, Ready(), kSettleMs * 4, 1), Action::None);
    EXPECT_EQ(unseen.phase, Phase::Pulling);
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

// ---- the blessings ------------------------------------------------------------------------

namespace
{
    Sample Unblessed()
    {
        Sample s = Ready();
        s.blessed = false;
        return s;
    }

    // Steps a fresh or revived tracker through its settle to the first step the blessings hold.
    void ReachBlessingHold(Tracker& t)
    {
        ASSERT_EQ(StepAggro(t, Unblessed()), Action::Refresh);
        for (std::uint32_t ms = 0; ms <= kSettleMs; ms += kStep)
            ASSERT_EQ(StepAggro(t, Unblessed()), Action::None) << ms;
        ASSERT_TRUE(t.Holds(Unblessed(), false).blessings);
        ASSERT_EQ(t.BlessWaitMs(), 0u);
    }

    PaladinPlan Plan(std::string const& paladin)
    {
        PaladinPlan p;
        p.paladin = paladin;
        return p;
    }
}

TEST(DcTestRepullTest, ASettledStartWaitsForTheBlessingsAndSaysSo)
{
    Tracker t;
    ReachBlessingHold(t);
    StartHold const h = t.Holds(Unblessed(), false);
    EXPECT_TRUE(h.Any());
    EXPECT_TRUE(h.OnlyBlessings());

    ASSERT_EQ(StepAggro(t, Unblessed()), Action::None);
    EXPECT_EQ(t.BlessWaitMs(), kStep);

    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
    EXPECT_FALSE(t.Holds(Ready(), false).Any());
}

TEST(DcTestRepullTest, ABlessedRaidStartsAsSoonAsTheSettleIsOver)
{
    // Sample's own default, the raid with no paladin
    EXPECT_TRUE(Sample{}.blessed);
    Tracker t;
    ReachStart(t);
    EXPECT_EQ(t.BlessWaitMs(), 0u);
}

TEST(DcTestRepullTest, TheBlessingWaitGivesUpAfterItsMinute)
{
    Tracker t;
    ReachBlessingHold(t);
    for (std::uint32_t ms = kStep; ms < kBlessWaitMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Unblessed()), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, Unblessed()), Action::Start);
    EXPECT_EQ(t.BlessWaitMs(), kBlessWaitMs);
    EXPECT_FALSE(t.Holds(Unblessed(), false).Any());

    // and stays given up while the start step is still trying
    EXPECT_EQ(StepAggro(t, Unblessed()), Action::Start);
}

TEST(DcTestRepullTest, TheBlessingWaitCountsFromTheFocusBeingReady)
{
    Tracker t;
    ASSERT_EQ(StepAggro(t, Unblessed()), Action::Refresh);
    Sample away = Unblessed();
    away.focus.returning = true;
    ASSERT_EQ(StepUntil(t, away, kSettleMs + 2 * kBlessWaitMs), Action::None);
    StartHold const h = t.Holds(away, false);
    EXPECT_TRUE(h.focus);
    EXPECT_TRUE(h.blessings);
    EXPECT_FALSE(h.OnlyBlessings());
    EXPECT_EQ(t.BlessWaitMs(), 0u);

    ASSERT_EQ(StepAggro(t, Unblessed()), Action::None);
    for (std::uint32_t ms = kStep; ms < kBlessWaitMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Unblessed()), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, Unblessed()), Action::Start);
}

TEST(DcTestRepullTest, TheBlessingWaitDoesNotStartOverWhenAMemberOrTheBossMoves)
{
    Sample moving = Ready();
    moving.allReady = false;
    Sample patrol = Unblessed();
    patrol.focus.returning = true;
    for (Sample const& s : {moving, patrol})
    {
        Tracker t;
        ReachBlessingHold(t);
        for (std::uint32_t ms = kStep; ms < kBlessWaitMs; ms += kStep)
            ASSERT_EQ(StepAggro(t, ms % (5 * kStep) ? Unblessed() : s), Action::None) << ms;
        EXPECT_EQ(StepAggro(t, Unblessed()), Action::Start);
    }
}

TEST(DcTestRepullTest, TheBlessingWaitRunsAlongsideTheOtherHolds)
{
    Tracker t;
    ReachBlessingHold(t);
    Sample onFoot = Unblessed();
    onFoot.seatedReady = false;
    for (std::uint32_t ms = kStep; ms <= kBlessWaitMs; ms += kStep)
    {
        ASSERT_EQ(StepAggro(t, onFoot), Action::None) << ms;
        ASSERT_FALSE(t.Holds(onFoot, false).OnlyBlessings()) << ms;
    }
    StartHold const h = t.Holds(onFoot, false);
    EXPECT_TRUE(h.seated);
    EXPECT_FALSE(h.blessings);
    EXPECT_EQ(StepAggro(t, Unblessed()), Action::Start);
}

TEST(DcTestRepullTest, ABossThatEngagesDuringTheBlessingWaitIsThePull)
{
    Tracker t;
    ReachBlessingHold(t);
    EXPECT_EQ(StepAggro(t, Fighting()), Action::Engaged);
    EXPECT_EQ(t.pulls, 1u);
    EXPECT_EQ(t.BlessWaitMs(), 0u);
    EXPECT_FALSE(t.Holds(Unblessed(), false).Any());
}

TEST(DcTestRepullTest, EveryPullAfterAWipeWaitsForTheBlessingsAgain)
{
    Tracker t;
    ReachBlessingHold(t);
    ASSERT_EQ(StepUntil(t, Unblessed(), 2 * kBlessWaitMs), Action::Start);
    t.PullStarted();
    ASSERT_EQ(StepAggro(t, Fighting()), Action::None);
    Sample dead = Fighting();
    dead.anyAlive = false;
    dead.anyDead = true;
    ASSERT_EQ(StepUntil(t, dead, kWipeGrace * 2), Action::Wipe);
    Sample quiet = dead;
    quiet.encounterInProgress = false;
    quiet.focus.inCombat = false;
    ASSERT_EQ(StepAggro(t, quiet), Action::Revive);

    ReachBlessingHold(t);
    for (std::uint32_t ms = kStep; ms < kBlessWaitMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Unblessed()), Action::None) << ms;
    EXPECT_EQ(StepAggro(t, Unblessed()), Action::Start);
}

TEST(DcTestRepullTest, AMemberDyingInTheBlessingWaitStartsThePreparationOver)
{
    Tracker t;
    ReachBlessingHold(t);
    ASSERT_EQ(StepUntil(t, Unblessed(), kBlessWaitMs / 2), Action::None);
    Sample dead = Unblessed();
    dead.anyDead = true;
    dead.allReady = false;
    ASSERT_EQ(StepAggro(t, dead), Action::Revive);
    EXPECT_EQ(t.BlessWaitMs(), 0u);
    ReachBlessingHold(t);
}

TEST(DcTestRepullTest, TheBlessingsAreAskedOnlyOnceTheRefreshIsDone)
{
    Tracker t;
    EXPECT_FALSE(t.AsksBlessings(Ready()));
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    EXPECT_FALSE(t.AsksBlessings(Refreshing()));
    EXPECT_TRUE(t.AsksBlessings(Ready()));
    Sample away = Ready();
    away.allReady = false;
    EXPECT_FALSE(t.AsksBlessings(away));
    t.PullStarted();
    EXPECT_FALSE(t.AsksBlessings(Ready()));
}

TEST(DcTestRepullTest, ARaidIsBlessedOnceEveryPlannedBlessingIsGivenAndNoCastIsDue)
{
    EXPECT_TRUE(BlessingLacks({}).empty());  // no paladin

    PaladinPlan kings = Plan("Aurel");
    kings.planned = {{"blessing of kings", "Bran", true}, {"blessing of kings", "Cora", false}};
    PaladinPlan might = Plan("Dorn");
    might.planned = {{"blessing of might", "Bran", true}};

    std::vector<BlessingLack> lacks = BlessingLacks({kings, might});
    ASSERT_EQ(lacks.size(), 1u);
    EXPECT_EQ(lacks[0].blessing, "blessing of kings");
    EXPECT_EQ(lacks[0].paladin, "Aurel");
    EXPECT_EQ(lacks[0].target, "Cora");

    // out of range, so no cast is due: Cora still lacks it
    kings.castBlessing.clear();
    EXPECT_EQ(BlessingLacks({kings}).size(), 1u);

    kings.planned[1].given = true;
    EXPECT_TRUE(BlessingLacks({kings, might}).empty());
}

TEST(DcTestRepullTest, ACastStillDueKeepsARaidUnblessed)
{
    PaladinPlan p = Plan("Aurel");
    p.planned = {{"blessing of kings", "Cora", false}};
    p.castBlessing = "blessing of kings";
    p.castTarget = "Cora";
    EXPECT_EQ(BlessingLacks({p}).size(), 1u);  // one blessing, not two

    // a pet is nobody's planned member, the cast alone shows it
    p.planned[0].given = true;
    p.castBlessing = "blessing of might";
    p.castTarget = "Fang";
    std::vector<BlessingLack> const lacks = BlessingLacks({p});
    ASSERT_EQ(lacks.size(), 1u);
    EXPECT_EQ(lacks[0].target, "Fang");

    // the same member's other blessing is a lack of its own
    p.castTarget = "Cora";
    ASSERT_EQ(BlessingLacks({p}).size(), 1u);
    p.planned[0].given = false;
    EXPECT_EQ(BlessingLacks({p}).size(), 2u);
}

TEST(DcTestRepullTest, MissingBlessingsAreListedByBlessingAndPaladin)
{
    EXPECT_EQ(DescribeLacks({}), "none");
    EXPECT_EQ(DescribeLacks({{"blessing of might", "Dorn", "Eike"},
                             {"blessing of kings", "Aurel", "Cora"},
                             {"blessing of kings", "Aurel", "Bran"}}),
              "blessing of kings from Aurel: Bran, Cora; blessing of might from Dorn: Eike");
}

TEST(DcTestRepullTest, TheStatusNamesWhatHoldsAStart)
{
    EXPECT_EQ(DescribeHold(StartHold{}, 0, 0), "");
    StartHold h;
    h.blessings = true;
    EXPECT_EQ(DescribeHold(h, 3, 12500), "blessings (3 missing, 12s of 60s)");
    h.focus = true;
    EXPECT_EQ(DescribeHold(h, 3, 0), "focus, blessings (3 missing, 0s of 60s)");
    StartHold others;
    others.members = others.gossip = others.preStep = others.seated = others.retry = true;
    EXPECT_EQ(DescribeHold(others, 0, 0), "members, gossip NPC, object use, vehicles, start retry");
    StartHold ship;
    ship.transport = ship.aboard = ship.item = ship.retry = true;
    EXPECT_EQ(DescribeHold(ship, 0, 0), "transport, members aboard, equipped item, start retry");
    ship.blessings = true;
    EXPECT_TRUE(ship.Any());
    EXPECT_FALSE(ship.OnlyBlessings());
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

TEST(DcTestRepullTest, ThePacerKeepsTheRefreshToItsShareOfTheWorldThread)
{
    RefreshPacer p;
    EXPECT_TRUE(p.Ready(0));

    // a quarter: a 250 ms member ending at 10.25 s, the next one waits 750 ms
    p.Spent(10250, 250, 25);
    EXPECT_FALSE(p.Ready(10250));
    EXPECT_FALSE(p.Ready(10999));
    EXPECT_TRUE(p.Ready(11000));

    // a slower member buys a longer gap, the share stays the same
    p.Spent(12000, 1000, 25);
    EXPECT_FALSE(p.Ready(14999));
    EXPECT_TRUE(p.Ready(15000));

    // half: the gap is the member's own cost
    p.Spent(20000, 100, 50);
    EXPECT_FALSE(p.Ready(20099));
    EXPECT_TRUE(p.Ready(20100));

    // all of it: the next member goes on the next tick
    p.Spent(30000, 100, 100);
    EXPECT_TRUE(p.Ready(30000));
}

TEST(DcTestRepullTest, TheRefreshGapClampsTheShare)
{
    EXPECT_EQ(DcTestRepull::RefreshGapMs(100, 25), 300u);
    EXPECT_EQ(DcTestRepull::RefreshGapMs(100, 75), 33u);
    EXPECT_EQ(DcTestRepull::RefreshGapMs(100, 0), 9900u);  // read as 1%
    EXPECT_EQ(DcTestRepull::RefreshGapMs(100, 250), 0u);   // read as 100%
    EXPECT_EQ(DcTestRepull::RefreshGapMs(0, 25), 0u);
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

TEST(DcTestRepullTest, AnAttackableFocusIsOnlyAskedForWhenRequired)
{
    // a summoned boss in its intro: immune to players, so engaging it would break the intro
    Focus intro = BossHome();
    intro.attackable = false;
    EXPECT_TRUE(FocusReady(intro, false));

    intro.requireAttackable = true;
    EXPECT_FALSE(FocusReady(intro, false));
    intro.attackable = true;
    EXPECT_TRUE(FocusReady(intro, false));

    // a gossip start that brings the focus in still opens with none on the map
    Focus none;
    none.requireAttackable = true;
    EXPECT_TRUE(FocusReady(none, true));
    EXPECT_FALSE(FocusReady(none, false));
}

TEST(DcTestRepullTest, AnUnattackableFocusHoldsTheStartUntilTheIntroEnds)
{
    Tracker t;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    Sample s = Ready();
    s.focus.requireAttackable = true;
    s.focus.attackable = false;
    ASSERT_EQ(StepUntil(t, s, kSettleMs * 2), Action::None);
    EXPECT_TRUE(t.Holds(s, false).focus);

    s.focus.attackable = true;
    EXPECT_FALSE(t.Holds(s, false).Any());
    EXPECT_EQ(StepAggro(t, s), Action::Start);
}

TEST(DcTestRepullTest, APendingPreStepHoldsTheStartAndSaysSo)
{
    Tracker t;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    Sample s = Ready();
    s.preStepPending = true;
    ASSERT_EQ(StepUntil(t, s, kSettleMs * 2), Action::None);
    StartHold const h = t.Holds(s, false);
    EXPECT_TRUE(h.preStep);
    EXPECT_FALSE(h.members);
    EXPECT_FALSE(h.focus);
    EXPECT_FALSE(h.gossip);
    EXPECT_TRUE(h.Any());

    // the refresh and settle ran meanwhile, so the start goes the moment the step has run
    s.preStepPending = false;
    EXPECT_FALSE(t.Holds(s, false).Any());
    EXPECT_EQ(StepAggro(t, s), Action::Start);
}

TEST(DcTestRepullTest, ASeatedStartWaitsForEveryRiderAndSaysSo)
{
    // Flame Leviathan: the raid boards its vehicles through the refresh and the settle
    Tracker t;
    ASSERT_EQ(StepAggro(t, Ready()), Action::Refresh);
    Sample s = Ready();
    s.seatedReady = false;
    for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
    {
        ASSERT_EQ(StepAggro(t, s), Action::None) << ms;
        ASSERT_FALSE(t.Holds(s, false).Any()) << ms;
    }
    ASSERT_EQ(StepUntil(t, s, kSettleMs * 2), Action::None);
    StartHold const h = t.Holds(s, false);
    EXPECT_TRUE(h.seated);
    EXPECT_FALSE(h.members);
    EXPECT_FALSE(h.focus);
    EXPECT_FALSE(h.gossip);
    EXPECT_FALSE(h.preStep);
    EXPECT_TRUE(h.Any());

    s.seatedReady = true;
    EXPECT_FALSE(t.Holds(s, false).Any());
    EXPECT_EQ(StepAggro(t, s), Action::Start);
}

TEST(DcTestRepullTest, EveryPullAfterAWipeWaitsForTheRidersAgain)
{
    Tracker t;
    StartFirstPull(t);
    Sample dead = Fighting();
    dead.anyAlive = false;
    dead.anyDead = true;
    ASSERT_EQ(StepUntil(t, dead, kWipeGrace * 2), Action::Wipe);
    Sample quiet = dead;
    quiet.encounterInProgress = false;
    quiet.focus.inCombat = false;
    ASSERT_EQ(StepAggro(t, quiet), Action::Revive);

    // revived on foot at the drop, the old vehicles gone with his reset
    Sample onFoot = Ready();
    onFoot.seatedReady = false;
    ASSERT_EQ(StepAggro(t, onFoot), Action::Refresh);
    EXPECT_EQ(StepUntil(t, onFoot, kSettleMs * 3), Action::None);
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
}

TEST(DcTestRepullTest, RidersOnFootAreSentToBoardOncePerPrepare)
{
    Tracker t;
    Sample s = Ready();
    s.seatedReady = false;

    Sample landing = s;
    landing.allReady = false;
    EXPECT_FALSE(t.BoardDue(landing));
    EXPECT_TRUE(t.BoardDue(s));
    ASSERT_EQ(StepAggro(t, s), Action::Refresh);
    EXPECT_TRUE(t.BoardDue(s));
    t.MarkBoardSent();
    EXPECT_FALSE(t.BoardDue(s));
    EXPECT_EQ(StepUntil(t, s, kSettleMs * 2), Action::None);
    EXPECT_FALSE(t.BoardDue(s));

    EXPECT_FALSE(Tracker{}.BoardDue(Ready()));
}

TEST(DcTestRepullTest, EveryReviveSendsTheRidersToBoardAgain)
{
    Sample onFoot = Ready();
    onFoot.seatedReady = false;

    Tracker t;
    ASSERT_EQ(StepAggro(t, onFoot), Action::Refresh);
    t.MarkBoardSent();
    Sample dying = onFoot;
    dying.anyDead = true;
    dying.allReady = false;
    ASSERT_EQ(StepAggro(t, dying), Action::Revive);
    EXPECT_FALSE(t.BoardDue(dying));
    EXPECT_TRUE(t.BoardDue(onFoot));

    Tracker w;
    ASSERT_EQ(StepAggro(w, onFoot), Action::Refresh);
    w.MarkBoardSent();
    for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
        ASSERT_EQ(StepAggro(w, Ready()), Action::None);
    ASSERT_EQ(StepAggro(w, Ready()), Action::Start);
    w.PullStarted();
    EXPECT_FALSE(w.BoardDue(onFoot));
    Sample dead = Fighting();
    dead.anyAlive = false;
    dead.anyDead = true;
    ASSERT_EQ(StepUntil(w, dead, kWipeGrace * 2), Action::Wipe);
    EXPECT_FALSE(w.BoardDue(onFoot));
    Sample quiet = dead;
    quiet.encounterInProgress = false;
    quiet.focus.inCombat = false;
    ASSERT_EQ(StepAggro(w, quiet), Action::Revive);
    EXPECT_TRUE(w.BoardDue(onFoot));
}

TEST(DcTestRepullTest, VehiclesSeenAreTalliedByEntry)
{
    using DcTestRepull::DescribeVehiclesSeen;
    using DcTestRepull::VehicleSeen;
    EXPECT_EQ(DescribeVehiclesSeen({}), "none");

    auto const hull = [](std::uint32_t entry, float distance, bool inSight)
    {
        VehicleSeen v;
        v.entry = entry;
        v.distance = distance;
        v.spellClick = true;
        v.freeSeats = 2;
        v.inSight = inSight;
        return v;
    };
    EXPECT_EQ(DescribeVehiclesSeen({hull(33109, 66.0f, false), hull(33062, 56.1f, true), hull(33060, 66.4f, false),
                                    hull(33062, 55.2f, true)}),
              "33060 x1 (click 1, empty 1, in sight 0), "
              "33062 x2 (click 2, empty 2, in sight 2, nearest boardable 55.2yd), "
              "33109 x1 (click 1, empty 1, in sight 0)");

    VehicleSeen taken = hull(33060, 10.0f, true);
    taken.inUse = true;
    VehicleSeen locked = hull(33060, 12.0f, true);
    locked.spellClick = false;
    VehicleSeen full = hull(33060, 14.0f, true);
    full.freeSeats = 0;
    VehicleSeen hidden = hull(33060, 20.0f, false);
    VehicleSeen open = hull(33060, 30.0f, true);
    EXPECT_EQ(DescribeVehiclesSeen({taken, locked, full, hidden, open}),
              "33060 x5 (click 4, empty 3, in sight 4, nearest boardable 30.0yd)");
}

TEST(DcTestRepullTest, RidersAreCountedByWhatTheySitIn)
{
    using DcTestRepull::CountEntries;
    EXPECT_EQ(CountEntries({}), "none");
    EXPECT_EQ(CountEntries({33109, 33060, 33109, 33067}), "33060 x1, 33067 x1, 33109 x2");
}

TEST(DcTestRepullTest, LineSlotsSpreadEvenlyFromEndToEnd)
{
    using DcTestRepull::LineSlots;
    using DcTestRepull::Spot;
    Spot const from{175.0f, 38.37f, 409.8f, 0.0f};
    Spot const to{175.0f, -112.37f, 409.8f, 1.0f};

    EXPECT_TRUE(LineSlots(from, to, 0).empty());

    std::vector<Spot> const one = LineSlots(from, to, 1);
    ASSERT_EQ(one.size(), 1u);
    EXPECT_FLOAT_EQ(one[0].x, 175.0f);
    EXPECT_NEAR(one[0].y, -37.0f, 0.01f);

    // 25-man: five each of siege engines, choppers and demolishers
    std::vector<Spot> const fleet = LineSlots(from, to, 15);
    ASSERT_EQ(fleet.size(), 15u);
    EXPECT_NEAR(fleet.front().y, 38.37f, 0.01f);
    EXPECT_NEAR(fleet.back().y, -112.37f, 0.01f);
    for (std::size_t i = 1; i < fleet.size(); ++i)
    {
        EXPECT_NEAR(fleet[i - 1].y - fleet[i].y, 150.74f / 14.0f, 0.01f) << i;
        EXPECT_FLOAT_EQ(fleet[i].x, 175.0f) << i;
        EXPECT_FLOAT_EQ(fleet[i].z, 409.8f) << i;
        // every vehicle faces as the line's start does
        EXPECT_FLOAT_EQ(fleet[i].o, 0.0f) << i;
    }

    // z follows the line
    std::vector<Spot> const slope = LineSlots(Spot{0.0f, 0.0f, 10.0f, 0.0f}, Spot{10.0f, 0.0f, 20.0f, 0.0f}, 3);
    ASSERT_EQ(slope.size(), 3u);
    EXPECT_FLOAT_EQ(slope[1].x, 5.0f);
    EXPECT_FLOAT_EQ(slope[1].z, 15.0f);
}

TEST(DcTestRepullTest, LineRanksKeepTheOrderTheFleetStoodIn)
{
    using DcTestRepull::LineRanks;
    using DcTestRepull::Spot;
    Spot const from{175.0f, 38.37f, 409.8f, 0.0f};
    Spot const to{175.0f, -112.37f, 409.8f, 0.0f};

    // the core's slots at x 119.8, north to south: a demolisher, a siege engine, a chopper
    std::vector<Spot> const at = {Spot{119.8f, -72.37f, 409.8f, 0.0f}, Spot{119.8f, 38.37f, 409.8f, 0.0f},
                                  Spot{119.8f, -17.37f, 409.8f, 0.0f}};
    EXPECT_EQ(LineRanks(from, to, at), (std::vector<std::size_t>{2, 0, 1}));

    // a line laid the other way round reverses the order
    EXPECT_EQ(LineRanks(to, from, at), (std::vector<std::size_t>{0, 2, 1}));

    // side by side across the line, they keep the order they were listed in
    std::vector<Spot> const abreast = {Spot{130.0f, 0.0f, 0.0f, 0.0f}, Spot{110.0f, 0.0f, 0.0f, 0.0f}};
    EXPECT_EQ(LineRanks(from, to, abreast), (std::vector<std::size_t>{0, 1}));

    EXPECT_TRUE(LineRanks(from, to, {}).empty());
}

// ---- a start aboard a ship ---------------------------------------------------------------

namespace
{
    Action StepShip(Tracker& t, Sample const& s)
    {
        return t.Step(s, kStep, kCap, /*gossipStart*/ true, kWipeGrace);
    }

    Action StepShipUntil(Tracker& t, Sample const& s, std::uint32_t limitMs)
    {
        for (std::uint32_t ms = 0; ms < limitMs; ms += kStep)
            if (Action const a = StepShip(t, s); a != Action::None)
                return a;
        return Action::None;
    }

    Sample AtTheDock()
    {
        Sample s;
        s.allReady = true;
        s.allAboard = false;
        s.itemEquipped = false;
        return s;
    }
}

TEST(DcTestRepullTest, TheRaidIsSentAboardOnceTheShipIsParkedAndAgainAfterTheRetryWait)
{
    Tracker t;
    Sample const s = AtTheDock();
    Sample flying = s;
    flying.transportReady = false;
    EXPECT_FALSE(t.TransportBoardDue(flying));
    Sample landing = s;
    landing.allReady = false;
    EXPECT_FALSE(t.TransportBoardDue(landing));
    EXPECT_TRUE(t.TransportBoardDue(s));

    ASSERT_EQ(StepShip(t, s), Action::Refresh);
    ASSERT_TRUE(t.TransportBoardDue(s));
    t.MarkTransportBoardSent();
    for (std::uint32_t ms = kStep; ms < kTransportBoardRetryMs; ms += kStep)
    {
        ASSERT_EQ(StepShip(t, s), Action::None) << ms;
        ASSERT_FALSE(t.TransportBoardDue(s)) << ms;
    }
    ASSERT_EQ(StepShip(t, s), Action::None);
    EXPECT_TRUE(t.TransportBoardDue(s));

    Sample aboard = s;
    aboard.allAboard = true;
    EXPECT_FALSE(t.TransportBoardDue(aboard));

    Tracker pulling;
    pulling.PullStarted();
    EXPECT_FALSE(pulling.TransportBoardDue(s));
    EXPECT_FALSE(Tracker{}.TransportBoardDue(Ready()));
}

TEST(DcTestRepullTest, AShipStartWaitsForTheShipAndEveryMemberAboardAndSaysSo)
{
    Tracker t;
    Sample s = AtTheDock();
    s.itemEquipped = true;
    s.transportReady = false;
    ASSERT_EQ(StepShip(t, s), Action::Refresh);
    ASSERT_EQ(StepShipUntil(t, s, kSettleMs * 2), Action::None);
    StartHold h = t.Holds(s, true);
    EXPECT_TRUE(h.transport);
    EXPECT_TRUE(h.aboard);
    EXPECT_FALSE(h.item);
    EXPECT_FALSE(h.focus);
    EXPECT_FALSE(h.gossip);
    EXPECT_EQ(DescribeHold(h, 0, 0), "transport, members aboard");

    s.transportReady = true;
    ASSERT_EQ(StepShip(t, s), Action::None);
    h = t.Holds(s, true);
    EXPECT_FALSE(h.transport);
    EXPECT_TRUE(h.aboard);

    s.allAboard = true;
    EXPECT_FALSE(t.Holds(s, true).Any());
    EXPECT_EQ(StepShip(t, s), Action::Start);
}

TEST(DcTestRepullTest, TheItemWaitCountsFromTheRaidBeingAboardAndEndsAtItsCap)
{
    Tracker t;
    t.itemWaitMs = 90 * 1000;
    Sample const s = AtTheDock();
    ASSERT_EQ(StepShip(t, s), Action::Refresh);
    ASSERT_EQ(StepShipUntil(t, s, 60 * 1000), Action::None);
    EXPECT_EQ(t.AboardForMs(), 0u);
    StartHold h = t.Holds(s, true);
    EXPECT_TRUE(h.aboard);
    EXPECT_TRUE(h.item);

    Sample aboard = s;
    aboard.allAboard = true;
    for (std::uint32_t ms = 0; ms < t.itemWaitMs; ms += kStep)
        ASSERT_EQ(StepShip(t, aboard), Action::None) << ms;
    h = t.Holds(aboard, true);
    EXPECT_FALSE(h.aboard);
    EXPECT_TRUE(h.item);
    EXPECT_EQ(DescribeHold(h, 0, 0), "equipped item");
    EXPECT_EQ(StepShip(t, aboard), Action::Start);
}

TEST(DcTestRepullTest, AnEquippedItemStartsTheShipPullAtOnce)
{
    Tracker t;
    t.itemWaitMs = 90 * 1000;
    Sample s = AtTheDock();
    s.allAboard = true;
    ASSERT_EQ(StepShip(t, s), Action::Refresh);
    ASSERT_EQ(StepShipUntil(t, s, kSettleMs * 2), Action::None);
    EXPECT_TRUE(t.Holds(s, true).item);

    s.itemEquipped = true;
    EXPECT_FALSE(t.Holds(s, true).Any());
    EXPECT_EQ(StepShip(t, s), Action::Start);

    Tracker none;
    Sample bare = AtTheDock();
    bare.allAboard = true;
    ASSERT_EQ(StepShip(none, bare), Action::Refresh);
    EXPECT_EQ(StepShipUntil(none, bare, kSettleMs * 2), Action::Start);
}

TEST(DcTestRepullTest, AReviveSendsTheRaidAboardAgainAndRestartsTheItemWait)
{
    Tracker t;
    t.itemWaitMs = 90 * 1000;
    Sample aboard = AtTheDock();
    aboard.allAboard = true;
    ASSERT_EQ(StepShip(t, aboard), Action::Refresh);
    t.MarkTransportBoardSent();
    for (std::uint32_t ms = 0; ms < 10 * kStep; ms += kStep)
        ASSERT_EQ(StepShip(t, aboard), Action::None) << ms;
    EXPECT_EQ(t.AboardForMs(), 10 * kStep);

    Sample dying = AtTheDock();
    dying.anyDead = true;
    dying.allReady = false;
    ASSERT_EQ(StepShip(t, dying), Action::Revive);
    EXPECT_EQ(t.AboardForMs(), 0u);
    EXPECT_TRUE(t.TransportBoardDue(AtTheDock()));
}

TEST(DcTestRepullTest, AShipPullRevivesOnlyOnceANewShipIsParked)
{
    Tracker t;
    Sample s = AtTheDock();
    s.allAboard = true;
    s.itemEquipped = true;
    ASSERT_EQ(StepShip(t, s), Action::Refresh);
    ASSERT_EQ(StepShipUntil(t, s, kSettleMs * 2), Action::Start);
    t.PullStarted();

    Sample fight = s;
    fight.encounterInProgress = true;
    fight.transportReady = false;
    fight.gossipReady = false;
    ASSERT_EQ(StepShip(t, fight), Action::None);
    Sample lost = fight;
    lost.encounterInProgress = false;
    lost.allAboard = false;
    ASSERT_EQ(StepShipUntil(t, lost, kEncounterOverMs * 2), Action::Wipe);

    Sample sailing = lost;
    sailing.gossipReady = true;
    for (std::uint32_t ms = 0; ms < 60 * 1000; ms += kStep)
        ASSERT_EQ(StepShip(t, sailing), Action::None) << ms;
    EXPECT_EQ(t.phase, Phase::Resolving);

    Sample docked = sailing;
    docked.transportReady = true;
    EXPECT_EQ(StepShip(t, docked), Action::Revive);
    EXPECT_EQ(t.phase, Phase::Prepare);
    EXPECT_TRUE(t.TransportBoardDue(docked));
}

// ---- the engage after a gossip start ---------------------------------------------------

namespace
{
    Action StepGossip(Tracker& t, Sample const& s)
    {
        return t.Step(s, kStep, kCap, /*gossipStart*/ true, kWipeGrace);
    }

    // Twin Val'kyr between scene 304 and EVENT_VALKYRIES_ATTACK: the encounter is in
    // progress, both twins fly in unattackable
    Sample TwinsInTheIntro()
    {
        Sample s = Ready();
        s.encounterInProgress = true;
        s.focus.attackable = false;
        return s;
    }

    // the attack event: aggressive and attackable, 85yd from the raid, nobody pulled them
    Sample TwinsWaiting()
    {
        Sample s = TwinsInTheIntro();
        s.focus.attackable = true;
        return s;
    }

    Tracker EngagingTracker()
    {
        Tracker t;
        t.engageAfterGossip = true;
        return t;
    }

    // Prepare to a started gossip pull; the gossip brings the focus in
    void StartGossipPull(Tracker& t)
    {
        Sample s = Ready();
        s.focus = Focus{};
        ASSERT_EQ(StepGossip(t, s), Action::Refresh);
        for (std::uint32_t ms = 0; ms < kSettleMs; ms += kStep)
            ASSERT_EQ(StepGossip(t, s), Action::None);
        ASSERT_EQ(StepGossip(t, s), Action::Start);
        t.PullStarted();
    }
}

TEST(DcTestRepullTest, AnEngageNeedsALivingAttackableFocusNobodyFights)
{
    EXPECT_TRUE(EngageReady(BossHome()));

    // the start gate's requireAttackable plays no part, the engage always waits for it
    Focus f = BossHome();
    f.attackable = false;
    ASSERT_FALSE(f.requireAttackable);
    EXPECT_FALSE(EngageReady(f));
    f = BossHome();
    f.inCombat = true;
    EXPECT_FALSE(EngageReady(f));
    f = BossHome();
    f.returning = true;
    EXPECT_FALSE(EngageReady(f));
    f = BossHome();
    f.alive = false;
    EXPECT_FALSE(EngageReady(f));
    // not summoned yet
    EXPECT_FALSE(EngageReady(Focus{}));
}

TEST(DcTestRepullTest, AGossipStartEngagesItsFocusOnlyOnceItTurnsAttackable)
{
    Tracker t = EngagingTracker();
    StartGossipPull(t);

    // scenes 301 to 303: no twins, then the twins flying in
    Sample gossip = Ready();
    gossip.focus = Focus{};
    for (std::uint32_t ms = 0; ms < 16000; ms += kStep)
        ASSERT_EQ(StepGossip(t, gossip), Action::None) << ms;
    for (std::uint32_t ms = 0; ms < 60000; ms += kStep)
        ASSERT_EQ(StepGossip(t, TwinsInTheIntro()), Action::None) << ms;

    EXPECT_EQ(StepGossip(t, TwinsWaiting()), Action::Engage);
    // repeats until the glue confirms it really ran
    EXPECT_EQ(StepGossip(t, TwinsWaiting()), Action::Engage);
    t.FocusEngaged();

    // once per pull, even if Fjola still reads out of combat
    for (std::uint32_t ms = 0; ms < kEncounterOverMs * 4; ms += kStep)
        ASSERT_EQ(StepGossip(t, TwinsWaiting()), Action::None) << ms;
    EXPECT_EQ(StepGossip(t, Fighting()), Action::None);
    EXPECT_EQ(t.phase, Phase::Pulling);
}

TEST(DcTestRepullTest, OnlyARowThatAsksEngagesAfterItsGossip)
{
    Tracker plain;
    StartGossipPull(plain);
    for (std::uint32_t ms = 0; ms < kWipeGrace * 2; ms += kStep)
        ASSERT_EQ(StepGossip(plain, TwinsWaiting()), Action::None) << ms;

    // an aggro start's own step was the engage
    Tracker aggro = EngagingTracker();
    StartFirstPull(aggro);
    EXPECT_EQ(StepAggro(aggro, TwinsWaiting()), Action::None);
}

TEST(DcTestRepullTest, AFocusSomebodyElsePulledIsNotEngaged)
{
    Tracker t = EngagingTracker();
    StartGossipPull(t);
    ASSERT_EQ(StepGossip(t, Fighting()), Action::None);
    // a twin out of combat again later in the same pull
    EXPECT_EQ(StepGossip(t, TwinsWaiting()), Action::None);

    // engaged before the start step: that was the pull
    Tracker early = EngagingTracker();
    ASSERT_EQ(StepGossip(early, Fighting()), Action::Engaged);
    EXPECT_EQ(StepGossip(early, TwinsWaiting()), Action::None);

    // an intro the raid didn't start still leaves the twins waiting for the pull
    Tracker other = EngagingTracker();
    ASSERT_EQ(StepGossip(other, TwinsInTheIntro()), Action::Engaged);
    EXPECT_EQ(StepGossip(other, TwinsWaiting()), Action::Engage);
}

TEST(DcTestRepullTest, EveryPullAfterAWipeEngagesAgain)
{
    Tracker t = EngagingTracker();
    StartGossipPull(t);
    ASSERT_EQ(StepGossip(t, TwinsWaiting()), Action::Engage);
    t.FocusEngaged();
    ASSERT_EQ(StepGossip(t, Fighting()), Action::None);

    Sample dead = Fighting();
    dead.anyAlive = false;
    dead.anyDead = true;
    Action a = Action::None;
    for (std::uint32_t ms = 0; ms < kWipeGrace * 2 && a == Action::None; ms += kStep)
        a = StepGossip(t, dead);
    ASSERT_EQ(a, Action::Wipe);

    // the cleanup despawned the twins and brought Barrett back
    Sample reset;
    reset.anyAlive = false;
    reset.anyDead = true;
    ASSERT_EQ(StepGossip(t, reset), Action::Revive);

    // the retry gossip replays the intro
    StartGossipPull(t);
    EXPECT_EQ(t.pulls, 2u);
    EXPECT_EQ(StepGossip(t, TwinsInTheIntro()), Action::None);
    EXPECT_EQ(StepGossip(t, TwinsWaiting()), Action::Engage);
}

namespace
{
    using DcTestRepull::EnterAid;
    using DcTestRepull::kEnterAidRetryMs;

    Tracker AnubarakTracker()
    {
        Tracker t;
        t.focusOnEnter = true;
        return t;
    }

    Sample NoFocus()
    {
        Sample s = Ready();
        s.focus = Focus{};
        s.focus.requireAttackable = true;
        return s;
    }

    Sample Submerged()
    {
        Sample s = Ready();
        s.focus.requireAttackable = true;
        s.focus.attackable = false;
        return s;
    }

    void WipeAndReset(Tracker& t)
    {
        StartFirstPull(t);
        ASSERT_EQ(StepAggro(t, Fighting()), Action::None);
        Sample dead = Fighting();
        dead.anyAlive = false;
        dead.anyDead = true;
        ASSERT_EQ(StepUntil(t, dead, kWipeGrace * 2), Action::Wipe);
        Sample cleaned;
        cleaned.anyAlive = false;
        cleaned.anyDead = true;
        ASSERT_EQ(StepAggro(t, cleaned), Action::Revive);
        ASSERT_EQ(t.phase, Phase::Prepare);
    }
}

TEST(DcTestRepullTest, OnlyARowThatAsksGetsHelpBringingItsFocusBack)
{
    Tracker t;
    WipeAndReset(t);
    EXPECT_EQ(t.EnterAidDue(NoFocus()), EnterAid::None);
    EXPECT_EQ(t.EnterAidDue(Submerged()), EnterAid::None);
}

TEST(DcTestRepullTest, TheFirstPullReplaysOnlyOnceItsWaitIsOver)
{
    Tracker t = AnubarakTracker();
    t.firstStartMs = kSettleMs * 4;
    ASSERT_EQ(StepAggro(t, NoFocus()), Action::Refresh);
    for (std::uint32_t ms = kStep; ms < t.firstStartMs; ms += kStep)
    {
        ASSERT_EQ(t.EnterAidDue(NoFocus()), EnterAid::None) << ms;
        ASSERT_EQ(StepAggro(t, NoFocus()), Action::None) << ms;
    }
    ASSERT_TRUE(t.Settled());
    EXPECT_EQ(t.EnterAidDue(NoFocus()), EnterAid::Replay);
}

TEST(DcTestRepullTest, AWipeReplaysThePlayerEnterHookOnceTheRaidStandsReady)
{
    Tracker t = AnubarakTracker();
    WipeAndReset(t);

    Sample landing = NoFocus();
    landing.allReady = false;
    EXPECT_EQ(t.EnterAidDue(landing), EnterAid::None);

    ASSERT_EQ(StepAggro(t, NoFocus()), Action::Refresh);
    ASSERT_EQ(t.EnterAidDue(NoFocus()), EnterAid::Replay);
    t.EnterAidGiven();

    for (std::uint32_t ms = kStep; ms < kEnterAidRetryMs; ms += kStep)
    {
        ASSERT_EQ(StepAggro(t, NoFocus()), Action::None);
        ASSERT_EQ(t.EnterAidDue(NoFocus()), EnterAid::None) << ms;
    }
    ASSERT_EQ(StepAggro(t, NoFocus()), Action::None);
    EXPECT_EQ(t.EnterAidDue(NoFocus()), EnterAid::Replay);

    Sample back = Ready();
    back.focus.requireAttackable = true;
    EXPECT_EQ(t.EnterAidDue(back), EnterAid::None);
}

TEST(DcTestRepullTest, AFocusUpButNotAttackableHasTheRaidLookAgainUntilItIs)
{
    Tracker t = AnubarakTracker();
    ASSERT_EQ(StepAggro(t, Submerged()), Action::Refresh);
    ASSERT_EQ(t.EnterAidDue(Submerged()), EnterAid::Nudge);
    t.EnterAidGiven();
    EXPECT_EQ(t.EnterAidDue(Submerged()), EnterAid::None);

    for (std::uint32_t ms = 0; ms < kEnterAidRetryMs; ms += kStep)
        ASSERT_EQ(StepAggro(t, Submerged()), Action::None);
    EXPECT_EQ(t.EnterAidDue(Submerged()), EnterAid::Nudge);

    Sample up = Submerged();
    up.focus.attackable = true;
    EXPECT_EQ(t.EnterAidDue(up), EnterAid::None);
    Sample pulled = Submerged();
    pulled.focus.inCombat = true;
    EXPECT_EQ(t.EnterAidDue(pulled), EnterAid::None);
}

TEST(DcTestRepullTest, NoHelpOnceThePullIsUnderway)
{
    Tracker t = AnubarakTracker();
    WipeAndReset(t);
    StartFirstPull(t);
    ASSERT_EQ(t.phase, Phase::Pulling);
    EXPECT_EQ(t.EnterAidDue(NoFocus()), EnterAid::None);
    EXPECT_EQ(t.EnterAidDue(Submerged()), EnterAid::None);
}

TEST(DcTestRepullTest, AnUnattackableFocusHoldsTheStartWhileItIsHelped)
{
    Tracker t = AnubarakTracker();
    ASSERT_EQ(StepAggro(t, Submerged()), Action::Refresh);
    ASSERT_EQ(StepUntil(t, Submerged(), kSettleMs * 2), Action::None);
    EXPECT_TRUE(t.Holds(Submerged(), false).focus);
    EXPECT_TRUE(t.Holds(NoFocus(), false).focus);

    Sample up = Submerged();
    up.focus.attackable = true;
    EXPECT_EQ(StepAggro(t, up), Action::Start);
}

TEST(DcTestRepullTest, APackWithADeadMemberHoldsTheStartUntilItIsWhole)
{
    Sample broken = Ready();
    broken.focus.packWhole = false;
    EXPECT_FALSE(FocusReady(broken.focus, false));
    EXPECT_TRUE(FocusReady(Ready().focus, false));

    Tracker t;
    ASSERT_EQ(StepAggro(t, broken), Action::Refresh);
    EXPECT_EQ(StepUntil(t, broken, kSettleMs + 60 * 1000), Action::None);
    EXPECT_TRUE(t.Holds(broken, false).focus);
    EXPECT_EQ(StepAggro(t, Ready()), Action::Start);
}

TEST(DcTestRepullTest, AWipeRespawnsTheDeadPackMembersOnceTheSurvivorsAreHome)
{
    Tracker t;
    StartFirstPull(t);
    Sample fight = Fighting();
    fight.encounterInProgress = false;
    ASSERT_EQ(StepAggro(t, fight), Action::None);
    fight.focus.packWhole = false;
    ASSERT_EQ(StepAggro(t, fight), Action::None);
    EXPECT_FALSE(t.PackRespawnDue(fight));

    Sample lost = fight;
    lost.focus.inCombat = false;
    lost.focus.returning = true;
    lost.anyAlive = false;
    lost.anyDead = true;
    lost.allReady = false;
    ASSERT_EQ(StepUntil(t, lost, kWipeGrace * 2), Action::Wipe);
    ASSERT_EQ(StepAggro(t, lost), Action::None);
    EXPECT_FALSE(t.PackRespawnDue(lost));

    lost.focus.returning = false;
    ASSERT_EQ(StepAggro(t, lost), Action::Revive);
    ASSERT_TRUE(t.PackRespawnDue(lost));
    t.MarkPackRespawned();
    EXPECT_FALSE(t.PackRespawnDue(lost));

    Sample up = Ready();
    up.focus.packWhole = false;
    ASSERT_EQ(StepAggro(t, up), Action::Refresh);
    for (std::uint32_t ms = kStep; ms < kPackRespawnRetryMs; ms += kStep)
    {
        EXPECT_FALSE(t.PackRespawnDue(up)) << ms;
        ASSERT_EQ(StepAggro(t, up), Action::None);
    }
    EXPECT_TRUE(t.PackRespawnDue(up));
    EXPECT_FALSE(t.PackRespawnDue(Ready()));
}

TEST(DcTestRepullTest, ASecondWipeRespawnsThePackWithoutAWait)
{
    Sample lost = Ready();
    lost.focus.packWhole = false;
    lost.anyAlive = false;
    lost.allReady = false;

    Tracker t;
    for (int wipe = 1; wipe <= 2; ++wipe)
    {
        ReachStart(t);
        t.PullStarted();
        ASSERT_EQ(StepUntil(t, lost, kWipeGrace * 2), Action::Wipe) << wipe;
        ASSERT_EQ(StepAggro(t, lost), Action::Revive) << wipe;
        EXPECT_TRUE(t.PackRespawnDue(lost)) << wipe;
        t.MarkPackRespawned();
    }
}

namespace
{
    using DcDoorPolicy::LockSlot;

    // Lock 579 (the 10-man planetarium console): either key
    std::vector<LockSlot> TwoKeys()
    {
        return {LockSlot{LOCK_KEY_ITEM, 45796, 0}, LockSlot{LOCK_KEY_ITEM, 45798, 0}};
    }
}

TEST(DcTestObjectUseTest, KeyItemsAreTheLocksItemSlotsInOrder)
{
    std::vector<LockSlot> const keys = TwoKeys();
    EXPECT_EQ(DcTestObjectUse::KeyItems(keys.data(), keys.size()), (std::vector<std::uint32_t>{45796, 45798}));

    // skill and spell slots, empty slots and an item slot without an item name no key
    std::vector<LockSlot> const mixed = {LockSlot{LOCK_KEY_SKILL, 2, 100}, LockSlot{LOCK_KEY_SPELL, 7, 0},
                                         LockSlot{LOCK_KEY_ITEM, 0, 0}, LockSlot{LOCK_KEY_NONE, 5, 0},
                                         LockSlot{LOCK_KEY_ITEM, 45798, 0}};
    EXPECT_EQ(DcTestObjectUse::KeyItems(mixed.data(), mixed.size()), (std::vector<std::uint32_t>{45798}));

    EXPECT_TRUE(DcTestObjectUse::KeyItems(nullptr, 0).empty());
}

TEST(DcTestObjectUseTest, AUserWithoutAKeyIsLentTheFirstOne)
{
    std::vector<LockSlot> const keys = TwoKeys();
    auto const none = [](std::uint32_t) { return false; };
    EXPECT_EQ(DcTestObjectUse::KeyToGrant(keys.data(), keys.size(), none), std::optional<std::uint32_t>(45796));
}

TEST(DcTestObjectUseTest, AUserHoldingAnyKeyIsLentNothing)
{
    std::vector<LockSlot> const keys = TwoKeys();
    auto const second = [](std::uint32_t item) { return item == 45798; };
    EXPECT_FALSE(DcTestObjectUse::KeyToGrant(keys.data(), keys.size(), second).has_value());
}

TEST(DcTestObjectUseTest, ALockWithoutKeyItemsNeedsNoLoan)
{
    std::vector<LockSlot> const skill = {LockSlot{LOCK_KEY_SKILL, 1, 0}};
    auto const none = [](std::uint32_t) { return false; };
    EXPECT_FALSE(DcTestObjectUse::KeyToGrant(skill.data(), skill.size(), none).has_value());
    EXPECT_FALSE(DcTestObjectUse::KeyToGrant(nullptr, 0, none).has_value());
}

TEST(DcMapUpdateWatchTest, CountsOnlyTheWatchedInstanceFromTheWatchOn)
{
    DcMapUpdateWatch::Updated(901);
    DcMapUpdateWatch::Watch(901);
    EXPECT_EQ(DcMapUpdateWatch::Updates(901), 0u);
    DcMapUpdateWatch::Updated(902);
    EXPECT_EQ(DcMapUpdateWatch::Updates(901), 0u);
    DcMapUpdateWatch::Updated(901);
    DcMapUpdateWatch::Updated(901);
    EXPECT_EQ(DcMapUpdateWatch::Updates(901), 2u);
    EXPECT_EQ(DcMapUpdateWatch::Updates(902), 0u);
    DcMapUpdateWatch::Unwatch(901);
}

TEST(DcMapUpdateWatchTest, AWatchStartsOverAndEndsWithTheUnwatch)
{
    DcMapUpdateWatch::Watch(903);
    DcMapUpdateWatch::Updated(903);
    DcMapUpdateWatch::Watch(903);
    EXPECT_EQ(DcMapUpdateWatch::Updates(903), 0u);
    DcMapUpdateWatch::Unwatch(903);
    DcMapUpdateWatch::Updated(903);
    EXPECT_EQ(DcMapUpdateWatch::Updates(903), 0u);
}
