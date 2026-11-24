/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "gtest/gtest.h"

#include <string>
#include <utility>

#include "TestRun/DcRosterPool.h"

using namespace DcRosterPool;

namespace
{
    char const* const kTemplate =
        "# uld pool\n"
        "ilvl = 226\n"
        "tier = 14   # Ulduar\n"
        "\n"
        "member = paladin, prot pve, draenei, male\n"
        "member = Death Knight, Blood PVE, dwarf, female\n"
        "member = priest, disc pve, Night Elf, f, Healbot\n";

    Template Parsed(char const* text = kTemplate, std::string const& pool = "uld")
    {
        TemplateParse const p = ParseTemplate(text, pool);
        EXPECT_TRUE(p.ok) << p.err;
        return p.tmpl;
    }

    std::string ErrorOf(std::string const& text, std::string const& pool = "uld")
    {
        TemplateParse const p = ParseTemplate(text, pool);
        EXPECT_FALSE(p.ok);
        return p.err;
    }

    MemberRecord Member(std::uint32_t index, std::uint8_t classId, std::string spec, std::uint8_t race,
                        bool provisioned = true)
    {
        MemberRecord m;
        m.index = index;
        m.name = "Uld" + std::to_string(index);
        m.guid = 1000 + index;
        m.account = "dcrosteruld1";
        m.classId = classId;
        m.spec = std::move(spec);
        m.race = race;
        m.level = 80;
        m.ilvl = 226.f;
        m.provisioned = provisioned;
        return m;
    }
}

TEST(DcRosterPool, TokensReadLooselyAndPrintCanonically)
{
    EXPECT_EQ(ParseClass("Death Knight"), 6);
    EXPECT_EQ(ParseClass("deathknight"), 6);
    EXPECT_EQ(ParseClass("dk"), 6);
    EXPECT_EQ(ParseClass("Druid"), 11);
    EXPECT_EQ(ParseClass("monk"), 0);
    EXPECT_STREQ(ClassName(6), "deathknight");

    EXPECT_EQ(ParseRace("night elf"), 4);
    EXPECT_EQ(ParseRace("Night_Elf"), 4);
    EXPECT_EQ(ParseRace("draenei"), 11);
    EXPECT_EQ(ParseRace("forsaken"), 5);
    EXPECT_EQ(ParseRace("pandaren"), 0);
    EXPECT_STREQ(RaceName(4), "nightelf");

    EXPECT_EQ(ParseGender("male"), 0);
    EXPECT_EQ(ParseGender("F"), 1);
    EXPECT_EQ(ParseGender("other"), -1);
}

TEST(DcRosterPool, RaceClassPairsFollowWrath)
{
    EXPECT_TRUE(IsValidRaceClass(11, 2));   // draenei paladin
    EXPECT_TRUE(IsValidRaceClass(4, 11));   // night elf druid
    EXPECT_TRUE(IsValidRaceClass(7, 6));    // gnome death knight
    EXPECT_FALSE(IsValidRaceClass(7, 2));   // gnome paladin
    EXPECT_FALSE(IsValidRaceClass(1, 11));  // human druid
    EXPECT_FALSE(IsValidRaceClass(3, 7));   // dwarf shaman
    EXPECT_TRUE(IsAllianceRace(11));
    EXPECT_FALSE(IsAllianceRace(10));
}

TEST(DcRosterPool, PoolNamesFitTheAccountName)
{
    EXPECT_EQ(ValidatePoolName("uld"), "");
    EXPECT_EQ(ValidatePoolName("toc"), "");
    EXPECT_EQ(ValidatePoolName("naxx25"), "");
    EXPECT_NE(ValidatePoolName(""), "");
    EXPECT_NE(ValidatePoolName("Uld"), "");
    EXPECT_NE(ValidatePoolName("1uld"), "");
    EXPECT_NE(ValidatePoolName("uld-25"), "");
    EXPECT_NE(ValidatePoolName("toolong"), "");
}

TEST(DcRosterPool, TemplateParsesWithDefaults)
{
    Template const t = Parsed();
    EXPECT_EQ(t.pool, "uld");
    EXPECT_EQ(t.ilvl, 226u);
    EXPECT_EQ(t.tier, 14u);
    EXPECT_EQ(t.level, 80u);
    EXPECT_EQ(t.quality, 4u);
    EXPECT_EQ(t.namePrefix, "Uld");
    ASSERT_EQ(t.members.size(), 3u);
    EXPECT_EQ(t.members[0].classId, 2);
    EXPECT_EQ(t.members[0].spec, "prot pve");
    EXPECT_EQ(t.members[0].race, 11);
    EXPECT_EQ(t.members[0].gender, 0);
    EXPECT_EQ(t.members[1].classId, 6);
    EXPECT_EQ(t.members[1].spec, "blood pve");
    EXPECT_EQ(t.members[1].gender, 1);
    EXPECT_EQ(t.members[2].name, "Healbot");
}

