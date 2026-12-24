/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include <array>

#include "TestRun/DcRosterGear.h"

using namespace DcRosterGear;

namespace
{
    using Slots = std::array<SlotItem, kSlotCount>;

    Slots Worn(std::uint32_t ilvl)
    {
        Slots s{};
        for (SlotItem& item : s)
        {
            item.present = true;
            item.ilvl = ilvl;
        }
        s[kSlotBody].ilvl = 1;
        s[kSlotTabard].ilvl = 1;
        return s;
    }
}

TEST(DcRosterGear, AverageSkipsShirtAndTabard)
{
    EXPECT_FLOAT_EQ(AverageItemLevel(Worn(226)), 226.f);
}

TEST(DcRosterGear, TwoHanderFillsTheEmptyOffHand)
{
    Slots s = Worn(226);
    s[kSlotMainHand] = {true, 232, true};
    s[kSlotOffHand] = {};
    EXPECT_NEAR(AverageItemLevel(s), (15.f * 226.f + 2.f * 232.f) / 17.f, 0.001f);

    s[kSlotMainHand].twoHand = false;
    EXPECT_NEAR(AverageItemLevel(s), (15.f * 226.f + 232.f) / 17.f, 0.001f);
}

TEST(DcRosterGear, EmptySlotsCountAsZero)
{
    EXPECT_FLOAT_EQ(AverageItemLevel(Slots{}), 0.f);
    Slots s = Worn(170);
    s[0] = {};
    EXPECT_NEAR(AverageItemLevel(s), 16.f * 170.f / 17.f, 0.001f);
}

TEST(DcRosterGear, SearchStartsAtTheTargetAndBisects)
{
    Search s = StartSearch(226);
    EXPECT_EQ(s.cap, 226u);
    EXPECT_EQ(s.lo, 216u);
    EXPECT_EQ(s.hi, 266u);

    EXPECT_TRUE(Feed(s, 221.f));  // the cap overshoots the average, go up
    EXPECT_FALSE(s.done);
    EXPECT_EQ(s.cap, 246u);
    EXPECT_FALSE(Feed(s, 240.f));
    EXPECT_EQ(s.cap, 236u);
    EXPECT_FALSE(Feed(s, 231.f));
    EXPECT_EQ(s.cap, 231u);
    EXPECT_TRUE(Feed(s, 226.5f));
    EXPECT_TRUE(s.done);
    EXPECT_EQ(s.probes, 4u);
    EXPECT_EQ(s.bestCap, 231u);
    EXPECT_TRUE(s.LastIsBest());
}

TEST(DcRosterGear, SearchKeepsTheClosestRoll)
{
    Search s = StartSearch(226, 1.0f, 3);
    EXPECT_TRUE(Feed(s, 224.f));
    EXPECT_FALSE(Feed(s, 235.f));
    EXPECT_FALSE(Feed(s, 230.f));
    EXPECT_TRUE(s.done);
    EXPECT_EQ(s.bestCap, 226u);
    EXPECT_FLOAT_EQ(s.bestAvg, 224.f);
    EXPECT_FALSE(s.LastIsBest());
}

TEST(DcRosterGear, SearchGoesDownWhenTheRollOvershoots)
{
    Search s = StartSearch(226);
    Feed(s, 240.f);
    EXPECT_EQ(s.hi, 225u);
    EXPECT_EQ(s.cap, 220u);
}

TEST(DcRosterGear, SearchStopsAtOnceInsideTheTolerance)
{
    Search s = StartSearch(245);
    EXPECT_TRUE(Feed(s, 244.2f));
    EXPECT_TRUE(s.done);
    EXPECT_EQ(s.probes, 1u);
    EXPECT_EQ(s.bestCap, 245u);
    EXPECT_FALSE(Feed(s, 245.f));
    EXPECT_EQ(s.probes, 1u);
}

TEST(DcRosterGear, SearchEndsWhenNoGearReachesTheTarget)
{
    Search s = StartSearch(300);
    float avg = 270.f;
    std::uint32_t feeds = 0;
    while (!s.done && feeds < 100)
    {
        Feed(s, avg);
        avg += 0.5f;
        ++feeds;
    }
    EXPECT_TRUE(s.done);
    EXPECT_LE(s.probes, kDefaultMaxProbes);
    EXPECT_TRUE(s.LastIsBest());
    EXPECT_GE(s.bestCap, 300u);
}

