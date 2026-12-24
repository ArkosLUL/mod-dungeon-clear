/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "TestRun/DcTestDungeonRegistry.h"

using DcTestDungeonRegistry::All;
using DcTestDungeonRegistry::Find;
using DcTestDungeonRegistry::RaidSizeMax;
using DcTestDungeonRegistry::RaidSizePresets;
using DcTestDungeonRegistry::Row;
using DcTestDungeonRegistry::SizeFits;

TEST(DcTestDungeonRegistryTest, TokensAreUnique)
{
    std::set<std::string> seen;
    for (Row const& row : All())
        EXPECT_TRUE(seen.insert(row.token).second) << "duplicate token: " << row.token;
}

TEST(DcTestDungeonRegistryTest, EveryRowIsPlausible)
{
    for (Row const& row : All())
    {
        EXPECT_NE(row.mapId, 0u) << row.token;
        EXPECT_GT(row.recommendedLevel, 0u) << row.token;
        EXPECT_LE(row.recommendedLevel, 80u) << row.token;
        EXPECT_STRNE(row.name, "") << row.token;
        // Entrance must be a real point, not a zero-initialized placeholder.
        EXPECT_TRUE(row.x != 0.f || row.y != 0.f) << row.token;
    }
}

TEST(DcTestDungeonRegistryTest, HeroicLevelMatchesTheExpansionCap)
{
    // heroicLevel is both the heroic default level AND the "heroic offered"
    // gate, and a heroic run is run at its expansion's cap: TBC rows carry 70,
    // WotLK rows 80. Classic dungeons have no heroic difficulty, so 0.
    std::set<std::uint32_t> const tbcMaps =
        {543, 542, 547, 546, 557, 558, 556, 560, 555, 545, 540, 269, 553, 554, 552, 585};
    std::set<std::uint32_t> const wotlkMaps =
        {574, 575, 576, 578, 595, 599, 600, 601, 602, 604, 608, 619, 632, 650, 658, 668};
    for (Row const& row : All())
    {
        if (tbcMaps.count(row.mapId))
            EXPECT_EQ(row.heroicLevel, 70u) << row.token;
        else if (wotlkMaps.count(row.mapId))
            EXPECT_EQ(row.heroicLevel, 80u) << row.token;
        else
            EXPECT_EQ(row.heroicLevel, 0u) << row.token;
    }
}

TEST(DcTestDungeonRegistryTest, FindByToken)
{
    Row const* row = Find("deadmines");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->mapId, 36u);
    EXPECT_STREQ(row->wing, "");
}

TEST(DcTestDungeonRegistryTest, FindByNumericMapId)
{
    Row const* row = Find("36");
    ASSERT_NE(row, nullptr);
    EXPECT_STREQ(row->token, "deadmines");
}

TEST(DcTestDungeonRegistryTest, GruulsLairIsATbcRaidRow)
{
    // The first non-classic raid: runs at the TBC cap with no heroic mode
    // (a raid's size is its difficulty), reachable by token and by map id.
    Row const* row = Find("gruul");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->mapId, 565u);
    EXPECT_EQ(row->recommendedLevel, 70u);
    EXPECT_EQ(row->heroicLevel, 0u);
    EXPECT_STREQ(row->wing, "");
    EXPECT_EQ(Find("565"), row);
}

TEST(DcTestDungeonRegistryTest, KarazhanIsATbcRaidRow)
{
    // The first 10-man-only raid: TBC cap, no heroic mode, reachable by token
    // and by map id, entering at the main gate (areatrigger 4131).
    Row const* row = Find("kara");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->mapId, 532u);
    EXPECT_EQ(row->recommendedLevel, 70u);
    EXPECT_EQ(row->heroicLevel, 0u);
    EXPECT_STREQ(row->wing, "");
    EXPECT_NEAR(row->x, -11100.0f, 0.01f);
    EXPECT_EQ(Find("532"), row);
}

TEST(DcTestDungeonRegistryTest, UlduarAndTrialOfTheCrusaderAreWrathRaidRows)
{
    // Entrances are areatrigger_teleport 5379 and 5503. Heroic comes from
    // diff=, so heroicLevel stays 0 as on every raid row.
    Row const* uld = Find("uld");
    ASSERT_NE(uld, nullptr);
    EXPECT_EQ(uld->mapId, 603u);
    EXPECT_EQ(uld->recommendedLevel, 80u);
    EXPECT_EQ(uld->heroicLevel, 0u);
    EXPECT_STREQ(uld->wing, "");
    EXPECT_NEAR(uld->x, -914.04f, 0.01f);
    EXPECT_NEAR(uld->y, -148.98f, 0.01f);
    EXPECT_FALSE(DcTestDungeonRegistry::IsScenario(*uld));
    EXPECT_EQ(Find("603"), uld);

    Row const* totc = Find("totc");
    ASSERT_NE(totc, nullptr);
    EXPECT_EQ(totc->mapId, 649u);
    EXPECT_EQ(totc->recommendedLevel, 80u);
    EXPECT_EQ(totc->heroicLevel, 0u);
    EXPECT_NEAR(totc->x, 563.61f, 0.01f);
    EXPECT_NEAR(totc->y, 80.68f, 0.01f);
    EXPECT_EQ(Find("649"), totc);

    // `toc` stays Trial of the Champion.
    ASSERT_NE(Find("toc"), nullptr);
    EXPECT_EQ(Find("toc")->mapId, 650u);
}

TEST(DcTestDungeonRegistryTest, SizeFitsHonoursTheMapCap)
{
    // 0 = the stores do not know the map: no cap.
    EXPECT_TRUE(SizeFits(40, 0));
    EXPECT_TRUE(SizeFits(10, 10));
    EXPECT_FALSE(SizeFits(11, 10));  // Karazhan refuses the 11th
    EXPECT_TRUE(SizeFits(25, 25));
    EXPECT_FALSE(SizeFits(26, 25));
}

TEST(DcTestDungeonRegistryTest, RaidSizeBoundsFollowTheMapCap)
{
    // Karazhan (10): the form offers no 25 preset and tops out at 10.
    EXPECT_EQ(RaidSizePresets(10), (std::vector<std::uint32_t>{10}));
    EXPECT_EQ(RaidSizeMax(10), 10u);
    // Gruul (25) and Molten Core (40) keep both presets.
    EXPECT_EQ(RaidSizePresets(25), (std::vector<std::uint32_t>{10, 25}));
    EXPECT_EQ(RaidSizeMax(25), 25u);
    EXPECT_EQ(RaidSizePresets(40), (std::vector<std::uint32_t>{10, 25}));
    EXPECT_EQ(RaidSizeMax(40), 40u);
    // Unknown map: the module's own 40 ceiling, both presets.
    EXPECT_EQ(RaidSizePresets(0), (std::vector<std::uint32_t>{10, 25}));
    EXPECT_EQ(RaidSizeMax(0), 40u);
}

TEST(DcTestDungeonRegistryTest, NumericLookupOnWingSplitMapIsRefused)
{
    // 429 = Dire Maul, three isolated wings; a bare mapId cannot pick one.
    EXPECT_EQ(Find("429"), nullptr);
    // 189 = Scarlet Monastery, four wings.
    EXPECT_EQ(Find("189"), nullptr);
    // 229 = Blackrock Spire, LBRS + UBRS.
    EXPECT_EQ(Find("229"), nullptr);
    // 230 = Blackrock Depths, Detention Block + Upper City.
    EXPECT_EQ(Find("230"), nullptr);
}

TEST(DcTestDungeonRegistryTest, BlackrockDepthsRowsAreItsWings)
{
    Row const* db = Find("brd-db");
    ASSERT_NE(db, nullptr);
    EXPECT_EQ(db->mapId, 230u);
    EXPECT_STREQ(db->wing, "Detention Block");

    Row const* uc = Find("brd-uc");
    ASSERT_NE(uc, nullptr);
    EXPECT_EQ(uc->mapId, 230u);
    EXPECT_STREQ(uc->wing, "Upper City");
    // Both wings enter at the one portal, as the dungeon finder sends them.
    EXPECT_TRUE(uc->x == db->x && uc->y == db->y);
}

TEST(DcTestDungeonRegistryTest, RetiredBrdTokenAliasesToTheDetentionBlock)
{
    EXPECT_STREQ(DcTestDungeonRegistry::AliasTarget("brd"), "brd-db");
    Row const* row = Find("brd");
    ASSERT_NE(row, nullptr);
    EXPECT_STREQ(row->token, "brd-db");
}

TEST(DcTestDungeonRegistryTest, BlackrockSpireRowsAreItsWings)
{
    Row const* lbrs = Find("lbrs");
    ASSERT_NE(lbrs, nullptr);
    EXPECT_EQ(lbrs->mapId, 229u);
    EXPECT_STREQ(lbrs->wing, "LBRS");
    EXPECT_EQ(lbrs->recommendedLevel, 58u);

    Row const* ubrs = Find("ubrs");
    ASSERT_NE(ubrs, nullptr);
    EXPECT_EQ(ubrs->mapId, 229u);
    EXPECT_STREQ(ubrs->wing, "UBRS");
    EXPECT_EQ(ubrs->recommendedLevel, 60u);
    // UBRS drops in the shared hall at the Dragonspine Door, not at the portal.
    EXPECT_FALSE(ubrs->x == lbrs->x && ubrs->y == lbrs->y);
}

TEST(DcTestDungeonRegistryTest, RetiredBrsTokenAliasesToLbrs)
{
    EXPECT_STREQ(DcTestDungeonRegistry::AliasTarget("brs"), "lbrs");
    EXPECT_EQ(DcTestDungeonRegistry::AliasTarget("lbrs"), nullptr);
    Row const* row = Find("brs");
    ASSERT_NE(row, nullptr);
    EXPECT_STREQ(row->token, "lbrs");

    // An alias whose target is not in the table resolves to nothing.
    std::vector<Row> const noLbrs = {
        { "deadmines", "The Deadmines", 36, -16.40f, -383.07f, 61.78f, 1.860f, 24, "" },
    };
    EXPECT_EQ(Find("brs", noLbrs), nullptr);

    // Every alias points at a real row and never shadows a live token.
    for (DcTestDungeonRegistry::Alias const& a : DcTestDungeonRegistry::Aliases())
    {
        EXPECT_NE(Find(a.to), nullptr) << a.from << " -> " << a.to;
        for (Row const& r : All())
            EXPECT_STRNE(r.token, a.from) << "alias '" << a.from << "' shadows a live row";
    }
}

TEST(DcTestDungeonRegistryTest, WingSplitMapsHaveWingTokens)
{
    // Dire Maul: three wing rows, each labelled.
    int dmRows = 0;
    for (Row const& row : All())
        if (row.mapId == 429)
        {
            ++dmRows;
            EXPECT_STRNE(row.wing, "") << row.token;
        }
    EXPECT_EQ(dmRows, 3);

    // Scarlet Monastery: four wing rows.
    int smRows = 0;
    for (Row const& row : All())
        if (row.mapId == 189)
        {
            ++smRows;
            EXPECT_STRNE(row.wing, "") << row.token;
        }
    EXPECT_EQ(smRows, 4);

    // Blackrock Spire: two wing rows.
    int brsRows = 0;
    for (Row const& row : All())
        if (row.mapId == 229)
        {
            ++brsRows;
            EXPECT_STRNE(row.wing, "") << row.token;
        }
    EXPECT_EQ(brsRows, 2);

    // Maraudon: the unlabelled whole-dungeon row plus its three dungeon-finder
    // wings — so, like the other split maps, the bare mapId is ambiguous.
    ASSERT_NE(Find("maraudon"), nullptr);
    EXPECT_STREQ(Find("maraudon")->wing, "");
    EXPECT_EQ(Find("349"), nullptr);
    int maraRows = 0;
    for (Row const& row : All())
        if (row.mapId == 349 && *row.wing)
            ++maraRows;
    EXPECT_EQ(maraRows, 3);
}

TEST(DcTestDungeonRegistryTest, UnknownLookupsReturnNull)
{
    EXPECT_EQ(Find(""), nullptr);
    EXPECT_EQ(Find("naxxramas"), nullptr);
    EXPECT_EQ(Find("0"), nullptr);
    EXPECT_EQ(Find("99999"), nullptr);
    EXPECT_EQ(Find("36x"), nullptr);
}

// ---- scenarios (Karazhan chess plan, T1) -----------------------------------------

namespace
{
    using DcTestDungeonRegistry::InstanceDataEquals;
    using DcTestDungeonRegistry::IsScenario;
    using DcTestDungeonRegistry::PredicateHolds;
    using DcTestDungeonRegistry::ScenarioSidecarFields;
    using DcTestDungeonRegistry::SuccessPredicate;
    using DcTestDungeonRegistry::ValidateScenario;

    // A test-only catalogue: one parent on map 532, a well-formed scenario of
    // it (the shape T2's kara-chess row will have), and a second map's row so
    // a cross-map parent can be refused. The scenario is spelled positionally
    // exactly as a real row in All() would be.
    std::vector<Row> ScenarioFixture()
    {
        return {
            { "kara", "Karazhan", 532, -11100.00f, -2003.98f, 49.89f, 0.577f, 70, "" },
            { "gruul", "Gruul's Lair", 565, 62.78f, 35.46f, -3.98f, 1.418f, 70, "" },
            { "kara-chess", "Karazhan: Chess", 532, -11109.8f, -1852.8f, 221.1f, 0.f, 70, "", 0,
              "kara", {22520}, InstanceDataEquals(8, 3), 60, 1800, 300 },
        };
    }

    Row ChessRow() { return ScenarioFixture()[2]; }
}

TEST(DcTestDungeonRegistryTest, EveryCatalogueScenarioValidates)
{
    // No live roster here (BossSpawnIndex needs the world DB), so this pins
    // the row shape; the harness re-validates against the live roster at start.
    for (Row const& row : All())
        EXPECT_EQ(ValidateScenario(row, All()), "") << row.token;
}

TEST(DcTestDungeonRegistryTest, WellFormedScenarioValidates)
{
    std::vector<Row> const rows = ScenarioFixture();
    std::vector<std::uint32_t> const roster = {15550, 15687, 16457, 22520, 15690};
    EXPECT_TRUE(IsScenario(rows[2]));
    EXPECT_FALSE(IsScenario(rows[0]));
    EXPECT_EQ(ValidateScenario(rows[2], rows), "");
    EXPECT_EQ(ValidateScenario(rows[2], rows, &roster), "");
}

TEST(DcTestDungeonRegistryTest, ScenarioFocusMustBeOnTheParentRoster)
{
    std::vector<Row> const rows = ScenarioFixture();
    std::vector<std::uint32_t> const roster = {15550, 15687};
    EXPECT_NE(ValidateScenario(rows[2], rows, &roster).find("22520"), std::string::npos);
}