TEST(DcRosterPool, TemplateOptionalKeys)
{
    Template const t = Parsed("ilvl=245\nlevel = 80\nquality = rare\nnames = toc\n"
                              "member = warrior, prot pve, human, m\n",
                              "toc");
    EXPECT_EQ(t.ilvl, 245u);
    EXPECT_EQ(t.quality, 3u);
    EXPECT_EQ(t.namePrefix, "Toc");
}

TEST(DcRosterPool, TemplateErrorsNameTheLine)
{
    EXPECT_NE(ErrorOf("tier = 14\nmember = paladin, prot pve, draenei, male\n").find("ilvl"), std::string::npos);
    EXPECT_NE(ErrorOf("ilvl = 226\n").find("member"), std::string::npos);
    EXPECT_EQ(ErrorOf("ilvl = 226\nspeed = 3\n").rfind("line 2:", 0), 0u);
    EXPECT_EQ(ErrorOf("ilvl = 226\nilvl = 232\n").rfind("line 2:", 0), 0u);
    EXPECT_EQ(ErrorOf("ilvl = 226\nmember = paladin, prot pve, draenei\n").rfind("line 2:", 0), 0u);
    EXPECT_NE(ErrorOf("ilvl = 226\nmember = paladin, prot pve, gnome, male\n").find("gnome"), std::string::npos);
    EXPECT_NE(ErrorOf("ilvl = 226\nmember = monk, brew, human, male\n").find("monk"), std::string::npos);
    EXPECT_NE(ErrorOf("ilvl = 0\nmember = mage, fire pve, human, male\n").find("ilvl"), std::string::npos);
    EXPECT_NE(ErrorOf("ilvl = 226\ntier = 19\nmember = mage, fire pve, human, male\n").find("tier"),
              std::string::npos);
    EXPECT_NE(ErrorOf("ilvl = 226\nmember = mage, fire pve, human, male, Bad1\n").find("Bad1"), std::string::npos);
    EXPECT_NE(ErrorOf("ilvl = 226\nnames = Ul d\nmember = mage, fire pve, human, male\n").find("names"),
              std::string::npos);
    EXPECT_EQ(ErrorOf("ilvl = 226\nmember\n").rfind("line 2:", 0), 0u);
    EXPECT_EQ(ErrorOf("ilvl = 226 # target\nilvl226\n").rfind("line 2:", 0), 0u);
}

TEST(DcRosterPool, TemplateKeepsOneFaction)
{
    std::string const err = ErrorOf("ilvl = 226\nmember = paladin, prot pve, draenei, male\n"
                                    "member = shaman, resto pve, orc, male\n");
    EXPECT_EQ(err.rfind("line 3:", 0), 0u) << err;
}

TEST(DcRosterPool, DeathKnightsNeedTheirStartLevel)
{
    EXPECT_NE(ErrorOf("ilvl = 100\nlevel = 50\nmember = deathknight, blood pve, human, male\n").find("55"),
              std::string::npos);
    Parsed("ilvl = 200\nlevel = 55\nmember = deathknight, blood pve, human, male\n");
}

TEST(DcRosterPool, ExplicitNameMayNotShadowAGeneratedOne)
{
    std::string const err = ErrorOf("ilvl = 226\nmember = mage, fire pve, human, male\n"
                                    "member = mage, frost pve, human, male, Uldaa\n");
    EXPECT_NE(err.find("Uldaa"), std::string::npos) << err;
}

TEST(DcRosterPool, AccountsHoldTenMembers)
{
    EXPECT_EQ(AccountName("uld", 0), "dcrosteruld1");
    EXPECT_EQ(AccountName("uld", 9), "dcrosteruld1");
    EXPECT_EQ(AccountName("uld", 10), "dcrosteruld2");
    EXPECT_EQ(AccountName("toc", 27), "dcrostertoc3");
    EXPECT_LE(AccountName("naxx25", kMaxMembers - 1).size(), 17u);  // MAX_ACCOUNT_STR
}

