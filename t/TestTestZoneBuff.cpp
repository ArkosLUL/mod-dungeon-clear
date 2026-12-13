/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include "TestRun/DcTestZoneBuff.h"

using DcTestDungeonRegistry::FactionSpell;
using DcTestZoneBuff::Census;
using DcTestZoneBuff::Covers;
using DcTestZoneBuff::ForRun;
using DcTestZoneBuff::OwnedUnit;
using DcTestZoneBuff::Tally;

TEST(DcTestZoneBuffTest, OnlyHeroicRunsTakeTheRowsBuff)
{
    FactionSpell const row{73828, 73822};

    FactionSpell const heroic = ForRun(row, true);
    EXPECT_TRUE(heroic.IsSet());
    EXPECT_EQ(heroic.alliance, 73828u);
    EXPECT_EQ(heroic.horde, 73822u);

    EXPECT_FALSE(ForRun(row, false).IsSet());
    EXPECT_FALSE(ForRun(FactionSpell{}, true).IsSet());
}

TEST(DcTestZoneBuffTest, EachMemberGetsTheSpellOfItsFaction)
{
    FactionSpell const row{73828, 73822};
    EXPECT_EQ(row.For(false), 73828u);
    EXPECT_EQ(row.For(true), 73822u);
}

TEST(DcTestZoneBuffTest, CoversALivingPetOrGuardianOfAMember)
{
    EXPECT_TRUE(Covers({true, true, false, true}));
}

TEST(DcTestZoneBuffTest, LeavesOutTotemsStrangersTheDeadAndNonMinions)
{
    EXPECT_FALSE(Covers({true, true, true, true}));
    EXPECT_FALSE(Covers({false, true, false, true}));
    EXPECT_FALSE(Covers({true, true, false, false}));
    EXPECT_FALSE(Covers({true, false, false, true}));
    EXPECT_FALSE(Covers(OwnedUnit{}));
}

TEST(DcTestZoneBuffTest, TallyCountsMembersAndNamesEachPet)
{
    Tally tally;
    EXPECT_EQ(tally.Describe(), "0 time(s) to members and 0 to pets and guardians");

    tally.AddMember();
    tally.AddMember();
    tally.AddMinion("Wolf");
    tally.AddMinion("Army of the Dead Ghoul");
    tally.AddMinion("Wolf");
    EXPECT_EQ(tally.memberAdds, 2u);
    EXPECT_EQ(tally.minionAdds, 3u);
    EXPECT_EQ(tally.Describe(),
              "2 time(s) to members and 3 to pets and guardians (Army of the Dead Ghoul x1, Wolf x2)");
}

TEST(DcTestZoneBuffTest, CensusReadsBuffedOverPresent)
{
    EXPECT_EQ(DcTestZoneBuff::Describe(Census{25, 24, 7, 7}), "24/25 member(s), 7/7 pet(s) and guardian(s)");
    EXPECT_EQ(DcTestZoneBuff::Describe(Census{}), "0/0 member(s), 0/0 pet(s) and guardian(s)");
}
