/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include <string>
#include <utility>
#include <vector>

#include "TestRun/DcRosterPick.h"

using namespace DcRosterPick;

namespace
{
    constexpr std::uint8_t kWarrior = 1, kPaladin = 2, kHunter = 3, kRogue = 4, kPriest = 5, kDeathKnight = 6,
                           kShaman = 7, kMage = 8, kWarlock = 9, kDruid = 11;

    Member M(char const* name, std::uint8_t cls, char const* spec, Role role)
    {
        Member m;
        m.name = name;
        m.classId = cls;
        m.spec = spec;
        m.role = role;
        return m;
    }

    // template order, the shape a raid pool has: tanks and healers first
    std::vector<Member> Pool()
    {
        return {
            M("Prot", kPaladin, "prot pve", Role::Tank),          // 0
            M("Blood", kDeathKnight, "blood pve", Role::Tank),    // 1
            M("Holy", kPaladin, "holy pve", Role::Heal),          // 2
            M("Disc", kPriest, "disc pve", Role::Heal),           // 3
            M("Resto", kShaman, "resto pve", Role::Heal),         // 4
            M("Hunt", kHunter, "mm pve", Role::Dps),              // 5
            M("Rog", kRogue, "combat pve", Role::Dps),            // 6
            M("Shadow", kPriest, "shadow pve", Role::Dps),        // 7
            M("Mage", kMage, "arcane pve", Role::Dps),            // 8
            M("Unholy", kDeathKnight, "unholy pve", Role::Dps),   // 9
            M("Lock", kWarlock, "affli pve", Role::Dps),          // 10
            M("Fury", kWarrior, "fury pve", Role::Dps),           // 11
            M("Bear", kDruid, "bear pve", Role::Tank),            // 12
            M("Tree", kDruid, "resto pve", Role::Heal),           // 13
        };
    }

    Comp C(std::uint32_t tanks, std::uint32_t healers, std::vector<Need> needs = {})
    {
        Comp c;
        c.tanks = tanks;
        c.healers = healers;
        c.needs = std::move(needs);
        return c;
    }

    std::vector<std::size_t> Picked(Result const& r)
    {
        EXPECT_TRUE(r.ok) << r.err;
        return r.picked;
    }
}

TEST(DcRosterPick, RoleTokens)
{
    EXPECT_STREQ(RoleToken(Role::Tank), "tank");
    EXPECT_STREQ(RoleToken(Role::Heal), "heal");
    EXPECT_STREQ(RoleToken(Role::Dps), "dps");
    EXPECT_EQ(ParseRole("heal"), Role::Heal);
    EXPECT_FALSE(ParseRole("").has_value());
    EXPECT_FALSE(ParseRole("healer").has_value());
}

TEST(DcRosterPick, FillsRolesInTemplateOrderTanksFirst)
{
    std::vector<std::size_t> const got = Picked(Pick(Pool(), C(2, 2), 10));
    EXPECT_EQ(got, (std::vector<std::size_t>{0, 1, 2, 3, 5, 6, 7, 8, 9, 10}));
}

TEST(DcRosterPick, SameInputSameMembers)
{
    Comp const comp = C(2, 3, {NeedClass(kHunter, 1)});
    EXPECT_EQ(Picked(Pick(Pool(), comp, 10)), Picked(Pick(Pool(), comp, 10)));
}

TEST(DcRosterPick, NeedsPullInMembersPastTheDefaultCut)
{
    // a druid of any role: the bear is the third tank, so the comp needs 3 tanks
    std::vector<std::size_t> const got = Picked(Pick(Pool(), C(3, 2, {NeedClass(kDruid, 1)}), 10));
    EXPECT_EQ(got, (std::vector<std::size_t>{0, 1, 12, 2, 3, 5, 6, 7, 8, 9}));

    // the resto druid instead of the third healer in line
    std::vector<std::size_t> const tree = Picked(Pick(Pool(), C(2, 3, {NeedSpec(kDruid, "Resto PvE")}), 10));
    EXPECT_EQ(tree, (std::vector<std::size_t>{0, 1, 2, 3, 13, 5, 6, 7, 8, 9}));
}

TEST(DcRosterPick, ClassNeedCountsEveryRole)
{
    // both death knights: the blood one tanks, the unholy one is a dps
    std::vector<std::size_t> const got = Picked(Pick(Pool(), C(2, 2, {NeedClass(kDeathKnight, 2)}), 6));
    EXPECT_EQ(got, (std::vector<std::size_t>{0, 1, 2, 3, 5, 9}));
}

TEST(DcRosterPick, RoleLimitedNeed)
{
    // a dps death knight, the blood tank doesn't count
    std::vector<std::size_t> const got =
        Picked(Pick(Pool(), C(1, 1, {NeedClass(kDeathKnight, 1, Role::Dps)}), 4));
    EXPECT_EQ(got, (std::vector<std::size_t>{0, 2, 5, 9}));
}