TEST(DcTestDungeonRegistryTest, MalformedScenariosAreRefused)
{
    std::vector<Row> rows = ScenarioFixture();

    Row r = ChessRow();
    r.scenarioOf = "naxx";
    EXPECT_NE(ValidateScenario(r, rows), "");  // unknown parent

    r = ChessRow();
    r.scenarioOf = "gruul";
    EXPECT_NE(ValidateScenario(r, rows), "");  // parent on another map

    r = ChessRow();
    r.scenarioOf = "kara-chess";
    EXPECT_NE(ValidateScenario(r, rows), "");  // its own parent

    r = ChessRow();
    r.focusEntries.clear();
    EXPECT_NE(ValidateScenario(r, rows), "");  // nothing to focus on

    r = ChessRow();
    r.focusEntries = {22520, 22520};
    EXPECT_NE(ValidateScenario(r, rows), "");  // duplicate focus

    r = ChessRow();
    r.focusEntries = {0};
    EXPECT_NE(ValidateScenario(r, rows), "");

    r = ChessRow();
    r.success = InstanceDataEquals(0, 3);
    EXPECT_NE(ValidateScenario(r, rows), "");  // predicate names no data id

    r = ChessRow();
    r.success = SuccessPredicate{};
    EXPECT_NE(ValidateScenario(r, rows), "");  // grace without a predicate
    r.successGraceS = 0;
    EXPECT_EQ(ValidateScenario(r, rows), "");  // focus-only scenario is fine

    r = ChessRow();
    r.heroicLevel = 70;
    EXPECT_NE(ValidateScenario(r, rows), "");  // scenarios have no heroic

    // A scenario of a scenario.
    rows.push_back(ChessRow());
    rows.back().token = "kara-chess-2";
    rows.back().scenarioOf = "kara-chess";
    EXPECT_NE(ValidateScenario(rows.back(), rows), "");

    // Scenario knobs on a full-dungeon row.
    Row plain = rows[0];
    plain.focusEntries = {22520};
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

// ---- raid boss scenarios: preDone, start step, room clear --------------------------

namespace
{
    using DcTestDungeonRegistry::GossipStart;
    using DcTestDungeonRegistry::kRaidScenarioOverallTimeoutS;
    using DcTestDungeonRegistry::RoomClear;
    using DcTestDungeonRegistry::StartStep;
    using DcTestDungeonRegistry::StartStepName;

    // A boss row spelled positionally, all the way to the trailing fields.
    Row BossRow()
    {
        return { "kara-opera", "Karazhan: Opera", 532, -10890.0f, -1750.0f, 90.5f, 4.7f, 70, "", 0,
                 "kara", {16812}, DcTestDungeonRegistry::BossStateEquals(2, DcTestDungeonRegistry::kEncounterDone),
                 0, kRaidScenarioOverallTimeoutS, 0,
                 {0, 1}, GossipStart(16812, {{{7421, 0}, {7422, 0}}, {{7421, 1}}}), RoomClear::Off };
    }
}

TEST(DcTestDungeonRegistryTest, RaidBossScenarioValidates)
{
    std::vector<Row> const rows = ScenarioFixture();
    Row const boss = BossRow();
    EXPECT_EQ(ValidateScenario(boss, rows), "");
    EXPECT_EQ(boss.overallTimeoutS, 21600u);
    EXPECT_EQ(boss.preDone, (std::vector<std::uint32_t>{0, 1}));
    EXPECT_TRUE(boss.start.IsGossip());
    ASSERT_EQ(boss.start.chains.size(), 2u);
    EXPECT_EQ(boss.start.chains[0][1].menuId, 7422u);
    EXPECT_EQ(boss.clearRoomBeforeBoss, RoomClear::Off);

    // An aggro start is the default and needs nothing else.
    Row aggro = boss;
    aggro.start = StartStep{};
    EXPECT_EQ(ValidateScenario(aggro, rows), "");
}

TEST(DcTestDungeonRegistryTest, MalformedRaidBossScenariosAreRefused)
{
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.preDone = {2, 2};
    EXPECT_NE(ValidateScenario(r, rows), "");  // repeated preDone id

    r = BossRow();
    r.start.npcEntries.clear();
    EXPECT_NE(ValidateScenario(r, rows), "");  // gossip with nobody

    r = BossRow();
    r.start.npcEntries = {0};
    EXPECT_NE(ValidateScenario(r, rows), "");

    r = BossRow();
    r.start.npcEntries = {16812, 16812};
    EXPECT_NE(ValidateScenario(r, rows), "");

    r = BossRow();
    r.start.clickerAchievements = {3916, 3916};
    EXPECT_NE(ValidateScenario(r, rows), "");
    r.start.clickerAchievements = {0};
    EXPECT_NE(ValidateScenario(r, rows), "");

    r = BossRow();
    r.start.chains.clear();
    EXPECT_NE(ValidateScenario(r, rows), "");  // nothing to pick

    using Chain = std::vector<DcTestDungeonRegistry::GossipPick>;
    r = BossRow();
    r.start.chains = {Chain{}};
    EXPECT_NE(ValidateScenario(r, rows), "");  // empty chain

    r = BossRow();
    r.start.chains = {Chain{DcTestDungeonRegistry::GossipPick{0, 1}}};
    EXPECT_NE(ValidateScenario(r, rows), "");  // menu 0

    r = BossRow();
    r.success = InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(r, rows), "");  // a predicate row never runs its start step

    r = BossRow();
    r.start = StartStep{};
    r.start.npcEntries = {16812};
    EXPECT_NE(ValidateScenario(r, rows), "");  // an aggro start names no NPC

    r = BossRow();
    r.start = StartStep{};
    r.start.summonsFocus = true;
    EXPECT_NE(ValidateScenario(r, rows), "");  // an aggro start has nothing that brings the boss in

    r = BossRow();
    r.start = StartStep{};
    r.start.clickerAchievements = {3916};
    EXPECT_NE(ValidateScenario(r, rows), "");  // and nobody clicks

    // The new knobs belong to scenarios only.
    Row plain = rows[0];
    plain.preDone = {0};
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.start = GossipStart(16812, {{{7421, 0}}});
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.clearRoomBeforeBoss = RoomClear::Off;
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.start.summonsFocus = true;
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, AGossipStartTakesSeveralNpcsAndABossDonePredicate)
{
    std::vector<Row> const rows = ScenarioFixture();

    // one NPC entry per difficulty
    Row r = BossRow();
    r.start = GossipStart({16812, 16813}, {{{7421, 0}}, {{7500, 2}, {7422, 1}}});
    EXPECT_EQ(ValidateScenario(r, rows), "");
    EXPECT_EQ(r.start.npcEntries, (std::vector<std::uint32_t>{16812, 16813}));

    // the encounter's DONE is the focus kill, so the row still re-pulls; boss id 0 is real
    r.success = DcTestDungeonRegistry::BossStateEquals(0, DcTestDungeonRegistry::kEncounterDone);
    EXPECT_EQ(ValidateScenario(r, rows), "");

    // any other boss state is not a kill
    r.success = DcTestDungeonRegistry::BossStateEquals(0, 2);
    EXPECT_NE(ValidateScenario(r, rows), "");
}

TEST(DcTestDungeonRegistryTest, ASummonedFocusNeedsOneEntryOnTheRoster)
{
    std::vector<Row> const rows = ScenarioFixture();
    Row r = BossRow();
    r.focusEntries = {16812, 17535, 17603};
    std::vector<std::uint32_t> const roster = {15687, 16812};

    // without the flag every focus entry must be on the roster
    EXPECT_NE(ValidateScenario(r, rows, &roster).find("17535"), std::string::npos);

    r.start.summonsFocus = true;
    EXPECT_EQ(ValidateScenario(r, rows, &roster), "");

    std::vector<std::uint32_t> const none = {15687};
    EXPECT_NE(ValidateScenario(r, rows, &none), "");
}

TEST(DcTestDungeonRegistryTest, AScriptedGossipPickNamesNoMenu)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.start = GossipStart({16812, 16813}, {{R::ScriptedPick(0)}});
    EXPECT_EQ(ValidateScenario(r, rows), "");
    ASSERT_EQ(r.start.chains.size(), 1u);
    ASSERT_EQ(r.start.chains[0].size(), 1u);
    EXPECT_TRUE(r.start.chains[0][0].scripted);
    EXPECT_EQ(r.start.chains[0][0].menuId, 0u);
    EXPECT_EQ(r.start.chains[0][0].optionId, 0u);

    r.start = GossipStart(16812, {{{7421, 0}, R::ScriptedPick(2)}, {R::ScriptedPick(1), {7422, 0}}});
    EXPECT_EQ(ValidateScenario(r, rows), "");
    EXPECT_FALSE(r.start.chains[0][0].scripted);
    EXPECT_TRUE(r.start.chains[0][1].scripted);
    EXPECT_EQ(r.start.chains[0][1].optionId, 2u);

    Row bad = BossRow();
    bad.start = GossipStart(16812, {{R::GossipPick{7421, 0, true}}});
    EXPECT_NE(ValidateScenario(bad, rows).find("scripted"), std::string::npos);
    bad.start = GossipStart(16812, {{R::GossipPick{0, 0, false}}});
    EXPECT_NE(ValidateScenario(bad, rows).find("menu 0"), std::string::npos);
}

TEST(DcTestDungeonRegistryTest, RowCompsValidatePerSize)
{
    using DcRosterPick::Comp;
    using DcRosterPick::NeedClass;
    using DcRosterPick::SizedComp;

    std::vector<Row> const rows = ScenarioFixture();
    Comp c10;
    c10.tanks = 2;
    c10.healers = 3;
    Comp c25 = c10;
    c25.healers = 5;
    c25.needs = {NeedClass(6, 2)};

    Row boss = BossRow();
    boss.comps = {SizedComp{10, c10}, SizedComp{25, c25}};
    EXPECT_EQ(ValidateScenario(boss, rows), "");
    ASSERT_NE(DcRosterPick::CompFor(boss.comps, 25), nullptr);
    EXPECT_EQ(DcRosterPick::CompFor(boss.comps, 25)->needs.size(), 1u);

    // a comp is not a scenario-only knob
    Row plain = rows[0];
    plain.comps = boss.comps;
    EXPECT_EQ(ValidateScenario(plain, rows), "");

    Row r = boss;
    r.comps = {SizedComp{10, c10}, SizedComp{10, c10}};
    EXPECT_NE(ValidateScenario(r, rows), "");  // two comps for one size

    r = boss;
    r.comps = {SizedComp{10, c10}, SizedComp{10, c10, true}};
    EXPECT_EQ(ValidateScenario(r, rows), "");
    r.comps.push_back(SizedComp{10, c10, true});
    EXPECT_NE(ValidateScenario(r, rows).find("two heroic comps for size 10"), std::string::npos);

    r = boss;
    r.comps = {SizedComp{5, c25}};
    EXPECT_NE(ValidateScenario(r, rows), "");  // 2 tanks + 5 healers in 5 players

    r = boss;
    r.comps = {SizedComp{1, Comp{}}};
    EXPECT_NE(ValidateScenario(r, rows), "");  // below the smallest party
}

TEST(DcTestDungeonRegistryTest, PreDespawnAndAFirstPullWaitAreValidated)
{
    std::vector<Row> const rows = ScenarioFixture();
    Row r = BossRow();
    r.preDespawn = {34085, 34086};
    r.firstPullAfterS = 60;
    EXPECT_EQ(ValidateScenario(r, rows), "");

    r.preDespawn = {34085, 34085};
    EXPECT_NE(ValidateScenario(r, rows), "");
    r.preDespawn = {0};
    EXPECT_NE(ValidateScenario(r, rows), "");
    r.preDespawn = {16812};  // the focus itself
    EXPECT_NE(ValidateScenario(r, rows), "");

    // a row that never re-pulls has no first pull to hold
    r = BossRow();
    r.start = StartStep{};
    r.success = InstanceDataEquals(8, 3);
    EXPECT_EQ(ValidateScenario(r, rows), "");
    r.firstPullAfterS = 60;
    EXPECT_NE(ValidateScenario(r, rows).find("firstPullAfterS"), std::string::npos);

    Row plain = rows[0];
    plain.preDespawn = {34085};
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.firstPullAfterS = 60;
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, StartStepNames)
{
    EXPECT_STREQ(StartStepName(StartStep{}), "aggro");
    EXPECT_STREQ(StartStepName(GossipStart(16812, {{{7421, 0}}})), "gossip");
    EXPECT_STREQ(StartStepName(DcTestDungeonRegistry::ObjectStart({194739})), "object");
}

TEST(DcTestDungeonRegistryTest, NumericLookupIgnoresScenarios)
{
    std::vector<Row> const rows = ScenarioFixture();
    // 532 has the parent AND a scenario; the number still means the parent.
    Row const* hit = Find("532", rows);
    ASSERT_NE(hit, nullptr);
    EXPECT_STREQ(hit->token, "kara");
    // The scenario is reachable by its token.
    Row const* chess = Find("kara-chess", rows);
    ASSERT_NE(chess, nullptr);
    EXPECT_TRUE(IsScenario(*chess));

    // A map whose only row is a scenario has no numeric match at all.
    std::vector<Row> const orphan = {rows[2]};
    EXPECT_EQ(Find("532", orphan), nullptr);
    EXPECT_NE(Find("kara-chess", orphan), nullptr);
}

TEST(DcTestDungeonRegistryTest, InstanceDataPredicate)
{
    SuccessPredicate const p = InstanceDataEquals(8, 3);
    EXPECT_TRUE(p.IsSet());
    EXPECT_TRUE(PredicateHolds(p, 3));
    EXPECT_FALSE(PredicateHolds(p, 1));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(p), "instanceData(8)==3");

    // An unset predicate never holds — it means "wait for all-cleared".
    SuccessPredicate const none;
    EXPECT_FALSE(none.IsSet());
    EXPECT_FALSE(PredicateHolds(none, 0));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(none), "");
}

TEST(DcTestDungeonRegistryTest, BossStatePredicateAndWhatCountsAsAKill)
{
    using DcTestDungeonRegistry::BossStateEquals;
    using DcTestDungeonRegistry::kEncounterDone;
    using DcTestDungeonRegistry::ReadsBossState;
    using DcTestDungeonRegistry::SuccessIsKill;

    SuccessPredicate const done = BossStateEquals(0, kEncounterDone);
    EXPECT_TRUE(done.IsSet());
    EXPECT_TRUE(ReadsBossState(done));
    EXPECT_TRUE(PredicateHolds(done, 3));
    EXPECT_FALSE(PredicateHolds(done, 2));  // FAIL, a wipe
    EXPECT_FALSE(PredicateHolds(done, 1));  // IN_PROGRESS
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(done), "bossState(0)==3");

    EXPECT_FALSE(SuccessIsKill(SuccessPredicate{}));  // all-cleared needs DC running
    EXPECT_TRUE(SuccessIsKill(done));
    EXPECT_FALSE(SuccessIsKill(BossStateEquals(0, 2)));
    EXPECT_FALSE(SuccessIsKill(InstanceDataEquals(8, 3)));  // chess
    EXPECT_FALSE(ReadsBossState(InstanceDataEquals(8, 3)));
}

