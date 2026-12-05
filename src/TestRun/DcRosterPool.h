/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCROSTERPOOL_H
#define _PLAYERBOT_DCROSTERPOOL_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A roster pool: a fixed set of characters on dcroster<pool><n> accounts, geared once, that
// `.dc test start ... roster=<pool>` picks its party from. Engine-free: the template file,
// the record file and the naming rules. DcRosterManager does the engine work.
//
// Template, dc_roster_<pool>.conf:
//   ilvl = 226                    target average item level (required)
//   tier = 14                     progression tier held on every member, 0 leaves it alone
//   level = 80                    default 80
//   quality = epic                highest item quality the gear pass may pick, default epic
//   names = Uld                   letters, prefix of generated character names, default the pool
//   member = paladin, prot pve, draenei, male[, Name]
// One member line per character, in the order they are created. Spec is a
// Playerbots.PremadeSpecName of the class. `#` starts a comment.
namespace DcRosterPool
{
    inline constexpr std::size_t kCharsPerAccount = 10;
    inline constexpr std::size_t kMaxMembers = 80;
    inline constexpr std::size_t kMaxPoolName = 6;  // keeps dcroster<pool><n> under MAX_ACCOUNT_STR
    inline constexpr std::size_t kMaxNamePrefix = 9;
    inline constexpr std::uint32_t kMaxTier = 18;
    inline constexpr std::uint32_t kNameAttempts = 27;
    inline constexpr std::uint32_t kDeathKnightMinLevel = 55;
    inline constexpr std::uint8_t kDeathKnightClass = 6;
    inline constexpr std::uint32_t kEbonHoldMap = 609;

    // "warrior" .. "druid", the tokens DcBotProvisioning::ClassToken prints. 0 when unknown.
    std::uint8_t ParseClass(std::string_view text);
    char const* ClassName(std::uint8_t classId);
    // "human", "nightelf" / "night elf", "draenei", ... 0 when unknown.
    std::uint8_t ParseRace(std::string_view text);
    char const* RaceName(std::uint8_t race);
    // 0 male, 1 female, -1 unknown
    int ParseGender(std::string_view text);
    char const* GenderName(std::uint8_t gender);

    bool IsValidRaceClass(std::uint8_t race, std::uint8_t classId);
    bool IsAllianceRace(std::uint8_t race);

    // "" when fine: lowercase letters and digits, starting with a letter, up to kMaxPoolName.
    std::string ValidatePoolName(std::string_view pool);

    struct TemplateMember
    {
        std::uint8_t classId = 0;
        std::string spec;
        std::uint8_t race = 0;
        std::uint8_t gender = 0;
        std::string name;  // "" = generated
    };

    struct Template
    {
        std::string pool;
        std::uint32_t ilvl = 0;
        std::uint32_t tier = 0;
        std::uint32_t level = 80;
        std::uint32_t quality = 4;
        std::vector<std::string> exclude;
        std::vector<std::string> reputation;
        std::string namePrefix;
        std::vector<TemplateMember> members;
    };

    struct TemplateParse
    {
        bool ok = false;
        std::string err;  // "line N: ..." when the fault has a line
        Template tmpl;
    };
    TemplateParse ParseTemplate(std::string_view text, std::string const& pool);

    // dcroster<pool><n>, n counting from 1, ten members per account
    std::string AccountName(std::string const& pool, std::size_t memberIndex);

    // Playerbots.RandomBotAccountPrefix claims every account whose name starts with it.
    bool AccountClashesWithPrefix(std::string_view account, std::string_view prefix);

    // Character name to try for a member on attempt 0.., "" once out of names. A name from
    // the template has no fallback. Generated: prefix + two letters for the index, plus one
    // more letter per attempt after the first.
    std::string MemberName(Template const& tmpl, std::size_t memberIndex, std::uint32_t attempt);

    std::string TemplateFile(std::string const& pool);
    std::string RecordFile(std::string const& pool);

    struct MemberRecord
    {
        std::uint32_t index = 0;  // template position
        std::string name;
        std::uint64_t guid = 0;
        std::string account;
        std::uint8_t classId = 0;
        std::string spec;
        std::uint8_t race = 0;
        std::uint8_t gender = 0;
        std::string role;  // "tank" | "heal" | "dps" read off the talents, "" until geared
        std::uint32_t level = 0;
        float ilvl = 0.f;       // achieved average item level
        std::uint32_t cap = 0;  // item level cap the worn set was rolled at
        bool provisioned = false;
    };