TEST(DcRosterGear, GearSourcesByName)
{
    EXPECT_EQ(GearSourceNames(), "icc, icc heroic, ruby sanctum, ruby sanctum heroic, emblem of frost, wrathful gladiator");
    EXPECT_EQ(FindGearSource("ICC heroic"), nullptr);
    EXPECT_EQ(FindGearSource("naxx"), nullptr);

    GearSource const* heroic = FindGearSource("icc heroic");
    ASSERT_NE(heroic, nullptr);
    EXPECT_FALSE(heroic->excluded[kRaid10Normal]);
    EXPECT_FALSE(heroic->excluded[kRaid25Normal]);
    EXPECT_TRUE(heroic->excluded[kRaid10Heroic]);
    EXPECT_TRUE(heroic->excluded[kRaid25Heroic]);
    EXPECT_EQ(heroic->map, 631u);
    EXPECT_EQ(heroic->bosses.size(), 9u);
    EXPECT_EQ(heroic->chests.size(), 4u);
    EXPECT_TRUE(heroic->items.empty());

    GearSource const* icc = FindGearSource("icc");
    ASSERT_NE(icc, nullptr);
    for (bool excluded : icc->excluded)
        EXPECT_TRUE(excluded);
    EXPECT_EQ(icc->map, heroic->map);
    EXPECT_EQ(icc->bosses, heroic->bosses);
    EXPECT_EQ(icc->chests, heroic->chests);
    EXPECT_EQ(icc->items, (std::vector<std::uint32_t>{49888}));

    GearSource const* rs = FindGearSource("ruby sanctum");
    ASSERT_NE(rs, nullptr);
    for (bool excluded : rs->excluded)
        EXPECT_TRUE(excluded);
    EXPECT_EQ(rs->map, 724u);
    EXPECT_EQ(rs->bosses.size(), 4u);

    GearSource const* rsHeroic = FindGearSource("ruby sanctum heroic");
    ASSERT_NE(rsHeroic, nullptr);
    EXPECT_FALSE(rsHeroic->excluded[kRaid10Normal]);
    EXPECT_FALSE(rsHeroic->excluded[kRaid25Normal]);
    EXPECT_TRUE(rsHeroic->excluded[kRaid10Heroic]);
    EXPECT_TRUE(rsHeroic->excluded[kRaid25Heroic]);
    EXPECT_EQ(rsHeroic->map, rs->map);
    EXPECT_EQ(rsHeroic->bosses, rs->bosses);

    GearSource const* frost = FindGearSource("emblem of frost");
    ASSERT_NE(frost, nullptr);
    EXPECT_EQ(frost->currencies, (std::vector<std::uint32_t>{49426}));
    EXPECT_TRUE(frost->bosses.empty());
    EXPECT_EQ(frost->map, 0u);

    GearSource const* pvp = FindGearSource("wrathful gladiator");
    ASSERT_NE(pvp, nullptr);
    EXPECT_EQ(pvp->namePrefix, "Wrathful Gladiator's ");
    EXPECT_TRUE(pvp->bosses.empty());
}

TEST(DcRosterGear, ReputationsByName)
{
    EXPECT_EQ(ReputationNames(), "ashen verdict");
    EXPECT_EQ(FindReputation("Ashen Verdict"), nullptr);
    Reputation const* ashen = FindReputation("ashen verdict");
    ASSERT_NE(ashen, nullptr);
    EXPECT_EQ(ashen->faction, 1156u);
}

TEST(DcRosterGear, GearSourceChestsDifferPerDifficulty)
{
    for (GearSource const& source : GearSources())
        for (PerDifficulty const& chest : source.chests)
            for (std::size_t a = 0; a < kRaidDifficulties; ++a)
            {
                EXPECT_NE(chest[a], 0u) << source.name;
                for (std::size_t b = a + 1; b < kRaidDifficulties; ++b)
                    EXPECT_NE(chest[a], chest[b]) << source.name;
            }
}