TEST(DcRosterPool, RandomBotPrefixClashIsCaseBlind)
{
    EXPECT_FALSE(AccountClashesWithPrefix("dcrosteruld1", "rndbot"));
    EXPECT_TRUE(AccountClashesWithPrefix("dcrosteruld1", "DC"));
    EXPECT_TRUE(AccountClashesWithPrefix("dcrosteruld1", "dcroster"));
    EXPECT_FALSE(AccountClashesWithPrefix("dcrosteruld1", ""));
    EXPECT_FALSE(AccountClashesWithPrefix("dc", "dcroster"));
}

TEST(DcRosterPool, GeneratedNamesAreLettersOnlyAndStable)
{
    Template const t = Parsed();
    EXPECT_EQ(MemberName(t, 0, 0), "Uldaa");
    EXPECT_EQ(MemberName(t, 1, 0), "Uldab");
    EXPECT_EQ(MemberName(t, 0, 2), "Uldaab");
    EXPECT_EQ(MemberName(t, 0, kNameAttempts), "");
    // a name from the template has no fallback
    EXPECT_EQ(MemberName(t, 2, 0), "Healbot");
    EXPECT_EQ(MemberName(t, 2, 1), "");
    EXPECT_EQ(MemberName(t, 3, 0), "");

    Template big = t;
    big.members.resize(30, t.members[0]);
    EXPECT_EQ(MemberName(big, 26, 0), "Uldba");
    EXPECT_EQ(MemberName(big, 29, 0), "Uldbd");
}

TEST(DcRosterPool, RecordRoundTrips)
{
    Record rec;
    rec.pool = "uld";
    rec.ilvl = 226;
    rec.tier = 14;
    rec.updatedAtMs = 1763712000123ull;
    rec.members.push_back(Member(0, 2, "prot pve", 11));
    rec.members.back().role = "tank";
    rec.members.back().ilvl = 226.4f;
    rec.members.back().cap = 231;
    rec.members.back().gender = 1;
    rec.members.push_back(Member(1, 6, "blood pve", 3, false));

    Record back;
    std::string err;
    ASSERT_TRUE(FromJson(ToJson(rec), back, &err)) << err << "\n" << ToJson(rec);
    EXPECT_EQ(back.pool, "uld");
    EXPECT_EQ(back.ilvl, 226u);
    EXPECT_EQ(back.tier, 14u);
    EXPECT_EQ(back.updatedAtMs, 1763712000123ull);
    ASSERT_EQ(back.members.size(), 2u);
    EXPECT_EQ(back.members[0].name, "Uld0");
    EXPECT_EQ(back.members[0].guid, 1000u);
    EXPECT_EQ(back.members[0].classId, 2);
    EXPECT_EQ(back.members[0].race, 11);
    EXPECT_EQ(back.members[0].gender, 1);
    EXPECT_EQ(back.members[0].role, "tank");
    EXPECT_NEAR(back.members[0].ilvl, 226.4f, 0.01f);
    EXPECT_EQ(back.members[0].cap, 231u);
    EXPECT_TRUE(back.members[0].provisioned);
    EXPECT_FALSE(back.members[1].provisioned);
    EXPECT_EQ(back.members[1].spec, "blood pve");
}

TEST(DcRosterPool, RecordAverageCountsGearedMembersOnly)
{
    Record rec;
    rec.members.push_back(Member(0, 2, "prot pve", 11));
    rec.members.push_back(Member(1, 8, "fire pve", 1));
    rec.members.back().ilvl = 230.f;
    rec.members.push_back(Member(2, 8, "frost pve", 1, false));
    rec.members.back().ilvl = 0.f;
    EXPECT_NEAR(rec.AverageIlvl(), 228.f, 0.01f);
    EXPECT_EQ(Record{}.AverageIlvl(), 0.f);
}

TEST(DcRosterPool, UpsertKeepsIndexOrder)
{
    Record rec;
    rec.Upsert(5).name = "five";
    rec.Upsert(1).name = "one";
    rec.Upsert(3).name = "three";
    rec.Upsert(1).name = "uno";
    ASSERT_EQ(rec.members.size(), 3u);
    EXPECT_EQ(rec.members[0].name, "uno");
    EXPECT_EQ(rec.members[1].index, 3u);
    EXPECT_EQ(rec.members[2].index, 5u);
}