TEST(DcRosterPick, MainTankGoesFirst)
{
    Comp comp = C(2, 2);
    comp.mainTank = {NeedClass(kDeathKnight, 1)};
    std::vector<std::size_t> const got = Picked(Pick(Pool(), comp, 10));
    ASSERT_FALSE(got.empty());
    EXPECT_EQ(got[0], 1u);
    EXPECT_EQ(got[1], 0u);

    comp.mainTank = {NeedClass(kWarrior, 1)};  // the fury warrior is no tank
    Result const none = Pick(Pool(), comp, 10);
    EXPECT_FALSE(none.ok);
    EXPECT_NE(none.err.find("main tank"), std::string::npos) << none.err;

    // a pool without the first choice falls through to the next one that has a tank
    comp.mainTank = {NeedClass(kWarrior, 1), NeedClass(kDeathKnight, 1)};
    std::vector<std::size_t> const fallback = Picked(Pick(Pool(), comp, 10));
    ASSERT_FALSE(fallback.empty());
    EXPECT_EQ(fallback[0], 1u);
}

TEST(DcRosterPick, UnusableMembersAreSkipped)
{
    std::vector<Member> pool = Pool();
    pool[0].usable = false;
    std::vector<std::size_t> const got = Picked(Pick(pool, C(2, 2), 10));
    EXPECT_EQ(got[0], 1u);
    EXPECT_EQ(got[1], 12u);
}

TEST(DcRosterPick, RefusesWhatThePoolCannotField)
{
    Result const tanks = Pick(Pool(), C(4, 2), 10);
    EXPECT_FALSE(tanks.ok);
    EXPECT_NE(tanks.err.find("4 tanks"), std::string::npos) << tanks.err;
    EXPECT_NE(tanks.err.find("has 3"), std::string::npos) << tanks.err;
    EXPECT_TRUE(tanks.picked.empty());

    Result const mages = Pick(Pool(), C(2, 2, {NeedClass(kMage, 2)}), 10);
    EXPECT_FALSE(mages.ok);
    EXPECT_NE(mages.err.find("mage"), std::string::npos) << mages.err;
    EXPECT_NE(mages.err.find("has 1"), std::string::npos) << mages.err;

    Result const big = Pick(Pool(), C(2, 2), 25);
    EXPECT_FALSE(big.ok);
    EXPECT_NE(big.err.find("dps"), std::string::npos) << big.err;
}

TEST(DcRosterPick, NeedBlockedByRoleSlotsSaysSo)
{
    // the priest takes the only healer slot, so the holy paladin can't be the second paladin
    Result const r = Pick(Pool(), C(1, 1, {Need{kPriest, "", Role::Heal, 1}, NeedClass(kPaladin, 2)}), 5);
    EXPECT_FALSE(r.ok);
    EXPECT_NE(r.err.find("can give only"), std::string::npos) << r.err;
}

TEST(DcRosterPick, ValidateComp)
{
    EXPECT_EQ(ValidateComp(C(2, 3), 10), "");
    EXPECT_NE(ValidateComp(C(6, 5), 10), "");
    EXPECT_NE(ValidateComp(C(2, 3, {NeedClass(kMage, 0)}), 10), "");
    EXPECT_NE(ValidateComp(C(2, 3, {NeedClass(kDeathKnight, 3, Role::Tank)}), 10), "");
    EXPECT_NE(ValidateComp(C(2, 3, {NeedClass(10, 1)}), 10), "");  // no class 10
    Comp noTanks = C(0, 3);
    noTanks.mainTank = {NeedClass(kPaladin, 1)};
    EXPECT_NE(ValidateComp(noTanks, 10), "");
    EXPECT_NE(ValidateComp(C(1, 1), 0), "");
}

TEST(DcRosterPick, CompPerSizeAndTheDefault)
{
    std::vector<SizedComp> const comps = {{10, C(2, 3)}, {25, C(3, 5, {NeedClass(kDeathKnight, 2)})}};
    ASSERT_NE(CompFor(comps, 25), nullptr);
    EXPECT_EQ(CompFor(comps, 25)->tanks, 3u);
    EXPECT_EQ(CompFor(comps, 10)->healers, 3u);
    EXPECT_EQ(CompFor(comps, 5), nullptr);
    EXPECT_EQ(CompFor(comps, 25, true)->tanks, 3u);

    std::vector<SizedComp> const both = {{10, C(2, 3)}, {25, C(3, 6), true}, {25, C(2, 5)}};
    EXPECT_EQ(CompFor(both, 25)->healers, 5u);
    EXPECT_EQ(CompFor(both, 25, true)->healers, 6u);
    EXPECT_EQ(CompFor(both, 10, true)->healers, 3u);
    std::vector<SizedComp> const heroicOnly = {{25, C(3, 6), true}};
    EXPECT_EQ(CompFor(heroicOnly, 25), nullptr);

    Comp const d10 = DefaultComp(10);
    EXPECT_EQ(d10.tanks, 2u);
    EXPECT_EQ(d10.healers, 2u);
    Comp const d25 = DefaultComp(25);
    EXPECT_EQ(d25.tanks, 3u);
    EXPECT_EQ(d25.healers, 6u);
    EXPECT_TRUE(d25.needs.empty());
}

TEST(DcRosterPick, Describe)
{
    EXPECT_EQ(Describe(NeedClass(kDeathKnight, 2)), "2 deathknight");
    EXPECT_EQ(Describe(NeedSpec(kPriest, "shadow pve")), "1 priest shadow pve");
    EXPECT_EQ(Describe(NeedClass(kDeathKnight, 1, Role::Dps)), "1 deathknight dps");
}