    struct Record
    {
        std::uint32_t schema = 1;
        std::string pool;
        std::uint32_t ilvl = 0;  // target
        std::uint32_t tier = 0;
        std::uint32_t level = 80;
        std::uint32_t quality = 4;
        std::vector<std::string> exclude;
        std::vector<std::string> reputation;
        std::uint64_t updatedAtMs = 0;
        std::vector<MemberRecord> members;  // sorted by index

        MemberRecord* Find(std::uint32_t index);
        MemberRecord const* Find(std::uint32_t index) const;
        MemberRecord& Upsert(std::uint32_t index);
        // mean over provisioned members, 0 when none
        float AverageIlvl() const;
    };

    std::string ToJson(Record const& rec);
    bool FromJson(std::string_view text, Record& out, std::string* err);

    // One member a create or gear pass works on.
    struct Work
    {
        std::uint32_t index = 0;
        bool needsCharacter = false;
        bool fullRoll = false;  // level, talents and glyphs too, not just the gear
    };

    struct WorkPlan
    {
        bool ok = false;
        std::string err;
        std::vector<Work> work;
    };

    // Create: members the record lacks get a character, members not yet provisioned or whose
    // spec changed get a full roll. A recorded member whose class, race or gender no longer
    // matches its template line is refused: that's a different character.
    WorkPlan PlanCreate(Template const& tmpl, Record const& rec);
    // Gear: every member that has a character. One a create never finished gets the full roll
    // too, or the gear pass would mark a level-1 character provisioned.
    WorkPlan PlanGear(Record const& rec);
    // Respec: every geared member, any class; the job leaves alone those whose talents agree with
    // their spec (SpecDrift). Not an error when the pool has none.
    WorkPlan PlanRespec(Record const& rec);
    WorkPlan PlanProfessions(Record const& rec);

    // Points spent in each of a class's three talent trees, in talent tab order.
    using TreePoints = std::array<std::uint32_t, 3>;
    // What a premade spec link spends per tree. Entries are {tree, row, column, rank}, as
    // PlayerbotAIConfig::ParseTempTalentsOrder parses Playerbots.PremadeSpecLink.
    TreePoints LinkPoints(std::vector<std::vector<std::uint32_t>> const& link);
    // The tree holding the most points, the first on a tie, as AiFactory reads a spec off talents.
    std::size_t MainTree(TreePoints const& points);
    // Why a member's talents disagree with its recorded spec, "" when they agree: every point the
    // spec spends of the allowance is spent, most of them in the spec's tree, and the talents read
    // the recorded role (not compared while that is "").
    std::string SpecDrift(TreePoints const& have, std::uint32_t allowance, TreePoints const& spec,
                          std::string const& role, std::string const& recordedRole);

    // Where a job puts a member before touching its talents. On Ebon Hold the core grants a
    // death knight only its level-55 points plus quest rewards, and at every login there it
    // resets talents spent past that. A new death knight is created and bound there.
    struct Placement
    {
        bool move = false;    // to the faction capital
        bool rebind = false;  // homebind where it then stands
    };
    Placement PlanPlacement(std::uint8_t classId, std::uint32_t mapId, std::uint32_t homebindMapId);

    struct RespecOutcome
    {
        std::uint32_t index = 0;
        std::string name;
        std::string spec;
        bool respecced = false;  // false: the talents agreed with the spec and were left alone
        std::string drift;       // SpecDrift's reason
        std::string readBefore;  // spec and role the talents read, "balance dps"
        std::string roleBefore;  // as recorded
        std::string roleAfter;   // read off the talents it ends with
        std::uint32_t mapBefore = 0;
        std::uint32_t mapAfter = 0;
        std::uint32_t homeBefore = 0;
        std::uint32_t homeAfter = 0;
        std::uint32_t talentsBefore = 0;
        std::uint32_t talentsAfter = 0;
        std::uint32_t allowance = 0;  // points the core grants where it stands now
    };
    // off Ebon Hold, bound off it, every point spent
    bool RespecComplete(RespecOutcome const& o);
    // "#6 Obspaf (resto pve, heal): respecced from balance dps (0 of 71 talent points spent),
    // talents 0 -> 71 of 71", "#1 Obspaa (prot pve, tank): already on its spec, talents 71 of 71"
    std::string DescribeRespec(RespecOutcome const& o);
}

#endif  // _PLAYERBOT_DCROSTERPOOL_H