TEST(DcRosterPool, BrokenRecordsAreRefused)
{
    Record rec;
    std::string err;
    EXPECT_FALSE(FromJson("{not json", rec, &err));
    EXPECT_FALSE(FromJson("{\"pool\":\"uld\"}", rec, &err));
    EXPECT_FALSE(FromJson("{\"pool\":\"uld\",\"members\":[{\"index\":0,\"class\":\"mage\",\"race\":\"human\"},"
                          "{\"index\":0,\"class\":\"mage\",\"race\":\"human\"}]}",
                          rec, &err));
    EXPECT_NE(err.find("twice"), std::string::npos);
    EXPECT_FALSE(FromJson("{\"pool\":\"uld\",\"members\":[{\"index\":0,\"class\":\"monk\",\"race\":\"human\"}]}",
                          rec, &err));
}

TEST(DcRosterPool, CreateBuildsWhatTheRecordLacks)
{
    Template const t = Parsed();
    WorkPlan const fresh = PlanCreate(t, Record{});
    ASSERT_TRUE(fresh.ok) << fresh.err;
    ASSERT_EQ(fresh.work.size(), 3u);
    for (Work const& w : fresh.work)
    {
        EXPECT_TRUE(w.needsCharacter);
        EXPECT_TRUE(w.fullRoll);
    }

    Record rec;
    rec.pool = "uld";
    rec.members.push_back(Member(0, 2, "prot pve", 11));        // done
    rec.members.push_back(Member(1, 6, "frost pve", 3));        // spec changed
    rec.members.back().gender = 1;
    WorkPlan const resume = PlanCreate(t, rec);
    ASSERT_TRUE(resume.ok) << resume.err;
    ASSERT_EQ(resume.work.size(), 2u);
    EXPECT_EQ(resume.work[0].index, 1u);
    EXPECT_FALSE(resume.work[0].needsCharacter);
    EXPECT_TRUE(resume.work[0].fullRoll);
    EXPECT_EQ(resume.work[1].index, 2u);
    EXPECT_TRUE(resume.work[1].needsCharacter);

    rec.members[1].spec = "blood pve";
    rec.members[1].provisioned = false;
    WorkPlan const unfinished = PlanCreate(t, rec);
    ASSERT_TRUE(unfinished.ok);
    EXPECT_EQ(unfinished.work[0].index, 1u);
    EXPECT_TRUE(unfinished.work[0].fullRoll);
}

TEST(DcRosterPool, CreateRefusesAChangedCharacter)
{
    Template const t = Parsed();
    Record rec;
    rec.members.push_back(Member(0, 2, "prot pve", 1));  // a human, the template says draenei
    WorkPlan const plan = PlanCreate(t, rec);
    EXPECT_FALSE(plan.ok);
    EXPECT_TRUE(plan.work.empty());
    EXPECT_NE(plan.err.find("draenei"), std::string::npos) << plan.err;
}

TEST(DcRosterPool, GearTakesEveryMemberWithACharacter)
{
    Record rec;
    rec.pool = "uld";
    rec.members.push_back(Member(0, 2, "prot pve", 11));
    rec.members.push_back(Member(1, 6, "blood pve", 3, false));
    rec.members.push_back(Member(2, 5, "disc pve", 4));
    rec.members.back().guid = 0;
    WorkPlan const plan = PlanGear(rec);
    ASSERT_TRUE(plan.ok);
    ASSERT_EQ(plan.work.size(), 2u);
    EXPECT_FALSE(plan.work[0].fullRoll);
    EXPECT_FALSE(plan.work[1].needsCharacter);
    EXPECT_TRUE(plan.work[1].fullRoll);  // never finished its create

    rec.members.clear();
    EXPECT_FALSE(PlanGear(rec).ok);
}

TEST(DcRosterPool, RespecTakesGearedDeathKnightsOnly)
{
    Record rec;
    rec.pool = "uld";
    rec.members.push_back(Member(0, 2, "prot pve", 11));
    rec.members.push_back(Member(1, 6, "frost pve", 1));
    rec.members.push_back(Member(2, 6, "blood pve", 3, false));  // create never finished
    rec.members.push_back(Member(3, 6, "unholy pve", 3));
    rec.members.back().guid = 0;
    rec.members.push_back(Member(4, 6, "blood pve", 3));
    WorkPlan const plan = PlanRespec(rec);
    ASSERT_TRUE(plan.ok);
    ASSERT_EQ(plan.work.size(), 2u);
    EXPECT_EQ(plan.work[0].index, 1u);
    EXPECT_EQ(plan.work[1].index, 4u);
    for (Work const& w : plan.work)
    {
        EXPECT_FALSE(w.needsCharacter);
        EXPECT_FALSE(w.fullRoll);
    }

    Record noDk;
    noDk.members.push_back(Member(0, 2, "prot pve", 11));
    WorkPlan const none = PlanRespec(noDk);
    EXPECT_TRUE(none.ok);
    EXPECT_TRUE(none.work.empty());
}

