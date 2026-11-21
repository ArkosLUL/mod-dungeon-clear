/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include <array>
#include <optional>
#include <string>

#include "TestRun/DcTestDifficulty.h"

using DcTestDifficulty::Label;
using DcTestDifficulty::Parse;
using DcTestDifficulty::Raid;
using DcTestDifficulty::Resolve;
using DcTestDifficulty::Resolved;

namespace
{
    // MapDifficulty rows of the maps the cases stand for, indexed by Raid.
    constexpr std::array<bool, 4> kUlduar{true, true, false, false};
    constexpr std::array<bool, 4> kCrusader{true, true, true, true};
    constexpr std::array<bool, 4> kKarazhan{true, false, false, false};
    constexpr std::array<bool, 4> kNone{};
}

TEST(DcTestDifficultyTest, ValuesAreTheCoreRaidDifficulties)
{
    // RAID_DIFFICULTY_10MAN_NORMAL 0, 25MAN_NORMAL 1, 10MAN_HEROIC 2, 25MAN_HEROIC 3.
    static_assert(DcTestDifficulty::Value(Raid::Normal10) == 0);
    static_assert(DcTestDifficulty::Value(Raid::Normal25) == 1);
    static_assert(DcTestDifficulty::Value(Raid::Heroic10) == 2);
    static_assert(DcTestDifficulty::Value(Raid::Heroic25) == 3);
    static_assert(DcTestDifficulty::IsHeroic(Raid::Heroic10) && DcTestDifficulty::IsHeroic(Raid::Heroic25));
    static_assert(!DcTestDifficulty::IsHeroic(Raid::Normal10) && !DcTestDifficulty::IsHeroic(Raid::Normal25));
    EXPECT_EQ(DcTestDifficulty::NominalSize(Raid::Normal10), 10u);
    EXPECT_EQ(DcTestDifficulty::NominalSize(Raid::Heroic25), 25u);
}

TEST(DcTestDifficultyTest, ParseTakesTheFourTokensInAnyCase)
{
    EXPECT_EQ(Parse("10n"), Raid::Normal10);
    EXPECT_EQ(Parse("10h"), Raid::Heroic10);
    EXPECT_EQ(Parse("25n"), Raid::Normal25);
    EXPECT_EQ(Parse("25H"), Raid::Heroic25);
    for (Raid d : {Raid::Normal10, Raid::Normal25, Raid::Heroic10, Raid::Heroic25})
        EXPECT_EQ(Parse(DcTestDifficulty::Token(d)), d) << DcTestDifficulty::Token(d);

    EXPECT_EQ(Parse(""), std::nullopt);
    EXPECT_EQ(Parse("25"), std::nullopt);
    EXPECT_EQ(Parse("heroic"), std::nullopt);
    EXPECT_EQ(Parse("40n"), std::nullopt);
    EXPECT_EQ(Parse("25n "), std::nullopt);
}

TEST(DcTestDifficultyTest, RaidRunsTakeOnlyWhatTheMapOffers)
{
    Resolved r = Resolve("totc", /*raidMap*/ true, false, false, Raid::Heroic25, kCrusader);
    EXPECT_EQ(r.err, "");
    EXPECT_EQ(r.value, 3);
    EXPECT_TRUE(r.heroic);

    r = Resolve("uld", true, false, false, Raid::Normal25, kUlduar);
    EXPECT_EQ(r.err, "");
    EXPECT_EQ(r.value, 1);
    EXPECT_FALSE(r.heroic);

    // Ulduar has no heroic MapDifficulty; the refusal names what it does have.
    r = Resolve("uld", true, false, false, Raid::Heroic10, kUlduar);
    EXPECT_NE(r.err.find("no 10h"), std::string::npos) << r.err;
    EXPECT_NE(r.err.find("10n, 25n"), std::string::npos) << r.err;

    EXPECT_NE(Resolve("kara", true, false, false, Raid::Normal25, kKarazhan).err, "");
}