TEST(DcTestDungeonRegistryTest, XtDeconstructorScenarioRow)
{
    Row const* row = Find("uld-xt002");
    ASSERT_NE(row, nullptr);
    EXPECT_STREQ(row->scenarioOf, "uld");
    EXPECT_EQ(row->mapId, 603u);
    EXPECT_NEAR(row->x, 815.0f, 0.01f);
    EXPECT_NEAR(row->y, -10.0f, 0.01f);
    EXPECT_NEAR(row->z, 409.803f, 0.01f);
    EXPECT_EQ(row->focusEntries, (std::vector<std::uint32_t>{33293}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(row->success), "bossState(3)==3");
    EXPECT_TRUE(DcTestDungeonRegistry::SuccessIsKill(row->success));
    EXPECT_FALSE(row->start.IsGossip());
    EXPECT_EQ(row->overallTimeoutS, DcTestDungeonRegistry::kRaidScenarioOverallTimeoutS);
    EXPECT_EQ(row->clearRoomBeforeBoss, DcTestDungeonRegistry::RoomClear::Off);
    EXPECT_EQ(row->preDespawn, (std::vector<std::uint32_t>{34267, 34269, 34271, 34273}));

    DcRosterPick::Comp const* c25 = DcRosterPick::CompFor(row->comps, 25);
    DcRosterPick::Comp const* c10 = DcRosterPick::CompFor(row->comps, 10);
    ASSERT_NE(c25, nullptr);
    ASSERT_NE(c10, nullptr);
    EXPECT_EQ(c25->tanks, 2u);
    EXPECT_EQ(c25->healers, 4u);
    EXPECT_TRUE(c25->needs.empty());
    EXPECT_EQ(c10->tanks, 2u);
    EXPECT_EQ(c10->healers, 2u);
    EXPECT_TRUE(c10->needs.empty());
}

TEST(DcTestDungeonRegistryTest, NorthrendBeastsScenarioRow)
{
    Row const* row = Find("totc-beasts");
    ASSERT_NE(row, nullptr);
    EXPECT_STREQ(row->scenarioOf, "totc");
    EXPECT_EQ(row->mapId, 649u);
    // Barrett's spot, north of the portcullis
    EXPECT_NEAR(row->x, 559.1528f, 0.01f);
    EXPECT_NEAR(row->y, 90.55729f, 0.01f);
    EXPECT_GT(row->y, 78.2f);
    EXPECT_EQ(row->focusEntries, (std::vector<std::uint32_t>{34796, 34799, 35144, 34797}));

    EXPECT_TRUE(DcTestDungeonRegistry::ReadsBossState(row->success));
    EXPECT_EQ(row->success.dataId, 0u);
    EXPECT_TRUE(DcTestDungeonRegistry::SuccessIsKill(row->success));
    EXPECT_EQ(row->successGraceS, 0u);

    // normal Barrett 34816 and heroic 35909, first pull and retry chains for each
    ASSERT_TRUE(row->start.IsGossip());
    EXPECT_EQ(row->start.npcEntries, (std::vector<std::uint32_t>{34816, 35909}));
    EXPECT_TRUE(row->start.summonsFocus);
    EXPECT_EQ(row->start.clickerAchievements, (std::vector<std::uint32_t>{3916}));
    ASSERT_EQ(row->start.chains.size(), 4u);
    auto const opens = [&](std::size_t i, std::uint32_t menu, std::uint32_t option)
    {
        return row->start.chains[i].front().menuId == menu && row->start.chains[i].front().optionId == option;
    };
    EXPECT_TRUE(opens(0, 10599, 0));
    EXPECT_TRUE(opens(1, 10599, 1));
    EXPECT_TRUE(opens(2, 10704, 0));
    EXPECT_TRUE(opens(3, 10704, 2));
    EXPECT_EQ(row->start.chains[2].size(), 3u);  // 10704 -> 10706 -> 10600
    for (auto const& chain : row->start.chains)
        EXPECT_EQ(chain.back().menuId, 10600u);

    EXPECT_EQ(row->overallTimeoutS, DcTestDungeonRegistry::kRaidScenarioOverallTimeoutS);
    EXPECT_EQ(row->clearRoomBeforeBoss, DcTestDungeonRegistry::RoomClear::Off);

    DcRosterPick::Comp const* c25 = DcRosterPick::CompFor(row->comps, 25);
    DcRosterPick::Comp const* c10 = DcRosterPick::CompFor(row->comps, 10);
    ASSERT_NE(c25, nullptr);
    ASSERT_NE(c10, nullptr);
    EXPECT_EQ(c25->tanks, 3u);
    EXPECT_EQ(c25->healers, 4u);
    EXPECT_EQ(c10->tanks, 2u);
    EXPECT_EQ(c10->healers, 2u);
    for (DcRosterPick::Comp const* c : {c25, c10})
    {
        ASSERT_EQ(c->needs.size(), 1u);
        EXPECT_EQ(c->needs[0].classId, 2u);  // paladin
        EXPECT_EQ(c->needs[0].count, 1u);
    }
}

namespace
{
    bool ChainIs(std::vector<DcTestDungeonRegistry::GossipPick> const& chain,
                 std::vector<std::pair<std::uint32_t, std::uint32_t>> const& picks)
    {
        if (chain.size() != picks.size())
            return false;
        for (std::size_t i = 0; i < chain.size(); ++i)
            if (chain[i].menuId != picks[i].first || chain[i].optionId != picks[i].second)
                return false;
        return true;
    }
}

TEST(DcTestDungeonRegistryTest, JaraxxusAndTwinValkyrScenarioRows)
{
    Row const* jaraxxus = Find("totc-jaraxxus");
    Row const* twins = Find("totc-twins");
    ASSERT_NE(jaraxxus, nullptr);
    ASSERT_NE(twins, nullptr);
    for (Row const* row : {jaraxxus, twins})
    {
        EXPECT_STREQ(row->scenarioOf, "totc");
        EXPECT_EQ(row->mapId, 649u);
        // Barrett's spot, north of the portcullis, as for the Beasts
        EXPECT_NEAR(row->x, 559.1528f, 0.01f);
        EXPECT_NEAR(row->y, 90.55729f, 0.01f);
        EXPECT_TRUE(DcTestDungeonRegistry::SuccessIsKill(row->success));
        ASSERT_TRUE(row->start.IsGossip());
        EXPECT_TRUE(row->start.summonsFocus);
        EXPECT_TRUE(row->start.clickerAchievements.empty());
        ASSERT_EQ(row->start.chains.size(), 2u);
        EXPECT_TRUE(row->preDespawn.empty());
        EXPECT_EQ(row->overallTimeoutS, DcTestDungeonRegistry::kRaidScenarioOverallTimeoutS);
        EXPECT_EQ(row->clearRoomBeforeBoss, DcTestDungeonRegistry::RoomClear::Off);
    }

    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(jaraxxus->success), "bossState(1)==3");
    EXPECT_EQ(jaraxxus->focusEntries, (std::vector<std::uint32_t>{34780}));
    EXPECT_EQ(jaraxxus->preDone, (std::vector<std::uint32_t>{0}));
    EXPECT_EQ(jaraxxus->start.npcEntries, (std::vector<std::uint32_t>{35035}));
    EXPECT_TRUE(ChainIs(jaraxxus->start.chains[0], {{10609, 0}, {10610, 0}}));
    EXPECT_TRUE(ChainIs(jaraxxus->start.chains[1], {{10609, 1}, {10610, 1}}));
    EXPECT_EQ(jaraxxus->firstPullAfterS, 0u);
    // Jaraxxus attacks by himself once freed
    EXPECT_FALSE(jaraxxus->start.engageAfterGossip);

    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(twins->success), "bossState(3)==3");
    // Fjola first: the engage after the gossip sets the first focus entry up on the main tank
    EXPECT_EQ(twins->focusEntries, (std::vector<std::uint32_t>{34497, 34496}));
    EXPECT_TRUE(twins->start.engageAfterGossip);
    EXPECT_TRUE(twins->start.engageEntries.empty());
    EXPECT_FALSE(twins->start.attackableFocus);
    // in stage order: each DONE moves the instance one stage on
    EXPECT_EQ(twins->preDone, (std::vector<std::uint32_t>{0, 1, 2}));
    EXPECT_EQ(twins->start.npcEntries, (std::vector<std::uint32_t>{35770}));
    EXPECT_TRUE(ChainIs(twins->start.chains[0], {{10679, 0}, {10688, 0}}));
    EXPECT_TRUE(ChainIs(twins->start.chains[1], {{10679, 1}, {10688, 1}}));
    // past the Barrett summon Jaraxxus' DONE schedules ~50s in
    EXPECT_GT(twins->firstPullAfterS, 51u);

    // each focus has its anchor on the map's roster (Icehowl, Jaraxxus, Eydis)
    std::vector<std::uint32_t> const roster = {34797, 34780, 34496};
    EXPECT_EQ(ValidateScenario(*jaraxxus, All(), &roster), "");
    EXPECT_EQ(ValidateScenario(*twins, All(), &roster), "");
    std::vector<std::uint32_t> const beastsOnly = {34797};
    EXPECT_NE(ValidateScenario(*jaraxxus, All(), &beastsOnly), "");

    DcRosterPick::Comp const* j25 = DcRosterPick::CompFor(jaraxxus->comps, 25);
    DcRosterPick::Comp const* j10 = DcRosterPick::CompFor(jaraxxus->comps, 10);
    ASSERT_NE(j25, nullptr);
    ASSERT_NE(j10, nullptr);
    EXPECT_EQ(j25->tanks, 3u);
    EXPECT_EQ(j25->healers, 4u);
    EXPECT_EQ(j10->tanks, 2u);
    EXPECT_EQ(j10->healers, 2u);
    for (DcRosterPick::Comp const* c : {j25, j10})
    {
        ASSERT_EQ(c->needs.size(), 1u);
        EXPECT_EQ(c->needs[0].classId, 8u);  // mage
    }

    DcRosterPick::Comp const* t25 = DcRosterPick::CompFor(twins->comps, 25);
    DcRosterPick::Comp const* t10 = DcRosterPick::CompFor(twins->comps, 10);
    ASSERT_NE(t25, nullptr);
    ASSERT_NE(t10, nullptr);
    EXPECT_EQ(t25->tanks, 2u);
    EXPECT_EQ(t25->healers, 4u);
    EXPECT_EQ(t10->tanks, 2u);
    EXPECT_EQ(t10->healers, 2u);
    for (DcRosterPick::Comp const* c : {t25, t10})
    {
        ASSERT_EQ(c->needs.size(), 1u);
        EXPECT_EQ(c->needs[0].classId, 7u);  // shaman
        EXPECT_EQ(c->needs[0].role, DcRosterPick::Role::Dps);
    }
}