TEST(DcRosterPool, ProfessionsTakeEveryGearedMember)
{
    Record rec;
    rec.pool = "uld";
    rec.members.push_back(Member(0, 2, "prot pve", 11));
    rec.members.push_back(Member(1, 6, "blood pve", 3, false));
    rec.members.push_back(Member(2, 5, "disc pve", 4));
    rec.members.back().guid = 0;
    rec.members.push_back(Member(3, 6, "frost pve", 1));
    WorkPlan const plan = PlanProfessions(rec);
    ASSERT_TRUE(plan.ok);
    ASSERT_EQ(plan.work.size(), 2u);
    EXPECT_EQ(plan.work[0].index, 0u);
    EXPECT_EQ(plan.work[1].index, 3u);
    for (Work const& w : plan.work)
    {
        EXPECT_FALSE(w.needsCharacter);
        EXPECT_FALSE(w.fullRoll);
    }

    Record empty;
    WorkPlan const none = PlanProfessions(empty);
    EXPECT_TRUE(none.ok);
    EXPECT_TRUE(none.work.empty());
}

TEST(DcRosterPool, DeathKnightsLeaveEbonHoldBeforeTheirTalents)
{
    Placement const fresh = PlanPlacement(kDeathKnightClass, kEbonHoldMap, kEbonHoldMap);
    EXPECT_TRUE(fresh.move);
    EXPECT_TRUE(fresh.rebind);

    // sent home by a run's teardown
    Placement const boundThere = PlanPlacement(kDeathKnightClass, 0, kEbonHoldMap);
    EXPECT_TRUE(boundThere.move);
    EXPECT_TRUE(boundThere.rebind);

    Placement const standingThere = PlanPlacement(kDeathKnightClass, kEbonHoldMap, 0);
    EXPECT_TRUE(standingThere.move);
    EXPECT_FALSE(standingThere.rebind);

    Placement const settled = PlanPlacement(kDeathKnightClass, 0, 0);
    EXPECT_FALSE(settled.move);
    EXPECT_FALSE(settled.rebind);

    // nobody else is limited there
    Placement const paladin = PlanPlacement(2, kEbonHoldMap, kEbonHoldMap);
    EXPECT_FALSE(paladin.move);
    EXPECT_FALSE(paladin.rebind);
}

TEST(DcRosterPool, RespecReportNamesWhatChanged)
{
    RespecOutcome o;
    o.index = 12;
    o.name = "Uldxam";
    o.spec = "blood pve";
    o.roleBefore = "tank";
    o.roleAfter = "tank";
    o.mapBefore = kEbonHoldMap;
    o.mapAfter = 0;
    o.homeBefore = kEbonHoldMap;
    o.homeAfter = 0;
    o.talentsBefore = 25;
    o.talentsAfter = 71;
    o.allowance = 71;
    EXPECT_TRUE(RespecComplete(o));
    EXPECT_EQ(DescribeRespec(o),
              "#13 Uldxam (blood pve, tank): map 609 -> 0, homebind 609 -> 0, talents 25 -> 71 of 71");

    o.mapBefore = 0;
    o.homeBefore = 0;
    o.talentsBefore = 71;
    o.roleBefore = "dps";
    EXPECT_EQ(DescribeRespec(o),
              "#13 Uldxam (blood pve, tank): map 0, homebind 0, talents 71 -> 71 of 71, recorded role was dps");

    o.roleBefore = "tank";
    o.talentsAfter = 68;
    EXPECT_FALSE(RespecComplete(o));
    EXPECT_NE(DescribeRespec(o).find("3 points unspent"), std::string::npos) << DescribeRespec(o);

    o.talentsAfter = 71;
    o.homeAfter = kEbonHoldMap;
    EXPECT_FALSE(RespecComplete(o));
    EXPECT_NE(DescribeRespec(o).find("still on Ebon Hold"), std::string::npos) << DescribeRespec(o);

    RespecOutcome const unset;
    EXPECT_FALSE(RespecComplete(unset));
}

TEST(DcRosterPool, FileNames)
{
    EXPECT_EQ(TemplateFile("uld"), "dc_roster_uld.conf");
    EXPECT_EQ(RecordFile("toc"), "dc_roster_toc.json");
}