TEST(DcTestDifficultyTest, RaidWithoutDiffRunsDifficultyZeroUnchecked)
{
    // Every raid run before diff= existed: difficulty 0, never refused for it.
    Resolved const r = Resolve("mc", true, false, false, std::nullopt, kNone);
    EXPECT_EQ(r.err, "");
    EXPECT_EQ(r.value, 0);
    EXPECT_FALSE(r.heroic);
}

TEST(DcTestDifficultyTest, HeroicKeywordIsFiveManOnly)
{
    Resolved r = Resolve("uk", /*raidMap*/ false, /*rowHeroic*/ true, /*heroic*/ true, std::nullopt, kNone);
    EXPECT_EQ(r.err, "");
    EXPECT_EQ(r.value, 1);  // DUNGEON_DIFFICULTY_HEROIC
    EXPECT_TRUE(r.heroic);

    r = Resolve("uk", false, true, false, std::nullopt, kNone);
    EXPECT_EQ(r.err, "");
    EXPECT_EQ(r.value, 0);
    EXPECT_FALSE(r.heroic);

    EXPECT_NE(Resolve("rfc", false, /*rowHeroic*/ false, true, std::nullopt, kNone).err, "");
    // On a raid the keyword points at diff= instead of guessing a size.
    std::string const crusader = Resolve("totc", true, false, true, std::nullopt, kCrusader).err;
    EXPECT_NE(crusader.find("diff="), std::string::npos) << crusader;
    EXPECT_NE(crusader.find("10h, 25h"), std::string::npos) << crusader;
    EXPECT_NE(Resolve("totc", true, false, true, Raid::Heroic25, kCrusader).err, "");
    // A raid with no heroic difficulty says so rather than suggest one it lacks.
    std::string const ulduar = Resolve("uld", true, false, true, std::nullopt, kUlduar).err;
    EXPECT_NE(ulduar.find("no heroic mode"), std::string::npos) << ulduar;
    EXPECT_EQ(ulduar.find("diff=10h"), std::string::npos) << ulduar;
    EXPECT_NE(ulduar.find("10n, 25n"), std::string::npos) << ulduar;
}

TEST(DcTestDifficultyTest, DiffOnAFiveManIsRefused)
{
    Resolved const r = Resolve("uk", false, true, false, Raid::Normal10, kNone);
    EXPECT_NE(r.err.find("5-man"), std::string::npos) << r.err;
}

TEST(DcTestDifficultyTest, DefaultSizeFillsANamedDifficulty)
{
    // size= always wins.
    EXPECT_EQ(DcTestDifficulty::DefaultSize(20, Raid::Normal25, 25, 40), 20u);
    // A named difficulty fills its cap.
    EXPECT_EQ(DcTestDifficulty::DefaultSize(0, Raid::Normal25, 25, 40), 25u);
    EXPECT_EQ(DcTestDifficulty::DefaultSize(0, Raid::Heroic10, 10, 40), 10u);
    // Unknown cap: the nominal size; never past the module's own ceiling.
    EXPECT_EQ(DcTestDifficulty::DefaultSize(0, Raid::Heroic25, 0, 40), 25u);
    EXPECT_EQ(DcTestDifficulty::DefaultSize(0, Raid::Normal10, 40, 40), 40u);
    EXPECT_EQ(DcTestDifficulty::DefaultSize(0, Raid::Normal25, 25, 20), 20u);
    // No diff=: 0 stays 0, the classic 5-man comp.
    EXPECT_EQ(DcTestDifficulty::DefaultSize(0, std::nullopt, 40, 40), 0u);
}

TEST(DcTestDifficultyTest, StatusLabel)
{
    EXPECT_EQ(Label(false, std::nullopt), "");
    EXPECT_EQ(Label(true, std::nullopt), " (heroic)");
    EXPECT_EQ(Label(false, Raid::Normal25), " (25n)");
    EXPECT_EQ(Label(false, Raid::Heroic10), " (10h)");
}