TEST(DcTestDungeonRegistryTest, IgnisAndKologarnScenarioRows)
{
    Row const* ignis = Find("uld-ignis");
    Row const* kologarn = Find("uld-kologarn");
    ASSERT_NE(ignis, nullptr);
    ASSERT_NE(kologarn, nullptr);
    for (Row const* row : {ignis, kologarn})
    {
        EXPECT_STREQ(row->scenarioOf, "uld");
        EXPECT_EQ(row->mapId, 603u);
        EXPECT_TRUE(DcTestDungeonRegistry::SuccessIsKill(row->success));
        EXPECT_FALSE(row->start.IsGossip());
        EXPECT_TRUE(row->preDone.empty());
        EXPECT_EQ(row->firstPullAfterS, 0u);
        EXPECT_EQ(row->overallTimeoutS, DcTestDungeonRegistry::kRaidScenarioOverallTimeoutS);
        EXPECT_EQ(row->clearRoomBeforeBoss, DcTestDungeonRegistry::RoomClear::Off);
    }

    EXPECT_EQ(ignis->focusEntries, (std::vector<std::uint32_t>{33118}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(ignis->success), "bossState(1)==3");
    // the Forge Construct and Magma Rager pairs patrolling his room
    EXPECT_EQ(ignis->preDespawn, (std::vector<std::uint32_t>{34085, 34086}));
    // inside the box he evades out of
    EXPECT_GT(ignis->x, 490.0f);
    EXPECT_LT(ignis->x, 690.0f);
    EXPECT_GT(ignis->y, 130.0f);
    EXPECT_LT(ignis->y, 410.0f);

    EXPECT_EQ(kologarn->focusEntries, (std::vector<std::uint32_t>{32930}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(kologarn->success), "bossState(5)==3");
    EXPECT_EQ(kologarn->preDespawn, (std::vector<std::uint32_t>{34190, 34196, 34197, 34198, 34199, 34203}));
    // he aggroes only inside 30yd (2D) of his spawn; the walkway ends at the broken span
    EXPECT_GT(std::hypot(kologarn->x - 1797.15f, kologarn->y + 24.4027f), 30.0f);
    EXPECT_GE(kologarn->x, 1745.0f);
    EXPECT_LE(kologarn->x, 1780.0f);

    DcRosterPick::Comp const* i25 = DcRosterPick::CompFor(ignis->comps, 25);
    DcRosterPick::Comp const* i10 = DcRosterPick::CompFor(ignis->comps, 10);
    DcRosterPick::Comp const* k25 = DcRosterPick::CompFor(kologarn->comps, 25);
    DcRosterPick::Comp const* k10 = DcRosterPick::CompFor(kologarn->comps, 10);
    ASSERT_NE(i25, nullptr);
    ASSERT_NE(i10, nullptr);
    ASSERT_NE(k25, nullptr);
    ASSERT_NE(k10, nullptr);
    for (DcRosterPick::Comp const* c : {i25, k25})
    {
        EXPECT_EQ(c->tanks, 2u);
        EXPECT_EQ(c->healers, 4u);
    }
    for (DcRosterPick::Comp const* c : {i10, k10})
    {
        EXPECT_EQ(c->tanks, 2u);
        EXPECT_EQ(c->healers, 2u);
    }
    EXPECT_TRUE(i25->needs.empty());
    EXPECT_TRUE(i10->needs.empty());
    for (DcRosterPick::Comp const* c : {k25, k10})
    {
        ASSERT_EQ(c->needs.size(), 1u);
        EXPECT_EQ(c->needs[0].classId, 3u);  // hunter
    }
}

TEST(DcTestDungeonRegistryTest, RazorscaleAssemblyAuriayaAndHodirScenarioRows)
{
    Row const* razorscale = Find("uld-razorscale");
    Row const* assembly = Find("uld-assembly");
    Row const* auriaya = Find("uld-auriaya");
    Row const* hodir = Find("uld-hodir");
    ASSERT_NE(razorscale, nullptr);
    ASSERT_NE(assembly, nullptr);
    ASSERT_NE(auriaya, nullptr);
    ASSERT_NE(hodir, nullptr);
    for (Row const* row : {razorscale, assembly, auriaya, hodir})
    {
        EXPECT_STREQ(row->scenarioOf, "uld");
        EXPECT_EQ(row->mapId, 603u);
        EXPECT_TRUE(DcTestDungeonRegistry::SuccessIsKill(row->success));
        EXPECT_TRUE(row->preDone.empty());
        EXPECT_EQ(row->firstPullAfterS, 0u);
        EXPECT_EQ(row->overallTimeoutS, DcTestDungeonRegistry::kRaidScenarioOverallTimeoutS);
        EXPECT_EQ(row->clearRoomBeforeBoss, DcTestDungeonRegistry::RoomClear::Off);
    }

    // her Expedition Commander, whom she summons, offers "We are ready to help!"
    EXPECT_EQ(razorscale->focusEntries, (std::vector<std::uint32_t>{33186}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(razorscale->success), "bossState(2)==3");
    ASSERT_TRUE(razorscale->start.IsGossip());
    EXPECT_EQ(razorscale->start.npcEntries, (std::vector<std::uint32_t>{33210}));
    ASSERT_EQ(razorscale->start.chains.size(), 1u);
    EXPECT_TRUE(ChainIs(razorscale->start.chains[0], {{10314, 0}}));
    EXPECT_FALSE(razorscale->start.summonsFocus);
    EXPECT_TRUE(razorscale->start.clickerAchievements.empty());
    EXPECT_TRUE(razorscale->preDespawn.empty());
    // in his gossip reach, at the camp he is summoned to
    EXPECT_LT(std::hypot(razorscale->x - 585.667f, razorscale->y + 104.448f), 5.0f);

    // Steelbreaker first: the start engages him, and only his engage marks the encounter in progress
    EXPECT_EQ(assembly->focusEntries, (std::vector<std::uint32_t>{32867, 32927, 32857}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(assembly->success), "bossState(4)==3");
    EXPECT_FALSE(assembly->start.IsGossip());
    EXPECT_TRUE(assembly->preDespawn.empty());
    // inside the hall's two doors, out of all three members' aggro
    EXPECT_GT(assembly->x, 1501.49f);
    EXPECT_LT(assembly->x, 1671.31f);
    for (auto const& [x, y] :
         {std::pair{1587.18f, 121.027f}, std::pair{1589.54f, 106.986f}, std::pair{1567.86f, 129.128f}})
        EXPECT_GT(std::hypot(assembly->x - x, assembly->y - y), 35.0f);

    EXPECT_EQ(auriaya->focusEntries, (std::vector<std::uint32_t>{33515}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(auriaya->success), "bossState(6)==3");
    EXPECT_FALSE(auriaya->start.IsGossip());
    // both Storm Tempered Keeper entries: one pair stands on her tank spots
    EXPECT_EQ(auriaya->preDespawn, (std::vector<std::uint32_t>{33699, 33722}));
    // out of aggro of her patrol's nearest end (her spawn) with the sentries trailing her
    EXPECT_GT(std::hypot(auriaya->x - 1938.74f, auriaya->y - 42.0643f), 40.0f);

    EXPECT_EQ(hodir->focusEntries, (std::vector<std::uint32_t>{32845}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(hodir->success), "bossState(7)==3");
    EXPECT_FALSE(hodir->start.IsGossip());
    // the Winter Revenant pack, whose patrol turns just outside his entrance door
    EXPECT_EQ(hodir->preDespawn, (std::vector<std::uint32_t>{34134, 34135}));
    // inside the y band he evades out of, behind the door that shuts during the fight
    EXPECT_GT(hodir->y, -297.793f);
    EXPECT_LT(hodir->y, -166.259f);
    // out of AoE reach of every frozen helper (both sets, 25-man), whose ice block pulls him if hit
    for (auto const& [x, y] : {std::pair{1983.75f, -243.36f}, std::pair{1999.90f, -230.50f},
                               std::pair{2010.06f, -243.46f}, std::pair{2021.12f, -236.65f},
                               std::pair{2013.20f, -232.35f}, std::pair{1976.41f, -235.07f},
                               std::pair{1988.79f, -234.15f}, std::pair{1997.36f, -241.95f}})
        EXPECT_GE(std::hypot(hodir->x - x, hodir->y - y), 40.0f);

    // the council and Hodir are credited by spell, so only the roster patch puts them on
    // the map's roster; Razorscale and Auriaya derive from their kill credit
    std::vector<std::uint32_t> const roster = {33113, 33118, 33186, 33293, 32930, 33515,
                                               32867, 32927, 32857, 32845};
    for (Row const* row : {razorscale, assembly, auriaya, hodir})
        EXPECT_EQ(ValidateScenario(*row, All(), &roster), "") << row->token;
    std::vector<std::uint32_t> const derivedOnly = {33113, 33118, 33186, 33293, 32930, 33515};
    EXPECT_NE(ValidateScenario(*assembly, All(), &derivedOnly), "");
    EXPECT_NE(ValidateScenario(*hodir, All(), &derivedOnly), "");

    struct Expected
    {
        Row const* row;
        std::uint32_t tanks25;
        std::uint8_t needClass;  // 0: none
        std::uint32_t healers25;
    };
    // paladin 2, hunter 3, priest 5; the Assembly's healers ran dry with four
    for (Expected const& e : {Expected{razorscale, 2, 0, 4}, Expected{assembly, 3, 3, 5},
                              Expected{auriaya, 2, 5, 4}, Expected{hodir, 2, 2, 4}})
    {
        DcRosterPick::Comp const* c25 = DcRosterPick::CompFor(e.row->comps, 25);
        DcRosterPick::Comp const* c10 = DcRosterPick::CompFor(e.row->comps, 10);
        ASSERT_NE(c25, nullptr) << e.row->token;
        ASSERT_NE(c10, nullptr) << e.row->token;
        EXPECT_EQ(c25->tanks, e.tanks25) << e.row->token;
        EXPECT_EQ(c25->healers, e.healers25) << e.row->token;
        EXPECT_EQ(c10->tanks, 2u) << e.row->token;
        EXPECT_EQ(c10->healers, 2u) << e.row->token;
        for (DcRosterPick::Comp const* c : {c25, c10})
        {
            if (!e.needClass)
            {
                EXPECT_TRUE(c->needs.empty()) << e.row->token;
                continue;
            }
            ASSERT_EQ(c->needs.size(), 1u) << e.row->token;
            EXPECT_EQ(c->needs[0].classId, e.needClass) << e.row->token;
            EXPECT_EQ(c->needs[0].count, 1u) << e.row->token;
        }
    }
}

TEST(DcTestDungeonRegistryTest, FreyaAndVezaxScenarioRows)
{
    Row const* freya = Find("uld-freya");
    Row const* vezax = Find("uld-vezax");
    ASSERT_NE(freya, nullptr);
    ASSERT_NE(vezax, nullptr);
    for (Row const* row : {freya, vezax})
    {
        EXPECT_STREQ(row->scenarioOf, "uld");
        EXPECT_EQ(row->mapId, 603u);
        EXPECT_TRUE(DcTestDungeonRegistry::SuccessIsKill(row->success));
        EXPECT_FALSE(row->start.IsGossip());
        EXPECT_TRUE(row->preDone.empty());
        EXPECT_EQ(row->firstPullAfterS, 0u);
        EXPECT_EQ(row->overallTimeoutS, DcTestDungeonRegistry::kRaidScenarioOverallTimeoutS);
        EXPECT_EQ(row->clearRoomBeforeBoss, DcTestDungeonRegistry::RoomClear::Off);
    }

    EXPECT_EQ(freya->focusEntries, (std::vector<std::uint32_t>{32906}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(freya->success), "bossState(9)==3");
    // the Guardian Lasher patrol, the Swarmers and the four Elder trash packs
    EXPECT_EQ(freya->preDespawn, (std::vector<std::uint32_t>{33430, 33431, 33525, 33526, 33527, 33528}));
    // her patrol legs: the drop stays well out of her aggro, which is about 17yd
    std::vector<std::pair<float, float>> const path = {
        {2338.46f, -52.3255f}, {2327.02f, -69.6158f}, {2303.44f, -90.4726f}, {2333.0f, -57.6831f},
        {2342.89f, -46.9514f}, {2397.74f, -42.1693f}, {2409.76f, -74.4735f}, {2400.14f, -96.7861f},
        {2397.64f, -46.4373f}, {2358.94f, -41.1169f}, {2349.04f, -40.7049f}, {2359.69f, -40.2757f}};
    for (auto const& [x, y] : path)
        EXPECT_GT(std::hypot(freya->x - x, freya->y - y), 30.0f);
    // the Elders stay far from the drop, so nothing pulls them before Freya does
    for (auto const& [x, y] : {std::pair{2387.63f, -179.109f}, std::pair{2199.53f, -88.9684f},
                               std::pair{2385.09f, 131.341f}})
        EXPECT_GT(std::hypot(freya->x - x, freya->y - y), 100.0f);

    EXPECT_EQ(vezax->focusEntries, (std::vector<std::uint32_t>{33271}));
    EXPECT_EQ(DcTestDungeonRegistry::DescribePredicate(vezax->success), "bossState(11)==3");
    EXPECT_EQ(vezax->preDespawn,
              (std::vector<std::uint32_t>{33772, 33818, 33819, 33820, 33822, 33823, 33824, 33838}));
    // inside the hall: north of his door (y 31.5), on the floor he is tanked on
    EXPECT_GT(vezax->y, 31.5f);
    EXPECT_NEAR(vezax->z, 342.4f, 0.5f);
    // short of the nearest Twilight spawn (a 25-man Guardian), inside the camp's inner radius
    EXPECT_GT(std::hypot(vezax->x - 1850.5469f, vezax->y - 118.33334f), 20.0f);
    EXPECT_GT(std::hypot(vezax->x - 1837.0955f, vezax->y - 117.03646f), 20.0f);
    EXPECT_LT(std::hypot(vezax->x - 1852.78f, vezax->y - 81.3856f), 24.5f);

    // Freya is spell-credited, so only the roster patch puts her on the map's roster
    std::vector<std::uint32_t> const roster = {32906, 33271};
    for (Row const* row : {freya, vezax})
        EXPECT_EQ(ValidateScenario(*row, All(), &roster), "") << row->token;
    std::vector<std::uint32_t> const derivedOnly = {33271};
    EXPECT_NE(ValidateScenario(*freya, All(), &derivedOnly), "");

    DcRosterPick::Comp const* f25 = DcRosterPick::CompFor(freya->comps, 25);
    DcRosterPick::Comp const* f10 = DcRosterPick::CompFor(freya->comps, 10);
    DcRosterPick::Comp const* v25 = DcRosterPick::CompFor(vezax->comps, 25);
    DcRosterPick::Comp const* v10 = DcRosterPick::CompFor(vezax->comps, 10);
    ASSERT_NE(f25, nullptr);
    ASSERT_NE(f10, nullptr);
    ASSERT_NE(v25, nullptr);
    ASSERT_NE(v10, nullptr);
    for (DcRosterPick::Comp const* c : {f25, v25})
    {
        EXPECT_EQ(c->tanks, 2u);
        EXPECT_EQ(c->healers, 4u);
    }
    for (DcRosterPick::Comp const* c : {f10, v10})
        EXPECT_EQ(c->tanks, 2u);
    EXPECT_EQ(f10->healers, 3u);
    EXPECT_EQ(v10->healers, 2u);
    // two dps death knights (class 6), a mage (8) and a hunter (3)
    for (DcRosterPick::Comp const* c : {f25, f10})
    {
        EXPECT_TRUE(c->mainTank.empty());
        ASSERT_EQ(c->needs.size(), 3u);
        EXPECT_EQ(c->needs[0].classId, 6u);
        EXPECT_EQ(c->needs[0].count, 2u);
        EXPECT_EQ(c->needs[0].role, DcRosterPick::Role::Dps);
        EXPECT_EQ(c->needs[1].classId, 8u);
        EXPECT_EQ(c->needs[2].classId, 3u);
    }
    // no mana bar to run dry under Aura of Despair: a death knight (6), else a warrior (1) or a bear (11)
    for (DcRosterPick::Comp const* c : {v25, v10})
    {
        EXPECT_TRUE(c->needs.empty());
        ASSERT_EQ(c->mainTank.size(), 3u);
        EXPECT_EQ(c->mainTank[0].classId, 6u);
        EXPECT_EQ(c->mainTank[1].classId, 1u);
        EXPECT_EQ(c->mainTank[2].classId, 11u);
    }
}

TEST(DcTestDungeonRegistryTest, ScenarioSidecarShape)
{
    // The fragment the Test Deck's catalogue parses (GET /api/testdungeons).
    EXPECT_EQ(ScenarioSidecarFields(ChessRow()),
              ",\"scenario\":true,\"scenarioOf\":\"kara\",\"focus\":[22520],"
              "\"success\":\"instanceData(8)==3\",\"successGraceS\":60,"
              "\"overallTimeoutS\":1800,\"noProgressS\":300");
    // A plain row adds nothing, so its sidecar object is byte-identical to
    // what it was before scenarios existed.
    EXPECT_EQ(ScenarioSidecarFields(ScenarioFixture()[0]), "");
}

// ---- Algalon, Yogg-Saron and Thorim ---------------------------------------------------

TEST(DcTestDungeonRegistryTest, AlgalonYoggSaronAndThorimScenarioRows)
{
    namespace R = DcTestDungeonRegistry;
    Row const* algalon = Find("uld-algalon");
    Row const* yogg = Find("uld-yogg");
    Row const* thorim = Find("uld-thorim");
    ASSERT_NE(algalon, nullptr);
    ASSERT_NE(yogg, nullptr);
    ASSERT_NE(thorim, nullptr);
    for (Row const* row : {algalon, yogg, thorim})
    {
        EXPECT_STREQ(row->scenarioOf, "uld");
        EXPECT_EQ(row->mapId, 603u);
        EXPECT_TRUE(R::SuccessIsKill(row->success));
        EXPECT_TRUE(row->preDone.empty());
        EXPECT_EQ(row->overallTimeoutS, R::kRaidScenarioOverallTimeoutS);
        EXPECT_EQ(row->clearRoomBeforeBoss, R::RoomClear::Off);
    }

    // Algalon: summoned by a console that exists once per difficulty, immune through his intro
    EXPECT_EQ(algalon->focusEntries, (std::vector<std::uint32_t>{32871}));
    EXPECT_EQ(R::DescribePredicate(algalon->success), "bossState(13)==3");
    EXPECT_EQ(algalon->useObjects, (std::vector<std::uint32_t>{194628, 194752}));
    EXPECT_FALSE(algalon->start.IsGossip());
    EXPECT_FALSE(algalon->start.IsTeleport());
    EXPECT_TRUE(algalon->start.attackableFocus);
    EXPECT_TRUE(algalon->start.engageEntries.empty());
    EXPECT_EQ(algalon->preDespawn, (std::vector<std::uint32_t>{34197}));
    EXPECT_TRUE(algalon->preData.empty());
    // north of where he lands, inside his 120yd wipe check
    EXPECT_LT(std::hypot(algalon->x - 1632.7f, algalon->y + 302.8f), 30.0f);
    EXPECT_GT(algalon->y, -302.8f);

    // Yogg-Saron: Sara starts it from 90yd in 3D, so the drop is out of it and the start is in
    EXPECT_EQ(yogg->focusEntries, (std::vector<std::uint32_t>{33134}));
    EXPECT_EQ(R::DescribePredicate(yogg->success), "bossState(12)==3");
    ASSERT_TRUE(yogg->start.IsTeleport());
    EXPECT_STREQ(R::StartStepName(yogg->start), "teleport");
    float const saraX = 1980.28f, saraY = -25.5868f, saraZ = 329.397f;
    auto const range3d = [&](float x, float y, float z)
    { return std::sqrt((x - saraX) * (x - saraX) + (y - saraY) * (y - saraY) + (z - saraZ) * (z - saraZ)); };
    EXPECT_GT(range3d(yogg->x, yogg->y, yogg->z), 100.0f);
    EXPECT_LT(range3d(yogg->start.point.x, yogg->start.point.y, yogg->start.point.z), 90.0f);
    // the chamber doors at x 1877.9: the drop is outside them, the start inside
    EXPECT_LT(yogg->x, 1877.9f);
    EXPECT_GT(yogg->start.point.x, 1877.9f);
    // Freya only: keeper mask in the persistent slot 0, then the keepers' event for Sara
    ASSERT_EQ(yogg->preData.size(), 2u);
    EXPECT_EQ(R::DescribeWrite(yogg->preData[0]), "persistent(0,1)");
    EXPECT_EQ(R::DescribeWrite(yogg->preData[1]), "setData(815,0)");
    EXPECT_EQ(yogg->preDespawn, (std::vector<std::uint32_t>{33772}));
    EXPECT_TRUE(yogg->useObjects.empty());

    Row const* alone = Find("uld-yogg-alone");
    ASSERT_NE(alone, nullptr);
    EXPECT_STREQ(alone->scenarioOf, "uld");
    EXPECT_EQ(alone->focusEntries, yogg->focusEntries);
    EXPECT_EQ(R::DescribePredicate(alone->success), R::DescribePredicate(yogg->success));
    EXPECT_FLOAT_EQ(alone->x, yogg->x);
    EXPECT_FLOAT_EQ(alone->y, yogg->y);
    EXPECT_FLOAT_EQ(alone->start.point.x, yogg->start.point.x);
    EXPECT_FLOAT_EQ(alone->start.point.y, yogg->start.point.y);
    EXPECT_EQ(alone->preDespawn, yogg->preDespawn);
    ASSERT_EQ(alone->preData.size(), 2u);
    EXPECT_EQ(R::DescribeWrite(alone->preData[0]), "persistent(0,0)");
    EXPECT_EQ(R::DescribeWrite(alone->preData[1]), "setData(815,0)");

    // Thorim: the start engages the arena pack's Behemoth, the focus stays him
    EXPECT_EQ(thorim->focusEntries, (std::vector<std::uint32_t>{32865}));
    EXPECT_EQ(R::DescribePredicate(thorim->success), "bossState(8)==3");
    EXPECT_FALSE(thorim->start.IsGossip());
    EXPECT_FALSE(thorim->start.IsTeleport());
    EXPECT_EQ(thorim->start.engageEntries, (std::vector<std::uint32_t>{32882}));
    EXPECT_FALSE(thorim->start.attackableFocus);
    EXPECT_EQ(thorim->preDespawn, (std::vector<std::uint32_t>{33754, 33755}));
    // 30yd or more from every pack spawn point (at 18yd the pack aggroed), inside the arena check box
    for (auto const& [x, y] : {std::pair{2127.24f, -251.309f}, std::pair{2120.1f, -258.99f},
                               std::pair{2123.32f, -254.771f}, std::pair{2131.31f, -259.182f},
                               std::pair{2146.611f, -266.653f}, std::pair{2129.09f, -277.142f}})
        EXPECT_GE(std::hypot(thorim->x - x, thorim->y - y), 30.0f);
    EXPECT_GT(thorim->x, 2085.0f);
    EXPECT_LT(thorim->x, 2185.0f);
    EXPECT_GT(thorim->y, -305.0f);
    EXPECT_LT(thorim->y, -214.0f);
    EXPECT_LT(thorim->z, 425.0f);

    // they live on the roster only through the Ulduar patch
    std::vector<std::uint32_t> const roster = {32871, 33134, 32865};
    for (Row const* row : {algalon, yogg, thorim})
        EXPECT_EQ(R::ValidateScenario(*row, All(), &roster), "") << row->token;
    std::vector<std::uint32_t> const derivedOnly = {33113, 33118, 33186, 33293, 32930, 33515};
    for (Row const* row : {algalon, yogg, thorim})
        EXPECT_NE(R::ValidateScenario(*row, All(), &derivedOnly), "") << row->token;

    // shadow priest 1, paladin 2, hunter 3
    for (Row const* row : {algalon, yogg, thorim})
    {
        DcRosterPick::Comp const* c25 = DcRosterPick::CompFor(row->comps, 25);
        DcRosterPick::Comp const* c10 = DcRosterPick::CompFor(row->comps, 10);
        ASSERT_NE(c25, nullptr) << row->token;
        ASSERT_NE(c10, nullptr) << row->token;
        EXPECT_EQ(c25->healers, 4u) << row->token;
        EXPECT_EQ(c10->healers, 2u) << row->token;
        EXPECT_EQ(c10->tanks, 2u) << row->token;
    }
    EXPECT_EQ(DcRosterPick::CompFor(algalon->comps, 25)->tanks, 3u);
    ASSERT_EQ(DcRosterPick::CompFor(algalon->comps, 25)->needs.size(), 1u);
    EXPECT_EQ(DcRosterPick::CompFor(algalon->comps, 25)->needs[0].classId, 5u);
    EXPECT_EQ(DcRosterPick::CompFor(algalon->comps, 25)->needs[0].spec, "shadow pve");
    EXPECT_TRUE(DcRosterPick::CompFor(yogg->comps, 25)->needs.empty());
    EXPECT_EQ(DcRosterPick::CompFor(thorim->comps, 10)->needs.size(), 2u);
}

TEST(DcTestDungeonRegistryTest, TeleportEngageAndAttackableStartsAreValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.start = R::TeleportStart(-10890.0f, -1700.0f, 90.5f, 0.0f);
    EXPECT_EQ(ValidateScenario(r, rows), "");
    EXPECT_STREQ(R::StartStepName(r.start), "teleport");

    Row bad = r;
    bad.start = R::TeleportStart(0.0f, 0.0f, 0.0f, 0.0f);
    EXPECT_NE(ValidateScenario(bad, rows), "");  // no point
    bad = r;
    bad.start = R::TeleportStart(r.x, r.y, r.z, 0.0f);
    EXPECT_NE(ValidateScenario(bad, rows), "");  // the drop itself
    bad = r;
    bad.start.engageEntries = {16812};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.start.npcEntries = {16812};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.success = DcTestDungeonRegistry::InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows), "");  // only a kill row runs its start
    Row tankApart = r;
    tankApart.start.tankPoint = R::StartPoint{-10880.0f, -1700.0f, 90.5f, 0.0f};
    EXPECT_EQ(ValidateScenario(tankApart, rows), "");

    // an aggro start may engage other creatures and wait for an attackable focus
    Row aggro = BossRow();
    aggro.start = R::AggroStart({17535, 17603}, true);
    EXPECT_EQ(ValidateScenario(aggro, rows), "");
    bad = aggro;
    bad.start.engageEntries = {17535, 17535};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = aggro;
    bad.start.engageEntries = {0};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = aggro;
    bad.start.point = R::StartPoint{1.0f, 2.0f, 3.0f, 0.0f};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = aggro;
    bad.start.tankPoint = R::StartPoint{1.0f, 2.0f, 3.0f, 0.0f};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = aggro;
    bad.success = DcTestDungeonRegistry::InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = aggro;
    bad.start = R::AggroStart();
    bad.start.attackableFocus = true;
    bad.success = DcTestDungeonRegistry::InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows), "");

    // a gossip start brings its own focus and engages nothing else
    Row gossip = BossRow();
    gossip.start.attackableFocus = true;
    EXPECT_EQ(ValidateScenario(gossip, rows), "");
    gossip.start.engageEntries = {17535};
    EXPECT_NE(ValidateScenario(gossip, rows), "");
    gossip = BossRow();
    gossip.start.point = R::StartPoint{1.0f, 2.0f, 3.0f, 0.0f};
    EXPECT_NE(ValidateScenario(gossip, rows), "");

    // the knobs belong to scenarios only
    Row plain = rows[0];
    plain.start = R::TeleportStart(1.0f, 2.0f, 3.0f, 0.0f);
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.start.engageEntries = {17535};
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.start.attackableFocus = true;
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, AnEngageAfterTheGossipNeedsAGossipStart)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row gossip = BossRow();
    gossip.start = R::EngageAfterGossip(gossip.start);
    EXPECT_TRUE(gossip.start.engageAfterGossip);
    EXPECT_TRUE(gossip.start.IsGossip());
    EXPECT_EQ(gossip.start.chains.size(), 2u);
    EXPECT_EQ(ValidateScenario(gossip, rows), "");
    EXPECT_STREQ(R::StartStepName(gossip.start), "gossip");

    // an aggro start's step is the engage, a teleport start's encounter pulls itself
    Row bad = BossRow();
    bad.start = R::AggroStart();
    bad.start.engageAfterGossip = true;
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = BossRow();
    bad.start = R::TeleportStart(-10890.0f, -1700.0f, 90.5f, 0.0f);
    bad.start.engageAfterGossip = true;
    EXPECT_NE(ValidateScenario(bad, rows), "");
    // the gossip start's own rules still hold: only a kill row re-pulls
    bad = gossip;
    bad.success = DcTestDungeonRegistry::InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows), "");

    Row plain = rows[0];
    plain.start.engageAfterGossip = true;
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, PreDataAndUseObjectsAreValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.preData = {R::StorePersistent(0, 1), R::SetInstanceData(0, 7), R::SetInstanceData(815, 0)};
    EXPECT_EQ(ValidateScenario(r, rows), "");  // data id 0 and persistent slot 0 are real

    Row bad = r;
    bad.preData.push_back(R::SetInstanceData(815, 5));
    EXPECT_NE(ValidateScenario(bad, rows), "");  // the same data written twice
    bad = r;
    bad.preData.push_back(R::StorePersistent(0, 3));
    EXPECT_NE(ValidateScenario(bad, rows), "");
    EXPECT_EQ(R::DescribeWrite(R::StorePersistent(3, 9)), "persistent(3,9)");
    EXPECT_EQ(R::DescribeWrite(R::SetInstanceData(8, 3)), "setData(8,3)");

    r = BossRow();
    r.useObjects = {194628, 194752};
    EXPECT_EQ(ValidateScenario(r, rows), "");
    bad = r;
    bad.useObjects = {194628, 194628};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.useObjects = {0};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.success = DcTestDungeonRegistry::InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows), "");  // only a kill row re-pulls

    Row plain = rows[0];
    plain.preData = {R::SetInstanceData(1, 1)};
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.useObjects = {194628};
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, AnObjectStartIsValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.start = R::ObjectStart({194739, 194740});
    EXPECT_TRUE(r.start.IsObject());
    EXPECT_FALSE(r.start.IsGossip());
    EXPECT_FALSE(r.start.IsTeleport());
    EXPECT_EQ(ValidateScenario(r, rows), "");
    // it can still wait for an attackable focus, like any start
    r.start.attackableFocus = true;
    EXPECT_EQ(ValidateScenario(r, rows), "");

    Row bad = r;
    bad.start = R::ObjectStart({});
    EXPECT_NE(ValidateScenario(bad, rows), "");  // nothing to use
    bad.start = R::ObjectStart({0});
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad.start = R::ObjectStart({194739, 194739});
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.start.engageEntries = {16812};
    EXPECT_NE(ValidateScenario(bad, rows), "");  // the use is the pull
    bad = r;
    bad.start.point = R::StartPoint{1.0f, 2.0f, 3.0f, 0.0f};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.start.npcEntries = {16812};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.start.summonsFocus = true;
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.success = DcTestDungeonRegistry::InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows), "");  // only a kill row runs its start

    // only an object start names objects
    bad = BossRow();
    bad.start.objectEntries = {194739};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad.start = R::AggroStart();
    bad.start.objectEntries = {194739};
    EXPECT_NE(ValidateScenario(bad, rows), "");

    Row plain = rows[0];
    plain.start = R::ObjectStart({194739});
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.start.objectEntries = {194739};
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

