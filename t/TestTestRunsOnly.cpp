/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include "DcStrategyGate.h"
#include "DcTestRunsOnly.h"

using DcStrategyGate::Action;
using DcStrategyGate::MakePlan;
using DcStrategyGate::Plan;

TEST(DcTestRunsOnlyTest, OnlyTestRunBotsPassWhileOn)
{
    static_assert(DcTestRunsOnly::Allows(/*testRunsOnly*/ false, /*inTestRun*/ false));
    static_assert(DcTestRunsOnly::Allows(false, true));
    static_assert(DcTestRunsOnly::Allows(true, true));
    static_assert(!DcTestRunsOnly::Allows(true, false));
    SUCCEED();
}

// Reconcile reads a kept-back bot in a dungeon as "outside": both strategies
// come off and its run state is torn down, exactly as on leaving the dungeon.
TEST(DcTestRunsOnlyTest, KeptBackBotInADungeonIsStripped)
{
    bool const inDungeon = true;
    bool const wanted = inDungeon && DcTestRunsOnly::Allows(true, false);
    Plan const plan = MakePlan(wanted, /*hasNonCombat*/ true, /*hasCombat*/ true, false, false);
    EXPECT_EQ(plan.nonCombat, Action::Strip);
    EXPECT_EQ(plan.combat, Action::Strip);
    EXPECT_TRUE(plan.teardown);

    // Nothing installed and nothing to strip: no work at all.
    Plan const bare = MakePlan(wanted, false, false, false, false);
    EXPECT_EQ(bare.nonCombat, Action::None);
    EXPECT_EQ(bare.combat, Action::None);
    EXPECT_FALSE(bare.teardown);

    // A test-run bot in the same dungeon still gets the pair.
    Plan const held = MakePlan(inDungeon && DcTestRunsOnly::Allows(true, true), false, false, false, false);
    EXPECT_EQ(held.nonCombat, Action::Install);
    EXPECT_EQ(held.combat, Action::Install);
}

TEST(DcTestRunsOnlyTest, StartKeywords)
{
    using DcTestRunsOnly::IsStartKeyword;
    EXPECT_TRUE(IsStartKeyword("dc on"));
    EXPECT_TRUE(IsStartKeyword("DC ON"));
    EXPECT_TRUE(IsStartKeyword("  dc on  "));
    EXPECT_TRUE(IsStartKeyword("dc on ubrs"));
    EXPECT_TRUE(IsStartKeyword("dungeon clear on"));
    EXPECT_TRUE(IsStartKeyword("Dungeon Clear On lbrs"));

    EXPECT_FALSE(IsStartKeyword(""));
    EXPECT_FALSE(IsStartKeyword("dc off"));
    EXPECT_FALSE(IsStartKeyword("dc status"));
    EXPECT_FALSE(IsStartKeyword("dc only"));
    EXPECT_FALSE(IsStartKeyword("dcon"));
    EXPECT_FALSE(IsStartKeyword("let's dc on later"));
}
