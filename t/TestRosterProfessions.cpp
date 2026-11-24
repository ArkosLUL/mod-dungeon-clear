/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include <set>
#include <string>

#include "TestRun/DcRosterProfessions.h"

using namespace DcRosterProfessions;

namespace
{
    Specialization const& SpecFor(std::uint16_t skill, std::uint32_t prerequisite = 0)
    {
        for (Specialization const& s : Specializations())
            if (s.skill == skill && s.prerequisiteSpell == prerequisite)
                return s;
        ADD_FAILURE() << "no specialization for skill " << skill;
        return Specializations().front();
    }

    auto Knows(std::set<std::uint32_t> spells)
    {
        return [spells](std::uint32_t spell) { return spells.count(spell) > 0; };
    }
}

TEST(DcRosterProfessions, ElevenPrimaryProfessions)
{
    std::set<std::uint16_t> skills;
    std::set<std::uint32_t> firstRanks;
    for (Profession const& p : kPrimary)
    {
        skills.insert(p.skill);
        firstRanks.insert(p.firstRankSpell);
        EXPECT_TRUE(IsPrimary(p.skill)) << p.name;
    }
    EXPECT_EQ(skills.size(), 11u);
    EXPECT_EQ(firstRanks.size(), 11u);

    std::uint16_t const cooking = 185, firstAid = 129, fishing = 356;
    EXPECT_FALSE(IsPrimary(cooking));
    EXPECT_FALSE(IsPrimary(firstAid));
    EXPECT_FALSE(IsPrimary(fishing));
    EXPECT_FALSE(IsPrimary(0));
}

TEST(DcRosterProfessions, TargetIsTheExpansionCapScaledByLevel)
{
    EXPECT_EQ(TargetSkill(80, 2), 450u);
    EXPECT_EQ(TargetSkill(70, 2), 393u);
    EXPECT_EQ(TargetSkill(55, 2), 309u);
    EXPECT_EQ(TargetSkill(70, 1), 375u);
    EXPECT_EQ(TargetSkill(60, 0), 300u);
    EXPECT_EQ(TargetSkill(83, 2), 450u);
    EXPECT_EQ(TargetSkill(80, 7), 450u);
}

TEST(DcRosterProfessions, RanksCoverTheTarget)
{
    EXPECT_EQ(RanksFor(450), 6u);
    EXPECT_EQ(RanksFor(393), 6u);
    EXPECT_EQ(RanksFor(375), 5u);
    EXPECT_EQ(RanksFor(76), 2u);
    EXPECT_EQ(RanksFor(75), 1u);
    EXPECT_EQ(RanksFor(1), 1u);
    EXPECT_EQ(RanksFor(0), 0u);
    EXPECT_EQ(RanksFor(999), 6u);
}

TEST(DcRosterProfessions, SpecializationsSpreadOverMembersAndKeepAnExistingOne)
{
    Specialization const& alchemy = SpecFor(171);
    ASSERT_EQ(alchemy.choices.size(), 3u);
    auto const none = Knows({});

    Choice const* first = ToLearn(alchemy, none, 450, 80, 0);
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first->spell, 28672u);
    EXPECT_EQ(ToLearn(alchemy, none, 450, 80, 1)->spell, 28677u);
    EXPECT_EQ(ToLearn(alchemy, none, 450, 80, 2)->spell, 28675u);
    EXPECT_EQ(ToLearn(alchemy, none, 450, 80, 3)->spell, 28672u);

    EXPECT_EQ(ToLearn(alchemy, Knows({28675}), 450, 80, 0), nullptr);

    EXPECT_EQ(ToLearn(alchemy, none, 324, 80, 0), nullptr);
    EXPECT_EQ(ToLearn(alchemy, none, 450, 67, 0), nullptr);
    EXPECT_NE(ToLearn(alchemy, none, 325, 68, 0), nullptr);
}

TEST(DcRosterProfessions, WeaponMasteryNeedsWeaponsmith)
{
    Specialization const& smith = SpecFor(164);
    Specialization const& mastery = SpecFor(164, 9787);
    auto const none = Knows({});

    EXPECT_EQ(ToLearn(smith, none, 450, 80, 0)->name, std::string("Armorsmith"));
    EXPECT_EQ(ToLearn(smith, none, 450, 80, 1)->name, std::string("Weaponsmith"));

    EXPECT_EQ(ToLearn(mastery, none, 450, 80, 1), nullptr);
    EXPECT_EQ(ToLearn(mastery, Knows({9788}), 450, 80, 1), nullptr);
    Choice const* axe = ToLearn(mastery, Knows({9787}), 450, 80, 1);
    ASSERT_NE(axe, nullptr);
    EXPECT_EQ(axe->spell, 17041u);
    EXPECT_EQ(ToLearn(mastery, Knows({9787, 17040}), 450, 80, 1), nullptr);
}

TEST(DcRosterProfessions, EveryProfessionWithASpecializationHasOne)
{
    std::set<std::uint16_t> withSpec;
    for (Specialization const& s : Specializations())
    {
        EXPECT_TRUE(IsPrimary(s.skill));
        EXPECT_FALSE(s.choices.empty());
        withSpec.insert(s.skill);
    }
    EXPECT_EQ(withSpec, (std::set<std::uint16_t>{164, 165, 171, 197, 202}));
}

TEST(DcRosterProfessions, ReportNamesWhatChanged)
{
    Outcome o;
    o.index = 4;
    o.name = "Uldxae";
    o.target = 450;
    o.professions = 11;
    o.atTargetBefore = 0;
    o.atTargetAfter = 11;
    o.spellsLearned = 2104;
    o.specializations = {"Potion Master", "Goblin Engineer"};
    o.perks = {"Lifeblood 6", "Toughness 6", "Master of Anatomy 6", "Mixology"};
    o.mixology = true;
    o.enchantsBefore = 0;
    o.enchantsAfter = 7;
    EXPECT_TRUE(Complete(o));
    EXPECT_EQ(Describe(o),
              "#5 Uldxae: professions 0 -> 11 of 11 at 450, 2104 spells learned; specializations Potion Master, "
              "Goblin Engineer; perks Lifeblood 6, Toughness 6, Master of Anatomy 6, Mixology; profession enchants "
              "and gems 0 -> 7");

    Outcome again = o;
    again.atTargetBefore = 11;
    again.spellsLearned = 0;
    again.specializations.clear();
    again.enchantsBefore = 7;
    EXPECT_TRUE(Complete(again));
    EXPECT_EQ(Describe(again),
              "#5 Uldxae: professions 11 of 11 at 450, 0 spells learned; perks Lifeblood 6, Toughness 6, Master of "
              "Anatomy 6, Mixology; profession enchants and gems 7");

    Outcome oneShort = o;
    oneShort.atTargetAfter = 10;
    EXPECT_FALSE(Complete(oneShort));

    Outcome noPerk = o;
    noPerk.perksMissing = 1;
    EXPECT_FALSE(Complete(noPerk));
    EXPECT_NE(Describe(noPerk).find("1 perk(s) missing"), std::string::npos) << Describe(noPerk);

    Outcome noMixology = o;
    noMixology.mixology = false;
    noMixology.perks.pop_back();
    EXPECT_FALSE(Complete(noMixology));
    EXPECT_NE(Describe(noMixology).find("no Mixology"), std::string::npos) << Describe(noMixology);

    Outcome const unset;
    EXPECT_FALSE(Complete(unset));
}