// ---- Faction Champions and Mimiron ------------------------------------------------------

TEST(DcTestDungeonRegistryTest, FactionChampionsScenarioRow)
{
    namespace R = DcTestDungeonRegistry;
    Row const* champions = Find("totc-champions");
    ASSERT_NE(champions, nullptr);
    EXPECT_STREQ(champions->scenarioOf, "totc");
    EXPECT_EQ(champions->mapId, 649u);
    EXPECT_NEAR(champions->x, 559.1528f, 0.01f);
    EXPECT_NEAR(champions->y, 90.55729f, 0.01f);
    EXPECT_EQ(R::DescribePredicate(champions->success), "bossState(2)==3");
    EXPECT_EQ(champions->preDone, (std::vector<std::uint32_t>{0, 1}));
    EXPECT_EQ(champions->overallTimeoutS, R::kRaidScenarioOverallTimeoutS);
    EXPECT_EQ(champions->clearRoomBeforeBoss, R::RoomClear::Off);
    EXPECT_TRUE(champions->preDespawn.empty());

    // Barrett 35766 on every difficulty: option 0 on a first pull, 1 once the champions read FAIL
    ASSERT_TRUE(champions->start.IsGossip());
    EXPECT_EQ(champions->start.npcEntries, (std::vector<std::uint32_t>{35766}));
    ASSERT_EQ(champions->start.chains.size(), 2u);
    EXPECT_TRUE(ChainIs(champions->start.chains[0], {{10678, 0}, {10687, 0}}));
    EXPECT_TRUE(ChainIs(champions->start.chains[1], {{10678, 1}, {10687, 1}}));
    EXPECT_TRUE(champions->start.clickerAchievements.empty());
    EXPECT_TRUE(champions->start.summonsFocus);
    // they idle after their release until a player's pull
    EXPECT_TRUE(champions->start.engageAfterGossip);
    // past the Barrett summon Jaraxxus' DONE schedules ~50s in
    EXPECT_GT(champions->firstPullAfterS, 51u);

    // all 28, both factions; the engage takes the first one up, so a healer leads
    ASSERT_EQ(champions->focusEntries.size(), 28u);
    std::set<std::uint32_t> const healers = {34465, 34466, 34470, 34469, 34445, 34447, 34444, 34459};
    for (std::size_t i = 0; i < champions->focusEntries.size(); ++i)
        EXPECT_EQ(healers.count(champions->focusEntries[i]) == 1, i < 8) << i;
    // Holy Paladin first on either side
    EXPECT_EQ(champions->focusEntries[0], 34445u);
    EXPECT_EQ(champions->focusEntries[1], 34465u);

    // the roster patch anchors the encounter on the Horde warrior, one of the focus entries
    std::vector<std::uint32_t> const roster = {34797, 34780, 34453, 34496};
    EXPECT_EQ(ValidateScenario(*champions, All(), &roster), "");
    std::vector<std::uint32_t> const withoutChampions = {34797, 34780, 34496};
    EXPECT_NE(ValidateScenario(*champions, All(), &withoutChampions), "");

    DcRosterPick::Comp const* c25 = DcRosterPick::CompFor(champions->comps, 25);
    DcRosterPick::Comp const* c10 = DcRosterPick::CompFor(champions->comps, 10);
    ASSERT_NE(c25, nullptr);
    ASSERT_NE(c10, nullptr);
    EXPECT_EQ(c25->healers, 4u);
    EXPECT_EQ(c10->healers, 2u);
    // a dps death knight (class 6) and a mage (8)
    for (DcRosterPick::Comp const* c : {c25, c10})
    {
        EXPECT_EQ(c->tanks, 2u);
        ASSERT_EQ(c->needs.size(), 2u);
        EXPECT_EQ(c->needs[0].classId, 6u);
        EXPECT_EQ(c->needs[0].role, DcRosterPick::Role::Dps);
        EXPECT_EQ(c->needs[1].classId, 8u);
    }
}

TEST(DcTestDungeonRegistryTest, AnubarakScenarioRow)
{
    namespace R = DcTestDungeonRegistry;
    Row const* anub = Find("totc-anubarak");
    ASSERT_NE(anub, nullptr);
    EXPECT_STREQ(anub->scenarioOf, "totc");
    EXPECT_EQ(anub->mapId, 649u);
    EXPECT_EQ(R::DescribePredicate(anub->success), "bossState(4)==3");
    EXPECT_TRUE(R::SuccessIsKill(anub->success));
    EXPECT_EQ(anub->preDone, (std::vector<std::uint32_t>{0, 1, 2, 3}));
    EXPECT_EQ(anub->overallTimeoutS, R::kRaidScenarioOverallTimeoutS);
    EXPECT_EQ(anub->clearRoomBeforeBoss, R::RoomClear::Off);
    EXPECT_TRUE(anub->preDespawn.empty());
    EXPECT_TRUE(anub->preData.empty());
    EXPECT_TRUE(anub->useObjects.empty());

    EXPECT_STREQ(R::StartStepName(anub->start), "aggro");
    EXPECT_TRUE(anub->start.engageEntries.empty());
    EXPECT_TRUE(anub->start.attackableFocus);
    EXPECT_TRUE(anub->start.focusOnEnter);
    EXPECT_FALSE(anub->start.summonsFocus);
    EXPECT_FALSE(anub->start.engageAfterGossip);
    EXPECT_GT(anub->firstPullAfterS, 114u);

    float const fromHim = std::hypot(anub->x - 785.90f, anub->y - 133.42f);
    EXPECT_GT(fromHim, 23.0f);
    EXPECT_LT(fromHim, 60.0f);
    EXPECT_GT(anub->x, 661.6f);
    EXPECT_NEAR(anub->z, 142.4f, 0.5f);

    EXPECT_EQ(anub->focusEntries, (std::vector<std::uint32_t>{34564}));
    std::vector<std::uint32_t> const roster = {34797, 34780, 34453, 34496, 34564};
    EXPECT_EQ(ValidateScenario(*anub, All(), &roster), "");
    std::vector<std::uint32_t> const withoutHim = {34797, 34780, 34453, 34496};
    EXPECT_NE(ValidateScenario(*anub, All(), &withoutHim), "");

    for (std::uint32_t size : {25u, 10u})
    {
        DcRosterPick::Comp const* c = DcRosterPick::CompFor(anub->comps, size);
        ASSERT_NE(c, nullptr) << size;
        EXPECT_EQ(c->tanks, 3u);
        EXPECT_EQ(c->healers, size == 25 ? 5u : 2u);
        ASSERT_EQ(c->needs.size(), 2u);
        EXPECT_EQ(c->needs[0].classId, 3u);
        EXPECT_EQ(c->needs[1].classId, 8u);
        EXPECT_EQ(DcRosterPick::ValidateComp(*c, size), "");
    }
}

TEST(DcTestDungeonRegistryTest, AFocusOnEnterNeedsARowThatRepulls)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.start = R::FocusOnEnter(R::AggroStart({}, true));
    EXPECT_TRUE(r.start.focusOnEnter);
    EXPECT_STREQ(R::StartStepName(r.start), "aggro");
    EXPECT_EQ(ValidateScenario(r, rows), "");

    Row bad = r;
    bad.start = R::FocusOnEnter(R::AggroStart());
    bad.success = R::InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad.start.focusOnEnter = false;
    EXPECT_EQ(ValidateScenario(bad, rows), "");

    Row plain = rows[0];
    plain.start.focusOnEnter = true;
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, MimironScenarioRow)
{
    namespace R = DcTestDungeonRegistry;
    Row const* mimiron = Find("uld-mimiron");
    ASSERT_NE(mimiron, nullptr);
    EXPECT_STREQ(mimiron->scenarioOf, "uld");
    EXPECT_EQ(mimiron->mapId, 603u);
    EXPECT_EQ(R::DescribePredicate(mimiron->success), "bossState(10)==3");
    EXPECT_TRUE(mimiron->preDone.empty());
    EXPECT_TRUE(mimiron->preDespawn.empty());
    EXPECT_TRUE(mimiron->preData.empty());
    EXPECT_EQ(mimiron->firstPullAfterS, 0u);
    EXPECT_EQ(mimiron->overallTimeoutS, R::kRaidScenarioOverallTimeoutS);
    EXPECT_EQ(mimiron->clearRoomBeforeBoss, R::RoomClear::Off);

    // the Big Red Button every pull, not once per run: his reset clears hard mode
    ASSERT_TRUE(mimiron->start.IsObject());
    EXPECT_STREQ(R::StartStepName(mimiron->start), "object");
    EXPECT_EQ(mimiron->start.objectEntries, (std::vector<std::uint32_t>{194739}));
    EXPECT_TRUE(mimiron->useObjects.empty());
    EXPECT_FALSE(mimiron->start.attackableFocus);

    // the Leviathan Mk II, his encounter's credit entry, is what the derived roster carries
    EXPECT_EQ(mimiron->focusEntries, (std::vector<std::uint32_t>{33432}));
    std::vector<std::uint32_t> const derived = {33293, 33432, 33271};
    EXPECT_EQ(ValidateScenario(*mimiron, All(), &derived), "");
    std::vector<std::uint32_t> const withoutHim = {33293, 33271};
    EXPECT_NE(ValidateScenario(*mimiron, All(), &withoutHim), "");

    // in the room: inside the door ring (the west door 66.7yd out), off the centre's elevator,
    // and the Boomer XP-500 ring (105yd off the centre) far away
    float const centreX = 2744.65f, centreY = 2569.46f;
    float const fromCentre = std::hypot(mimiron->x - centreX, mimiron->y - centreY);
    EXPECT_LT(fromCentre, 45.0f);
    EXPECT_GT(fromCentre, 20.0f);
    EXPECT_GT(mimiron->x, 2677.9f);
    EXPECT_NEAR(mimiron->z, 364.3f, 0.5f);
    EXPECT_GT(std::hypot(mimiron->x - 2635.42f, mimiron->y - 2569.58f), 75.0f);

    // two paladins at 10 come from a ret (class 2) plus the tanks' or healers' one, the ret also a
    // melee who can carry the Magnetic Core; a hunter (3) slows Bomb Bots
    for (std::uint32_t size : {25u, 10u})
    {
        DcRosterPick::Comp const* c = DcRosterPick::CompFor(mimiron->comps, size);
        ASSERT_NE(c, nullptr) << size;
        EXPECT_EQ(c->tanks, 2u);
        EXPECT_EQ(c->healers, size == 25 ? 4u : 2u);
        ASSERT_EQ(c->needs.size(), size == 25 ? 2u : 3u);
        EXPECT_EQ(c->needs[0].classId, 2u);
        EXPECT_EQ(c->needs[0].role, DcRosterPick::Role::Dps);
        EXPECT_EQ(c->needs[1].classId, 3u);
        if (size == 10)
            EXPECT_EQ(c->needs[2].classId, 9u);
    }
}

// ---- Flame Leviathan ---------------------------------------------------------------------

TEST(DcTestDungeonRegistryTest, FlameLeviathanScenarioRow)
{
    namespace R = DcTestDungeonRegistry;
    Row const* fl = Find("uld-leviathan");
    ASSERT_NE(fl, nullptr);
    EXPECT_STREQ(fl->scenarioOf, "uld");
    EXPECT_EQ(fl->mapId, 603u);
    EXPECT_EQ(fl->focusEntries, (std::vector<std::uint32_t>{33113}));
    EXPECT_EQ(R::DescribePredicate(fl->success), "bossState(0)==3");
    EXPECT_TRUE(R::SuccessIsKill(fl->success));
    EXPECT_EQ(fl->overallTimeoutS, R::kRaidScenarioOverallTimeoutS);
    EXPECT_EQ(fl->clearRoomBeforeBoss, R::RoomClear::Off);
    EXPECT_EQ(fl->firstPullAfterS, 0u);
    EXPECT_TRUE(fl->preDone.empty());
    EXPECT_TRUE(fl->useObjects.empty());
    // all four towers stand, their default: nothing writes tower data
    EXPECT_TRUE(fl->preData.empty());

    // every pull a repeat pull: SPECIAL, then his reset at homePos, where his first engage homes him
    ASSERT_EQ(fl->preState.size(), 1u);
    EXPECT_EQ(fl->preState[0].bossId, 0u);
    EXPECT_EQ(fl->preState[0].state, R::kEncounterSpecial);
    EXPECT_NEAR(fl->focusHome.x, 322.39f, 0.01f);
    EXPECT_NEAR(fl->focusHome.y, -14.5f, 0.01f);
    EXPECT_NEAR(fl->focusHome.z, 409.8f, 0.01f);

    // the gauntlet, its generators and the arena trash by his home
    EXPECT_EQ(fl->preDespawn, (std::vector<std::uint32_t>{33236, 33237, 34234, 33571}));

    // an aggro start once everyone rides, the vehicles moved inside the Shield Wall first
    EXPECT_FALSE(fl->start.IsGossip());
    EXPECT_FALSE(fl->start.IsTeleport());
    EXPECT_FALSE(fl->start.IsObject());
    EXPECT_STREQ(R::StartStepName(fl->start), "aggro");
    EXPECT_TRUE(fl->start.engageEntries.empty());
    EXPECT_FALSE(fl->start.attackableFocus);
    EXPECT_TRUE(fl->start.seated);
    ASSERT_TRUE(fl->start.staging.IsSet());

    float const shieldWallX = 148.2f;
    float const homeX = 322.39f, homeY = -14.5f;
    R::StagingLine const& line = fl->start.staging;
    for (R::StartPoint const& end : {line.from, line.to})
    {
        // inside the wall that shuts on the engage, out of his reach before it
        EXPECT_GT(end.x, shieldWallX + 20.0f);
        EXPECT_GT(std::hypot(end.x - homeX, end.y - homeY), 140.0f);
        // inside the corners the Freya ward targets mark
        EXPECT_LT(end.y, 64.1f);
        EXPECT_GT(end.y, -140.26f);
        EXPECT_NEAR(end.z, 409.8f, 0.5f);
        EXPECT_FLOAT_EQ(end.o, 0.0f);
    }
    // the core's vehicle slots' y span at x 119.8: 15 vehicles at 25 stand 10.8yd apart
    EXPECT_NEAR(line.from.y, 38.37f, 0.01f);
    EXPECT_NEAR(line.to.y, -112.37f, 0.01f);

    // the drop is inside the wall as well: clear of the gauntlet trash and its generators' 80yd
    EXPECT_GT(fl->x, shieldWallX);
    for (auto const& [x, y] : {std::pair{142.8f, -33.4f}, std::pair{142.5f, -44.4f}, std::pair{142.3f, -23.1f},
                               std::pair{121.3f, -38.9f}, std::pair{119.8f, -26.0f}})
        EXPECT_GE(std::hypot(fl->x - x, fl->y - y), 30.0f) << x << ", " << y;
    for (auto const& [x, y] : {std::pair{79.4f, -80.6f}, std::pair{77.4f, 9.8f}})
        EXPECT_GT(std::hypot(fl->x - x, fl->y - y), 80.0f) << x << ", " << y;

    R::StartPoint const& board = fl->start.boardAt;
    ASSERT_TRUE(board.IsSet());
    EXPECT_LT(board.x, 119.8f);
    EXPECT_LT(119.8f - board.x, 15.0f);
    EXPECT_NEAR(board.y, (38.37f - 112.37f) / 2.0f, 0.01f);
    EXPECT_NEAR(board.z, 409.8f, 0.5f);
    EXPECT_LT(std::hypot(board.x - 119.8f, board.y - 38.37f), 200.0f);
    EXPECT_LT(std::hypot(board.x - 119.8f, board.y + 112.37f), 200.0f);

    std::vector<std::uint32_t> const roster = {33113, 33118, 33186, 33293};
    EXPECT_EQ(ValidateScenario(*fl, All(), &roster), "");
    std::vector<std::uint32_t> const withoutHim = {33118, 33186, 33293};
    EXPECT_NE(ValidateScenario(*fl, All(), &withoutHim), "");

    // every member rides, so a plain raid: two tanks, the default healers, nothing else asked
    for (std::uint32_t size : {25u, 10u})
    {
        DcRosterPick::Comp const* c = DcRosterPick::CompFor(fl->comps, size);
        ASSERT_NE(c, nullptr) << size;
        EXPECT_EQ(c->tanks, 2u);
        EXPECT_EQ(c->healers, size == 25 ? 4u : 2u);
        EXPECT_TRUE(c->needs.empty());
        EXPECT_TRUE(c->mainTank.empty());
    }
}

TEST(DcTestDungeonRegistryTest, ABoardPointIsValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();
    R::StartPoint const north{-10880.0f, -1700.0f, 90.5f, 0.0f};
    R::StartPoint const south{-10880.0f, -1800.0f, 90.5f, 0.0f};
    R::StartPoint const board{-10870.0f, -1750.0f, 90.5f, 0.0f};

    Row r = BossRow();
    r.start = R::StagedVehicleStart(north, south);
    r.start.boardAt = board;
    EXPECT_EQ(ValidateScenario(r, rows), "");
    r.start.staging = R::StagingLine{};
    EXPECT_EQ(ValidateScenario(r, rows), "");

    Row bad = BossRow();
    bad.start = R::AggroStart();
    bad.start.boardAt = board;
    EXPECT_NE(ValidateScenario(bad, rows).find("seated"), std::string::npos);
    bad.start.seated = true;
    bad.start.boardAt = R::StartPoint{bad.x, bad.y, bad.z, 0.0f};
    EXPECT_NE(ValidateScenario(bad, rows).find("drop"), std::string::npos);
    bad = BossRow();
    bad.start = R::TeleportStart(-10890.0f, -1700.0f, 90.5f, 0.0f);
    bad.start.seated = true;
    bad.start.boardAt = board;
    EXPECT_NE(ValidateScenario(bad, rows), "");

    Row plain = rows[0];
    plain.start.boardAt = board;
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, OnlyAGossipStartOnABossKillRowGoesWithoutFocus)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();
    std::vector<std::uint32_t> const roster = {15550, 15687, 16457};

    Row r = BossRow();
    r.focusEntries.clear();
    EXPECT_EQ(ValidateScenario(r, rows), "");
    EXPECT_EQ(ValidateScenario(r, rows, &roster), "");

    Row aggro = r;
    aggro.start = R::AggroStart();
    EXPECT_NE(ValidateScenario(aggro, rows).find("focusEntries"), std::string::npos);
    Row teleport = r;
    teleport.start = R::TeleportStart(-10880.0f, -1700.0f, 90.5f, 0.0f);
    EXPECT_NE(ValidateScenario(teleport, rows).find("focusEntries"), std::string::npos);
    Row chess = ChessRow();
    chess.focusEntries.clear();
    EXPECT_NE(ValidateScenario(chess, rows).find("focusEntries"), std::string::npos);

    std::vector<Row> needFocus(7, r);
    needFocus[0].start.summonsFocus = true;
    needFocus[1].start.engageAfterGossip = true;
    needFocus[2].start.attackableFocus = true;
    needFocus[3].start.focusOnEnter = true;
    needFocus[4].preState = {R::BossStateTo(2, R::kEncounterNotStarted)};
    needFocus[5].preState = {R::BossStateTo(2, R::kEncounterNotStarted)};
    needFocus[5].focusHome = R::StartPoint{-10880.0f, -1760.0f, 90.5f, 0.0f};
    needFocus[6].preKill = {16457};
    for (std::size_t i = 0; i < needFocus.size(); ++i)
    {
        EXPECT_NE(ValidateScenario(needFocus[i], rows).find("no focusEntries"), std::string::npos) << i;
        needFocus[i].focusEntries = {16812};
        EXPECT_EQ(ValidateScenario(needFocus[i], rows), "") << i;
    }
}

TEST(DcTestDungeonRegistryTest, FocusSpawnsStandInForFocusEntriesOnAPlainAggroStart)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();
    std::vector<std::uint32_t> const roster = {15550, 15687, 16457};

    Row pack = BossRow();
    pack.focusEntries.clear();
    pack.focusSpawns = {135951, 135952};
    pack.success = R::FocusSpawnsDead();
    pack.start = {};
    EXPECT_EQ(ValidateScenario(pack, rows), "");
    EXPECT_EQ(ValidateScenario(pack, rows, &roster), "");
    EXPECT_TRUE(R::SuccessIsKill(pack.success));
    EXPECT_FALSE(R::ReadsBossState(pack.success));
    EXPECT_EQ(R::DescribePredicate(pack.success), "focusSpawnsDead");
    EXPECT_TRUE(R::PredicateHolds(pack.success, 1));
    EXPECT_FALSE(R::PredicateHolds(pack.success, 0));

    Row r = pack;
    r.focusEntries = {16812};
    EXPECT_NE(ValidateScenario(r, rows).find("never both"), std::string::npos);
    r = pack;
    r.focusSpawns = {135951, 135951};
    EXPECT_NE(ValidateScenario(r, rows).find("duplicate focus spawn"), std::string::npos);
    r = pack;
    r.focusSpawns = {0};
    EXPECT_NE(ValidateScenario(r, rows).find("focus spawn 0"), std::string::npos);
    r = pack;
    r.focusSpawns.clear();
    EXPECT_NE(ValidateScenario(r, rows).find("need each other"), std::string::npos);
    r = pack;
    r.success = BossRow().success;
    EXPECT_NE(ValidateScenario(r, rows).find("need each other"), std::string::npos);

    std::vector<Row> notPlain(8, pack);
    notPlain[0].start = BossRow().start;
    notPlain[1].start = R::TeleportStart(-10880.0f, -1700.0f, 90.5f, 0.0f);
    notPlain[2].start = R::ObjectStart({194739});
    notPlain[3].start = R::AggroStart({16457});
    notPlain[4].start.seated = true;
    notPlain[5].start.focusOnEnter = true;
    notPlain[6].preState = {R::BossStateTo(2, R::kEncounterNotStarted)};
    notPlain[7].preKill = {16457};
    for (std::size_t i = 0; i < notPlain.size(); ++i)
        EXPECT_NE(ValidateScenario(notPlain[i], rows).find("plain aggro start"), std::string::npos) << i;

    Row plain = rows[0];
    plain.focusSpawns = {135951};
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, ATransportBoardAndAnEquippedItemWaitAreValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();
    R::StartPoint const deck{0.0f, 0.0f, 21.0f, 0.0f};

    Row r = BossRow();
    r.start = R::EquipBeforeStart(R::BoardTransport(r.start, 2, deck), 49278, 90);
    EXPECT_EQ(ValidateScenario(r, rows), "");
    ASSERT_TRUE(r.start.BoardsTransport());
    EXPECT_EQ(*r.start.transportData, 2u);
    EXPECT_FALSE(BossRow().start.BoardsTransport());

    Row aggro = BossRow();
    aggro.start = R::BoardTransport(R::AggroStart(), 0, deck);
    EXPECT_EQ(ValidateScenario(aggro, rows), "");
    EXPECT_TRUE(aggro.start.BoardsTransport());

    Row bad = r;
    bad.start.transportData.reset();
    EXPECT_NE(ValidateScenario(bad, rows).find("names no transport"), std::string::npos);
    bad = r;
    bad.start.transportBoardOffset = R::StartPoint{};
    EXPECT_NE(ValidateScenario(bad, rows).find("no offset"), std::string::npos);
    bad = r;
    bad.start.equipItem = 0;
    EXPECT_NE(ValidateScenario(bad, rows).find("names no item"), std::string::npos);
    bad = r;
    bad.start.equipItemWaitS = 0;
    EXPECT_NE(ValidateScenario(bad, rows).find("no cap"), std::string::npos);

    Row chess = ChessRow();
    chess.start = R::BoardTransport(chess.start, 2, deck);
    EXPECT_NE(ValidateScenario(chess, rows).find("re-pull"), std::string::npos);
    chess = ChessRow();
    chess.start = R::EquipBeforeStart(chess.start, 49278, 90);
    EXPECT_NE(ValidateScenario(chess, rows).find("re-pull"), std::string::npos);

    Row plain = rows[0];
    plain.start.transportData = 2u;
    EXPECT_NE(ValidateScenario(plain, rows).find("not a scenario"), std::string::npos);
    plain = rows[0];
    plain.start.equipItem = 49278;
    EXPECT_NE(ValidateScenario(plain, rows).find("not a scenario"), std::string::npos);
}

TEST(DcTestDungeonRegistryTest, PreStateAndAFocusHomeAreValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.preState = {R::BossStateTo(2, R::kEncounterSpecial)};
    EXPECT_EQ(ValidateScenario(r, rows), "");
    r.focusHome = R::StartPoint{-10890.0f, -1760.0f, 90.5f, 0.0f};
    EXPECT_EQ(ValidateScenario(r, rows), "");
    // any state but DONE and TO_BE_DECIDED
    for (std::uint32_t state : {0u, 1u, 2u})
    {
        r.preState = {R::BossStateTo(2, state)};
        EXPECT_EQ(ValidateScenario(r, rows), "") << state;
    }

    Row bad = r;
    bad.preState = {R::BossStateTo(2, R::kEncounterSpecial), R::BossStateTo(2, 1)};
    EXPECT_NE(ValidateScenario(bad, rows), "");  // the same boss twice
    bad = r;
    bad.preState = {R::BossStateTo(0, R::kEncounterSpecial)};
    EXPECT_NE(ValidateScenario(bad, rows), "");  // preDone sets boss 0 DONE
    bad = r;
    bad.preState = {R::BossStateTo(2, R::kEncounterDone)};
    EXPECT_NE(ValidateScenario(bad, rows).find("preDone"), std::string::npos);
    bad = r;
    bad.preState = {R::BossStateTo(2, R::kEncounterToBeDecided)};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.preState = {R::BossStateTo(2, 9)};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = r;
    bad.preState.clear();
    EXPECT_NE(ValidateScenario(bad, rows).find("focus home"), std::string::npos);  // nothing moves him
    bad = r;
    bad.start = StartStep{};
    bad.success = InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows).find("preState"), std::string::npos);  // only a kill row re-pulls

    Row plain = rows[0];
    plain.preState = {R::BossStateTo(0, R::kEncounterSpecial)};
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.focusHome = R::StartPoint{1.0f, 2.0f, 3.0f, 0.0f};
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, AnEntryPointIsValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.enterAt = R::StartPoint{r.x + 150.0f, r.y, r.z, 0.0f};
    EXPECT_EQ(ValidateScenario(r, rows), "");

    Row bad = r;
    bad.enterAt = R::StartPoint{r.x + 0.5f, r.y, r.z + 10.0f, 0.0f};
    EXPECT_NE(ValidateScenario(bad, rows).find("entry point"), std::string::npos);

    Row plain = rows[0];
    plain.enterAt = R::StartPoint{plain.x + 150.0f, plain.y, plain.z, 0.0f};
    EXPECT_NE(ValidateScenario(plain, rows).find("entry point"), std::string::npos);
}

TEST(DcTestDungeonRegistryTest, PreKillAndAReplayedEnterHookAreValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();

    Row r = BossRow();
    r.preKill = {17535, 17603};
    EXPECT_EQ(ValidateScenario(r, rows), "");
    r.replayEnter = true;
    EXPECT_EQ(ValidateScenario(r, rows), "");

    Row bad = r;
    bad.preKill = {17535, 0};
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad.preKill = {17535, 17535};
    EXPECT_NE(ValidateScenario(bad, rows).find("duplicate"), std::string::npos);
    bad.preKill = {16812};
    EXPECT_NE(ValidateScenario(bad, rows).find("focus"), std::string::npos);
    bad = r;
    bad.preDespawn = {17535};
    EXPECT_NE(ValidateScenario(bad, rows).find("preDespawn"), std::string::npos);
    bad = r;
    bad.start = StartStep{};
    bad.success = InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows).find("preKill"), std::string::npos);

    bad = BossRow();
    bad.preDone.clear();
    bad.replayEnter = true;
    EXPECT_NE(ValidateScenario(bad, rows).find("player-enter"), std::string::npos);
    bad.preData = {R::SetInstanceData(251, 0)};
    EXPECT_EQ(ValidateScenario(bad, rows), "");
    bad.preData.clear();
    bad.preKill = {17535};
    EXPECT_EQ(ValidateScenario(bad, rows), "");

    Row plain = rows[0];
    plain.preKill = {17535};
    EXPECT_NE(ValidateScenario(plain, rows).find("preKill"), std::string::npos);
    plain = rows[0];
    plain.replayEnter = true;
    EXPECT_NE(ValidateScenario(plain, rows).find("player-enter"), std::string::npos);
}

TEST(DcTestDungeonRegistryTest, ASeatedStartAndAStagingLineAreValidated)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<Row> const rows = ScenarioFixture();
    R::StartPoint const north{-10880.0f, -1700.0f, 90.5f, 0.0f};
    R::StartPoint const south{-10880.0f, -1800.0f, 90.5f, 0.0f};

    Row r = BossRow();
    r.start = R::StagedVehicleStart(north, south);
    EXPECT_TRUE(r.start.seated);
    EXPECT_FALSE(r.start.IsGossip());
    EXPECT_EQ(ValidateScenario(r, rows), "");
    // it still engages another creature or waits for an attackable focus if a row asks
    r.start.engageEntries = {17535};
    r.start.attackableFocus = true;
    EXPECT_EQ(ValidateScenario(r, rows), "");

    // waiting for riders alone, the fleet driving in by itself
    Row seatedOnly = BossRow();
    seatedOnly.start = R::AggroStart();
    seatedOnly.start.seated = true;
    EXPECT_EQ(ValidateScenario(seatedOnly, rows), "");

    Row bad = BossRow();
    bad.start = R::AggroStart();
    bad.start.staging = R::StagingLine{north, south};
    EXPECT_NE(ValidateScenario(bad, rows).find("seated"), std::string::npos);  // it moves vehicles
    bad.start = R::StagedVehicleStart(north, R::StartPoint{});
    EXPECT_NE(ValidateScenario(bad, rows), "");  // one end
    bad.start = R::StagedVehicleStart(north, north);
    EXPECT_NE(ValidateScenario(bad, rows), "");  // one point
    bad.start = R::StagedVehicleStart(north, south);
    bad.success = InstanceDataEquals(8, 3);
    EXPECT_NE(ValidateScenario(bad, rows), "");  // only a kill row runs its start

    // the other starts are no aggro start
    bad = BossRow();
    bad.start.seated = true;
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = BossRow();
    bad.start = R::TeleportStart(-10890.0f, -1700.0f, 90.5f, 0.0f);
    bad.start.seated = true;
    EXPECT_NE(ValidateScenario(bad, rows), "");
    bad = BossRow();
    bad.start = R::ObjectStart({194739});
    bad.start.seated = true;
    bad.start.staging = R::StagingLine{north, south};
    EXPECT_NE(ValidateScenario(bad, rows), "");

    Row plain = rows[0];
    plain.start.seated = true;
    EXPECT_NE(ValidateScenario(plain, rows), "");
    plain = rows[0];
    plain.start.staging = R::StagingLine{north, south};
    EXPECT_NE(ValidateScenario(plain, rows), "");
}

TEST(DcTestDungeonRegistryTest, ObsidianSanctumIsAWrathRaidRow)
{
    Row const* os = Find("os");
    ASSERT_NE(os, nullptr);
    EXPECT_EQ(os->mapId, 615u);
    EXPECT_EQ(os->recommendedLevel, 80u);
    EXPECT_EQ(os->heroicLevel, 0u);
    EXPECT_STREQ(os->wing, "");
    EXPECT_NEAR(os->x, 3228.58f, 0.01f);
    EXPECT_NEAR(os->y, 385.86f, 0.01f);
    EXPECT_FALSE(DcTestDungeonRegistry::IsScenario(*os));
    EXPECT_EQ(Find("615"), os);
}

TEST(DcTestDungeonRegistryTest, ObsidianSanctumScenarioRows)
{
    namespace R = DcTestDungeonRegistry;
    struct Expected
    {
        char const* token;
        std::uint32_t npc;
        char const* predicate;
        float homeX, homeY, homeZ;
    };
    std::vector<Expected> const expected = {
        {"os-sartharion", 28860, "bossState(0)==3", 3246.57f, 551.263f, 58.6164f},
        {"os-tenebron", 30452, "bossState(1)==3", 3239.07f, 657.235f, 86.8775f},
        {"os-shadron", 30451, "bossState(3)==3", 3363.06f, 525.28f, 98.362f},
        {"os-vesperon", 30449, "bossState(2)==3", 3145.68f, 520.71f, 89.7f},
    };
    std::vector<std::uint32_t> const trash = {30453, 30680, 30681, 30682};
    std::vector<std::uint32_t> const roster = {30452, 30451, 30449, 28860};
    for (Expected const& e : expected)
    {
        Row const* row = Find(e.token);
        ASSERT_NE(row, nullptr) << e.token;
        EXPECT_STREQ(row->scenarioOf, "os") << e.token;
        EXPECT_EQ(row->mapId, 615u) << e.token;
        EXPECT_EQ(row->focusEntries, (std::vector<std::uint32_t>{e.npc})) << e.token;
        EXPECT_EQ(R::DescribePredicate(row->success), e.predicate) << e.token;
        EXPECT_TRUE(R::SuccessIsKill(row->success)) << e.token;
        EXPECT_TRUE(row->preDone.empty()) << e.token;
        EXPECT_STREQ(R::StartStepName(row->start), "aggro") << e.token;
        EXPECT_TRUE(row->start.engageEntries.empty()) << e.token;
        EXPECT_EQ(row->overallTimeoutS, R::kRaidScenarioOverallTimeoutS) << e.token;
        EXPECT_EQ(row->clearRoomBeforeBoss, R::RoomClear::Off) << e.token;
        EXPECT_EQ(row->preDespawn, trash) << e.token;
        EXPECT_GT(std::hypot(row->x - e.homeX, row->y - e.homeY, row->z - e.homeZ), 44.0f) << e.token;
        EXPECT_EQ(ValidateScenario(*row, All(), &roster), "") << e.token;
    }
    std::vector<std::uint32_t> const withoutDrakes = {28860};
    EXPECT_NE(ValidateScenario(*Find("os-tenebron"), All(), &withoutDrakes), "");

    Row const* sartharion = Find("os-sartharion");
    EXPECT_GT(sartharion->x, 3220.0f);
    EXPECT_LT(sartharion->x, 3250.0f);
    EXPECT_GT(sartharion->y, 496.0f);
    EXPECT_LT(sartharion->y, 504.0f);

    for (std::uint32_t size : {25u, 10u})
    {
        DcRosterPick::Comp const* c = DcRosterPick::CompFor(sartharion->comps, size);
        ASSERT_NE(c, nullptr) << size;
        EXPECT_EQ(c->tanks, size == 25 ? 3u : 2u);
        EXPECT_EQ(c->healers, size == 25 ? 5u : 3u);
        ASSERT_EQ(c->needs.size(), 1u);
        EXPECT_EQ(c->needs[0].classId, 3u);
        EXPECT_EQ(DcRosterPick::ValidateComp(*c, size), "");
    }
    for (char const* token : {"os-tenebron", "os-shadron", "os-vesperon"})
        for (std::uint32_t size : {25u, 10u})
        {
            DcRosterPick::Comp const* c = DcRosterPick::CompFor(Find(token)->comps, size);
            ASSERT_NE(c, nullptr) << token << " " << size;
            EXPECT_EQ(c->tanks, 2u) << token;
            EXPECT_EQ(c->healers, size == 25 ? 4u : 2u) << token;
            EXPECT_TRUE(c->needs.empty()) << token;
        }
}

TEST(DcTestDungeonRegistryTest, EyeOfEternityIsAWrathRaidRow)
{
    Row const* eoe = Find("eoe");
    ASSERT_NE(eoe, nullptr);
    EXPECT_EQ(eoe->mapId, 616u);
    EXPECT_EQ(eoe->recommendedLevel, 80u);
    EXPECT_EQ(eoe->heroicLevel, 0u);
    EXPECT_STREQ(eoe->wing, "");
    EXPECT_NEAR(eoe->x, 728.06f, 0.01f);
    EXPECT_NEAR(eoe->y, 1329.03f, 0.01f);
    EXPECT_NEAR(eoe->z, 275.0f, 0.01f);
    EXPECT_FALSE(DcTestDungeonRegistry::IsScenario(*eoe));
    EXPECT_EQ(Find("616"), eoe);
}

TEST(DcTestDungeonRegistryTest, MalygosScenarioRow)
{
    namespace R = DcTestDungeonRegistry;
    Row const* malygos = Find("eoe-malygos");
    ASSERT_NE(malygos, nullptr);
    EXPECT_STREQ(malygos->scenarioOf, "eoe");
    EXPECT_EQ(malygos->mapId, 616u);
    EXPECT_EQ(malygos->focusEntries, (std::vector<std::uint32_t>{28859}));
    EXPECT_EQ(R::DescribePredicate(malygos->success), "bossState(0)==3");
    EXPECT_TRUE(R::SuccessIsKill(malygos->success));
    EXPECT_TRUE(malygos->preDone.empty());
    EXPECT_TRUE(malygos->preDespawn.empty());
    EXPECT_EQ(malygos->overallTimeoutS, R::kRaidScenarioOverallTimeoutS);
    EXPECT_EQ(malygos->clearRoomBeforeBoss, R::RoomClear::Off);

    ASSERT_TRUE(malygos->start.IsObject());
    EXPECT_STREQ(R::StartStepName(malygos->start), "object");
    EXPECT_EQ(malygos->start.objectEntries, (std::vector<std::uint32_t>{193958, 193960}));
    EXPECT_TRUE(malygos->useObjects.empty());

    Row const* eoe = Find("eoe");
    EXPECT_NEAR(malygos->x, eoe->x, 0.01f);
    EXPECT_NEAR(malygos->y, eoe->y, 0.01f);
    EXPECT_NEAR(malygos->z, eoe->z, 0.01f);

    std::vector<std::uint32_t> const roster = {28859};
    EXPECT_EQ(ValidateScenario(*malygos, All(), &roster), "");
    std::vector<std::uint32_t> const withoutHim = {31253};
    EXPECT_NE(ValidateScenario(*malygos, All(), &withoutHim), "");

    for (std::uint32_t size : {25u, 10u})
    {
        DcRosterPick::Comp const* c = DcRosterPick::CompFor(malygos->comps, size);
        ASSERT_NE(c, nullptr) << size;
        EXPECT_EQ(c->tanks, 2u);
        EXPECT_EQ(c->healers, size == 25 ? 5u : 3u);
        EXPECT_TRUE(c->needs.empty());
        EXPECT_EQ(DcRosterPick::ValidateComp(*c, size), "");
    }
}

TEST(DcTestDungeonRegistryTest, IcecrownCitadelIsAWrathRaidRow)
{
    Row const* icc = Find("icc");
    ASSERT_NE(icc, nullptr);
    EXPECT_EQ(icc->mapId, 631u);
    EXPECT_EQ(icc->recommendedLevel, 80u);
    EXPECT_EQ(icc->heroicLevel, 0u);
    EXPECT_STREQ(icc->wing, "");
    EXPECT_NEAR(icc->x, 76.86f, 0.01f);
    EXPECT_NEAR(icc->y, 2211.37f, 0.01f);
    EXPECT_FALSE(DcTestDungeonRegistry::IsScenario(*icc));
    EXPECT_EQ(Find("631"), icc);
}

TEST(DcTestDungeonRegistryTest, IcecrownCitadelScenarioRows)
{
    namespace R = DcTestDungeonRegistry;
    struct Expected
    {
        char const* token;
        std::vector<std::uint32_t> focus;
        std::uint32_t bossId;
        std::set<std::uint32_t> gate;
        char const* start;
    };
    std::vector<Expected> const expected = {
        {"icc-marrowgar", {36612}, 0, {}, "aggro"},
        {"icc-deathwhisper", {36855}, 1, {0}, "aggro"},
        {"icc-festergut", {36626}, 4, {0, 1, 2, 3}, "aggro"},
        {"icc-rotface", {36627}, 5, {0, 1, 2, 3}, "aggro"},
        {"icc-putricide", {36678}, 6, {0, 1, 2, 3, 4, 5}, "aggro"},
        {"icc-blood-prince-council", {37970, 37972, 37973}, 7, {0, 1, 2, 3}, "aggro"},
        {"icc-blood-queen", {37955}, 8, {0, 1, 2, 3, 7}, "aggro"},
        {"icc-valithria", {38752}, 10, {0, 1, 2, 3}, "aggro"},
        {"icc-lich-king", {36597}, 12, {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 13}, "gossip"},
    };
    std::vector<std::uint32_t> const roster = {36612, 36855, 37813, 36626, 36627, 36678, 37970,
                                               37972, 37973, 37955, 38752, 36597};
    for (Expected const& e : expected)
    {
        Row const* row = Find(e.token);
        ASSERT_NE(row, nullptr) << e.token;
        EXPECT_STREQ(row->scenarioOf, "icc") << e.token;
        EXPECT_EQ(row->mapId, 631u) << e.token;
        EXPECT_EQ(row->focusEntries, e.focus) << e.token;
        EXPECT_EQ(R::DescribePredicate(row->success), "bossState(" + std::to_string(e.bossId) + ")==3") << e.token;
        EXPECT_STREQ(R::StartStepName(row->start), e.start) << e.token;
        EXPECT_EQ(row->overallTimeoutS, R::kRaidScenarioOverallTimeoutS) << e.token;
        EXPECT_EQ(row->clearRoomBeforeBoss, R::RoomClear::Off) << e.token;
        ASSERT_EQ(row->preData.size(), 1u) << e.token;
        EXPECT_EQ(R::DescribeWrite(row->preData[0]), "setData(251,0)") << e.token;
        EXPECT_EQ(std::set<std::uint32_t>(row->preDone.begin(), row->preDone.end()), e.gate) << e.token;
        auto const deathwhisper = std::find(row->preDone.begin(), row->preDone.end(), 1u);
        auto const gunship = std::find(row->preDone.begin(), row->preDone.end(), 2u);
        if (gunship != row->preDone.end())
            EXPECT_LT(deathwhisper, gunship) << e.token;
        EXPECT_EQ(ValidateScenario(*row, All(), &roster), "") << e.token;
        for (std::uint32_t size : {25u, 10u})
        {
            DcRosterPick::Comp const* c = DcRosterPick::CompFor(row->comps, size);
            ASSERT_NE(c, nullptr) << e.token << " " << size;
            bool const thirdTank = size == 25 && std::string(e.token) == "icc-deathwhisper";
            EXPECT_EQ(c->tanks, thirdTank ? 3u : 2u) << e.token;
            EXPECT_EQ(c->healers, size == 25 ? 5u : 2u) << e.token;
        }
    }

    Row const* putricide = Find("icc-putricide");
    ASSERT_EQ(putricide->preState.size(), 1u);
    EXPECT_EQ(putricide->preState[0].bossId, 6u);
    EXPECT_EQ(putricide->preState[0].state, R::kEncounterNotStarted);
    EXPECT_TRUE(putricide->start.attackableFocus);
    EXPECT_EQ(putricide->preDespawn, (std::vector<std::uint32_t>{36626, 36627}));

    Row const* council = Find("icc-blood-prince-council");
    EXPECT_TRUE(council->start.attackableFocus);
    ASSERT_TRUE(council->enterAt.IsSet());
    EXPECT_GT(std::hypot(council->enterAt.x - 4686.46f, council->enterAt.y - 2769.38f), 100.0f);
    EXPECT_LT(std::hypot(council->x - 4686.46f, council->y - 2769.38f, council->z - 377.48f), 60.0f);
    for (Expected const& e : expected)
        if (std::string(e.token) != "icc-blood-prince-council")
            EXPECT_FALSE(Find(e.token)->enterAt.IsSet()) << e.token;

    EXPECT_EQ(Find("icc-blood-queen")->preDespawn, (std::vector<std::uint32_t>{37970, 37972, 37973, 38004}));
    EXPECT_EQ(Find("icc-valithria")->start.engageEntries, (std::vector<std::uint32_t>{37868}));

    Row const* lichKing = Find("icc-lich-king");
    EXPECT_EQ(lichKing->start.npcEntries, (std::vector<std::uint32_t>{38995}));
    ASSERT_EQ(lichKing->start.chains.size(), 1u);
    ASSERT_EQ(lichKing->start.chains[0].size(), 1u);
    EXPECT_EQ(lichKing->start.chains[0][0].menuId, 10993u);
    EXPECT_EQ(lichKing->start.chains[0][0].optionId, 0u);
}

TEST(DcTestDungeonRegistryTest, IcecrownCitadelSaurfangAndSindragosaScenarioRows)
{
    namespace R = DcTestDungeonRegistry;
    std::vector<std::uint32_t> const roster = {36612, 36855, 37813, 36626, 36627, 36678, 37970,
                                               37972, 37973, 37955, 38752, 36853, 36597};
    Row const* saurfang = Find("icc-deathbringer-saurfang");
    Row const* sindragosa = Find("icc-sindragosa");
    ASSERT_NE(saurfang, nullptr);
    ASSERT_NE(sindragosa, nullptr);
    for (Row const* row : {saurfang, sindragosa})
    {
        EXPECT_STREQ(row->scenarioOf, "icc") << row->token;
        EXPECT_EQ(row->mapId, 631u) << row->token;
        EXPECT_TRUE(R::SuccessIsKill(row->success)) << row->token;
        EXPECT_EQ(row->overallTimeoutS, R::kRaidScenarioOverallTimeoutS) << row->token;
        EXPECT_EQ(row->clearRoomBeforeBoss, R::RoomClear::Off) << row->token;
        ASSERT_EQ(row->preData.size(), 1u) << row->token;
        EXPECT_EQ(R::DescribeWrite(row->preData[0]), "setData(251,0)") << row->token;
        EXPECT_TRUE(row->preDespawn.empty()) << row->token;
        EXPECT_EQ(ValidateScenario(*row, All(), &roster), "") << row->token;
        auto const deathwhisper = std::find(row->preDone.begin(), row->preDone.end(), 1u);
        auto const gunship = std::find(row->preDone.begin(), row->preDone.end(), 2u);
        EXPECT_LT(deathwhisper, gunship) << row->token;
        for (std::uint32_t size : {25u, 10u})
        {
            DcRosterPick::Comp const* c = DcRosterPick::CompFor(row->comps, size);
            ASSERT_NE(c, nullptr) << row->token << " " << size;
            EXPECT_EQ(c->tanks, 2u) << row->token;
            EXPECT_EQ(c->healers, size == 25 ? 5u : 2u) << row->token;
        }
    }
    std::vector<std::uint32_t> const withoutSindragosa = {36612, 37813, 36597};
    EXPECT_NE(ValidateScenario(*sindragosa, All(), &withoutSindragosa).find("36853"), std::string::npos);

    EXPECT_EQ(saurfang->focusEntries, (std::vector<std::uint32_t>{37813}));
    EXPECT_EQ(R::DescribePredicate(saurfang->success), "bossState(3)==3");
    EXPECT_EQ(saurfang->preDone, (std::vector<std::uint32_t>{0, 1, 2}));
    EXPECT_TRUE(saurfang->replayEnter);
    EXPECT_TRUE(saurfang->preKill.empty());
    EXPECT_TRUE(saurfang->preState.empty());
    EXPECT_STREQ(R::StartStepName(saurfang->start), "gossip");
    EXPECT_FALSE(saurfang->start.engageAfterGossip);
    EXPECT_FALSE(saurfang->start.attackableFocus);
    EXPECT_FALSE(saurfang->start.summonsFocus);
    EXPECT_EQ(saurfang->start.npcEntries, (std::vector<std::uint32_t>{37200, 37187}));
    ASSERT_EQ(saurfang->start.chains.size(), 1u);
    ASSERT_EQ(saurfang->start.chains[0].size(), 1u);
    EXPECT_TRUE(saurfang->start.chains[0][0].scripted);
    EXPECT_EQ(saurfang->start.chains[0][0].optionId, 0u);
    EXPECT_FALSE(saurfang->enterAt.IsSet());
    EXPECT_GE(saurfang->x, -565.0f);
    EXPECT_LE(saurfang->x, -465.0f);
    EXPECT_GE(saurfang->y, 2160.0f);
    EXPECT_LE(saurfang->y, 2260.0f);

    EXPECT_EQ(sindragosa->focusEntries, (std::vector<std::uint32_t>{36853}));
    EXPECT_EQ(R::DescribePredicate(sindragosa->success), "bossState(11)==3");
    EXPECT_EQ(std::set<std::uint32_t>(sindragosa->preDone.begin(), sindragosa->preDone.end()),
              (std::set<std::uint32_t>{0, 1, 2, 3, 10, 13}));
    EXPECT_EQ(sindragosa->preKill, (std::vector<std::uint32_t>{37532, 37531, 37533, 37534}));
    ASSERT_EQ(sindragosa->preState.size(), 1u);
    EXPECT_EQ(sindragosa->preState[0].bossId, 11u);
    EXPECT_EQ(sindragosa->preState[0].state, R::kEncounterNotStarted);
    EXPECT_FALSE(sindragosa->focusHome.IsSet());
    EXPECT_FALSE(sindragosa->replayEnter);
    EXPECT_STREQ(R::StartStepName(sindragosa->start), "teleport");
    EXPECT_TRUE(sindragosa->start.attackableFocus);
    EXPECT_FALSE(sindragosa->start.focusOnEnter);
    EXPECT_TRUE(sindragosa->start.engageEntries.empty());

    auto const inLair = [](float x, float y, float z)
    {
        return std::abs(x - 4396.57f) <= 58.91f / 2 && std::abs(y - 2482.97f) <= 113.0f / 2 &&
               std::abs(z - 203.376f) <= 60.0f / 2;
    };
    auto const inBoundary = [](float x, float y)
    {
        float const dx = (x - 4418.6f) / 110.0f;
        float const dy = (y - 2484.0f) / 75.0f;
        return dx * dx + dy * dy <= 1.0f;
    };
    auto const offLanding = [](float x, float y, float z)
    {
        return std::hypot(x - 4419.19f, y - 2484.57f, z - 203.385f);
    };
    EXPECT_FALSE(inLair(sindragosa->x, sindragosa->y, sindragosa->z));
    EXPECT_TRUE(inBoundary(sindragosa->x, sindragosa->y));
    EXPECT_GT(offLanding(sindragosa->x, sindragosa->y, sindragosa->z), 30.0f);
    R::StartPoint const& balcony = sindragosa->start.point;
    EXPECT_FALSE(inLair(balcony.x, balcony.y, balcony.z));
    EXPECT_TRUE(inBoundary(balcony.x, balcony.y));
    EXPECT_GT(balcony.x, 4434.0f);
    EXPECT_GT(offLanding(balcony.x, balcony.y, balcony.z), 23.0f);
    R::StartPoint const& lair = sindragosa->start.tankPoint;
    EXPECT_TRUE(inLair(lair.x, lair.y, lair.z));
    EXPECT_TRUE(inBoundary(lair.x, lair.y));
    EXPECT_GT(offLanding(lair.x, lair.y, lair.z), 23.0f);
    ASSERT_TRUE(sindragosa->enterAt.IsSet());
    EXPECT_GT(offLanding(sindragosa->enterAt.x, sindragosa->enterAt.y, sindragosa->enterAt.z), 260.0f);
}

TEST(DcTestDungeonRegistryTest, IcecrownCitadelGunshipScenarioRow)
{
    namespace R = DcTestDungeonRegistry;
    Row const* gunship = Find("icc-gunship");
    ASSERT_NE(gunship, nullptr);
    EXPECT_STREQ(gunship->scenarioOf, "icc");
    EXPECT_EQ(gunship->mapId, 631u);
    EXPECT_TRUE(gunship->focusEntries.empty());
    EXPECT_EQ(R::DescribePredicate(gunship->success), "bossState(2)==3");
    EXPECT_TRUE(R::SuccessIsKill(gunship->success));
    EXPECT_EQ(gunship->preDone, (std::vector<std::uint32_t>{0, 1}));
    EXPECT_TRUE(gunship->preState.empty());
    EXPECT_TRUE(gunship->preKill.empty());
    EXPECT_TRUE(gunship->preDespawn.empty());
    EXPECT_FALSE(gunship->replayEnter);
    EXPECT_FALSE(gunship->enterAt.IsSet());
    EXPECT_EQ(gunship->overallTimeoutS, R::kRaidScenarioOverallTimeoutS);
    EXPECT_EQ(gunship->clearRoomBeforeBoss, R::RoomClear::Off);
    ASSERT_EQ(gunship->preData.size(), 1u);
    EXPECT_EQ(R::DescribeWrite(gunship->preData[0]), "setData(251,0)");

    EXPECT_LT(std::hypot(gunship->x + 437.078f, gunship->y - 2390.1f, gunship->z - 191.233f), 1.0f);

    R::StartStep const& start = gunship->start;
    EXPECT_STREQ(R::StartStepName(start), "gossip");
    EXPECT_EQ(start.npcEntries, (std::vector<std::uint32_t>{36948}));
    ASSERT_EQ(start.chains.size(), 1u);
    ASSERT_EQ(start.chains[0].size(), 1u);
    EXPECT_EQ(start.chains[0][0].menuId, 10875u);
    EXPECT_EQ(start.chains[0][0].optionId, 0u);
    EXPECT_FALSE(start.chains[0][0].scripted);
    EXPECT_FALSE(start.summonsFocus);
    EXPECT_FALSE(start.engageAfterGossip);
    EXPECT_FALSE(start.attackableFocus);
    EXPECT_FALSE(start.focusOnEnter);
    ASSERT_TRUE(start.BoardsTransport());
    EXPECT_EQ(*start.transportData, 2u);
    EXPECT_FLOAT_EQ(start.transportBoardOffset.x, 0.0f);
    EXPECT_FLOAT_EQ(start.transportBoardOffset.y, 0.0f);
    EXPECT_FLOAT_EQ(start.transportBoardOffset.z, 21.0f);
    EXPECT_EQ(start.equipItem, 49278u);
    EXPECT_EQ(start.equipItemWaitS, 90u);

    std::vector<std::uint32_t> const roster = {36612, 36855, 37813, 36626, 36627, 36678, 37970,
                                               37972, 37973, 37955, 38752, 36853, 36597};
    EXPECT_EQ(ValidateScenario(*gunship, All(), &roster), "");
    for (std::uint32_t size : {25u, 10u})
    {
        DcRosterPick::Comp const* c = DcRosterPick::CompFor(gunship->comps, size);
        ASSERT_NE(c, nullptr) << size;
        EXPECT_EQ(c->tanks, 2u) << size;
        EXPECT_EQ(c->healers, size == 25 ? 5u : 2u) << size;
    }

    for (Row const& row : All())
        if (std::string(row.token) != "icc-gunship")
        {
            EXPECT_FALSE(row.start.BoardsTransport()) << row.token;
            EXPECT_EQ(row.start.equipItem, 0u) << row.token;
            EXPECT_FALSE(row.focusEntries.empty() && row.focusSpawns.empty() && IsScenario(row)) << row.token;
        }
}

TEST(DcTestDungeonRegistryTest, RubySanctumIsAWrathRaidRow)
{
    Row const* rs = Find("rs");
    ASSERT_NE(rs, nullptr);
    EXPECT_EQ(rs->mapId, 724u);
    EXPECT_EQ(rs->recommendedLevel, 80u);
    EXPECT_EQ(rs->heroicLevel, 0u);
    EXPECT_NEAR(rs->x, 3274.0f, 0.01f);
    EXPECT_NEAR(rs->y, 533.53f, 0.01f);
    EXPECT_FALSE(IsScenario(*rs));
    EXPECT_EQ(Find("724"), rs);
}

TEST(DcTestDungeonRegistryTest, RubySanctumBossScenarioRows)
{
    namespace R = DcTestDungeonRegistry;
    struct Expected
    {
        char const* token;
        std::uint32_t npc;
        std::uint32_t bossId;
        std::vector<std::uint32_t> preDone;
        std::vector<std::uint32_t> gone;
        bool attackable;
        std::uint32_t firstPullAfterS;
        float homeX, homeY;
    };
    std::vector<std::uint32_t> const trash = {40417, 40419, 40421, 40423};
    std::vector<Expected> const expected = {
        {"rs-baltharus", 39751, 0, {}, {}, false, 0, 3153.06f, 389.49f},
        {"rs-saviana", 39747, 2, {}, {}, false, 0, 3151.39f, 636.85f},
        {"rs-zarithrian", 39746, 1, {0, 2}, {39751, 39747}, true, 0, 3049.7f, 528.13f},
        {"rs-halion", 39863, 6, {0, 2, 1}, {39751, 39747, 39746}, true, 45, 3156.04f, 533.27f},
    };
    std::vector<std::uint32_t> const roster = {39751, 39747, 39746, 39863};
    for (Expected const& e : expected)
    {
        Row const* row = Find(e.token);
        ASSERT_NE(row, nullptr) << e.token;
        EXPECT_STREQ(row->scenarioOf, "rs") << e.token;
        EXPECT_EQ(row->mapId, 724u) << e.token;
        EXPECT_EQ(row->focusEntries, (std::vector<std::uint32_t>{e.npc})) << e.token;
        EXPECT_TRUE(row->focusSpawns.empty()) << e.token;
        EXPECT_EQ(R::DescribePredicate(row->success), "bossState(" + std::to_string(e.bossId) + ")==3") << e.token;
        EXPECT_EQ(row->successGraceS, 0u) << e.token;
        EXPECT_EQ(row->preDone, e.preDone) << e.token;
        std::vector<std::uint32_t> despawned = trash;
        despawned.insert(despawned.end(), e.gone.begin(), e.gone.end());
        EXPECT_EQ(row->preDespawn, despawned) << e.token;
        EXPECT_TRUE(row->preData.empty()) << e.token;
        EXPECT_STREQ(R::StartStepName(row->start), "aggro") << e.token;
        EXPECT_EQ(row->start.attackableFocus, e.attackable) << e.token;
        EXPECT_EQ(row->firstPullAfterS, e.firstPullAfterS) << e.token;
        EXPECT_EQ(row->overallTimeoutS, R::kRaidScenarioOverallTimeoutS) << e.token;
        EXPECT_EQ(row->clearRoomBeforeBoss, R::RoomClear::Off) << e.token;
        EXPECT_GT(std::hypot(row->x - e.homeX, row->y - e.homeY), 30.0f) << e.token;
        EXPECT_EQ(ValidateScenario(*row, All(), &roster), "") << e.token;

        for (bool const heroic : {false, true})
            for (std::uint32_t size : {25u, 10u})
            {
                DcRosterPick::Comp const* c = DcRosterPick::CompFor(row->comps, size, heroic);
                ASSERT_NE(c, nullptr) << e.token << " " << size;
                bool const halionHeroic = heroic && e.npc == 39863;
                EXPECT_EQ(c->tanks, halionHeroic && size == 25 ? 3u : 2u) << e.token << " " << size;
                EXPECT_EQ(c->healers, size == 25 ? 5u : (halionHeroic ? 3u : 2u)) << e.token << " " << size;
                EXPECT_EQ(DcRosterPick::ValidateComp(*c, size), "") << e.token << " " << size;
            }
    }

    auto const needs = [](char const* token, std::uint32_t size, bool heroic)
    {
        std::map<std::uint32_t, std::uint32_t> perClass;
        for (DcRosterPick::Need const& n : DcRosterPick::CompFor(Find(token)->comps, size, heroic)->needs)
            perClass[n.classId] = n.count;
        return perClass;
    };
    using Needs = std::map<std::uint32_t, std::uint32_t>;
    EXPECT_EQ(needs("rs-halion", 25, false), (Needs{{3, 2}, {7, 2}}));
    EXPECT_EQ(needs("rs-halion", 25, true), (Needs{{3, 2}, {7, 2}}));
    EXPECT_EQ(needs("rs-halion", 10, false), Needs{});
    EXPECT_EQ(needs("rs-halion", 10, true), (Needs{{7, 2}}));
    EXPECT_EQ(needs("rs-saviana", 10, false), (Needs{{3, 1}}));
    EXPECT_EQ(needs("rs-saviana", 25, false), (Needs{{3, 1}}));
}

TEST(DcTestDungeonRegistryTest, RubySanctumTrashRowsPullOnePackEach)
{
    namespace R = DcTestDungeonRegistry;
    struct Spawn
    {
        std::uint32_t id;
        float x, y;
    };
    std::vector<std::pair<char const*, std::vector<Spawn>>> const expected = {
        {"rs-trash-b",
         {{202824, 3100.12f, 577.726f}, {202801, 3092.8f, 580.957f}, {202802, 3097.23f, 585.186f},
          {202812, 3103.34f, 585.104f}, {202813, 3107.57f, 580.652f}}},
        {"rs-trash-e", {{202816, 3254.51f, 471.26f}, {202807, 3248.99f, 481.622f}, {202808, 3262.91f, 479.628f}}},
        {"rs-trash-f", {{202817, 3268.57f, 589.602f}, {202818, 3280.63f, 596.832f}, {202809, 3269.8f, 601.389f}}},
        {"rs-trash-g", {{202819, 3031.67f, 448.925f}, {202820, 3047.01f, 464.252f}}},
    };
    std::vector<std::uint32_t> const roster = {39751, 39747, 39746, 39863};
    std::set<std::uint32_t> pulled;
    for (auto const& [token, spawns] : expected)
    {
        Row const* row = Find(token);
        ASSERT_NE(row, nullptr) << token;
        EXPECT_STREQ(row->scenarioOf, "rs") << token;
        EXPECT_EQ(row->mapId, 724u) << token;
        EXPECT_TRUE(row->focusEntries.empty()) << token;
        std::vector<std::uint32_t> ids;
        for (Spawn const& s : spawns)
        {
            ids.push_back(s.id);
            EXPECT_TRUE(pulled.insert(s.id).second) << token << " " << s.id;
            EXPECT_GT(std::hypot(row->x - s.x, row->y - s.y), 35.0f) << token << " " << s.id;
        }
        EXPECT_EQ(row->focusSpawns, ids) << token;
        EXPECT_EQ(R::DescribePredicate(row->success), "focusSpawnsDead") << token;
        EXPECT_GT(row->successGraceS, 0u) << token;
        EXPECT_EQ(row->preDespawn, (std::vector<std::uint32_t>{40417, 40419, 40421, 40423})) << token;
        EXPECT_TRUE(row->preDone.empty()) << token;
        EXPECT_STREQ(R::StartStepName(row->start), "aggro") << token;
        EXPECT_EQ(row->clearRoomBeforeBoss, R::RoomClear::Off) << token;
        EXPECT_EQ(ValidateScenario(*row, All(), &roster), "") << token;
        EXPECT_EQ(DcRosterPick::CompFor(row->comps, 25)->healers, 5u) << token;
        EXPECT_EQ(DcRosterPick::CompFor(row->comps, 10)->healers, 2u) << token;
    }
    for (Row const& row : All())
        if (std::string(row.token).rfind("rs-trash-", 0) != 0)
            EXPECT_TRUE(row.focusSpawns.empty()) << row.token;
}

TEST(DcTestDungeonRegistryTest, OnlyIcecrownCitadelBossRowsCarryTheHeroicZoneBuff)
{
    std::size_t buffed = 0;
    for (Row const& row : All())
    {
        bool const iccBoss = row.scenarioOf && std::string(row.scenarioOf) == "icc";
        if (!iccBoss)
        {
            EXPECT_FALSE(row.heroicZoneBuff.IsSet()) << row.token;
            continue;
        }
        ++buffed;
        EXPECT_EQ(row.heroicZoneBuff.alliance, 73828u) << row.token;
        EXPECT_EQ(row.heroicZoneBuff.horde, 73822u) << row.token;
    }
    EXPECT_EQ(buffed, 12u);
    EXPECT_FALSE(Find("icc")->heroicZoneBuff.IsSet());
}

TEST(DcTestDungeonRegistryTest, HeroicZoneBuffNeedsASpellForBothFactions)
{
    Row r = *Find("icc-marrowgar");
    EXPECT_EQ(ValidateScenario(r, All()), "");

    r.heroicZoneBuff.horde = 0;
    EXPECT_NE(ValidateScenario(r, All()).find("one faction"), std::string::npos);

    r.heroicZoneBuff = {0, 73822};
    EXPECT_NE(ValidateScenario(r, All()).find("one faction"), std::string::npos);

    r.heroicZoneBuff = {};
    EXPECT_EQ(ValidateScenario(r, All()), "");
}
