/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcRosterPool.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <optional>
#include <sstream>

#include "Lab/DcLabJson.h"
#include "TestRun/DcRosterGear.h"
#include "TestRun/DcTestGearTiers.h"

namespace DcRosterPool
{
    namespace
    {
        std::string Lower(std::string_view s)
        {
            std::string out(s);
            std::transform(out.begin(), out.end(), out.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }

        std::string_view Trim(std::string_view s)
        {
            std::size_t b = 0;
            while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b])))
                ++b;
            std::size_t e = s.size();
            while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1])))
                --e;
            return s.substr(b, e - b);
        }

        // "Night Elf", "night_elf", "nightelf" all read the same
        std::string Squash(std::string_view s)
        {
            std::string out;
            for (char c : s)
                if (std::isalpha(static_cast<unsigned char>(c)))
                    out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        bool AllLetters(std::string_view s)
        {
            return !s.empty() && std::all_of(s.begin(), s.end(),
                                             [](unsigned char c) { return std::isalpha(c) != 0; });
        }

        std::string Capitalize(std::string_view s)
        {
            std::string out = Lower(s);
            if (!out.empty())
                out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
            return out;
        }

        bool ParseU32(std::string_view s, std::uint32_t& out)
        {
            if (s.empty() || s.size() > 9)
                return false;
            std::uint32_t n = 0;
            for (char c : s)
            {
                if (c < '0' || c > '9')
                    return false;
                n = n * 10 + static_cast<std::uint32_t>(c - '0');
            }
            out = n;
            return true;
        }

        std::vector<std::string_view> SplitCommas(std::string_view s)
        {
            std::vector<std::string_view> out;
            std::size_t from = 0;
            while (true)
            {
                std::size_t const comma = s.find(',', from);
                out.push_back(Trim(s.substr(from, comma == std::string_view::npos ? std::string_view::npos
                                                                                     : comma - from)));
                if (comma == std::string_view::npos)
                    break;
                from = comma + 1;
            }
            return out;
        }

        std::optional<std::string> AddNames(std::string_view val, std::vector<std::string>& into,
                                            bool (*known)(std::string_view))
        {
            for (std::string_view const f : SplitCommas(val))
            {
                std::string const name = Lower(f);
                if (!known(name))
                    return std::string(f);
                if (std::find(into.begin(), into.end(), name) == into.end())
                    into.push_back(name);
            }
            return std::nullopt;
        }

        bool IsGearSource(std::string_view name) { return DcRosterGear::FindGearSource(name) != nullptr; }

        bool IsReputation(std::string_view name) { return DcRosterGear::FindReputation(name) != nullptr; }

        struct ClassToken
        {
            char const* token;
            std::uint8_t id;
        };

        constexpr ClassToken kClasses[] = {
            {"warrior", 1}, {"paladin", 2}, {"hunter", 3},  {"rogue", 4},   {"priest", 5},
            {"deathknight", 6}, {"shaman", 7}, {"mage", 8}, {"warlock", 9}, {"druid", 11},
        };

        struct RaceToken
        {
            char const* token;
            std::uint8_t id;
            bool alliance;
            std::uint16_t classMask;  // bit (class - 1)
        };

        constexpr std::uint16_t C(std::uint8_t classId) { return static_cast<std::uint16_t>(1u << (classId - 1)); }

        // 3.3.5a race/class pairs
        constexpr RaceToken kRaces[] = {
            {"human", 1, true, C(1) | C(2) | C(4) | C(5) | C(6) | C(8) | C(9)},
            {"orc", 2, false, C(1) | C(3) | C(4) | C(6) | C(7) | C(9)},
            {"dwarf", 3, true, C(1) | C(2) | C(3) | C(4) | C(5) | C(6)},
            {"nightelf", 4, true, C(1) | C(3) | C(4) | C(5) | C(6) | C(11)},
            {"undead", 5, false, C(1) | C(4) | C(5) | C(6) | C(8) | C(9)},
            {"tauren", 6, false, C(1) | C(3) | C(6) | C(7) | C(11)},
            {"gnome", 7, true, C(1) | C(4) | C(6) | C(8) | C(9)},
            {"troll", 8, false, C(1) | C(3) | C(4) | C(5) | C(6) | C(7) | C(8)},
            {"bloodelf", 10, false, C(2) | C(3) | C(4) | C(5) | C(6) | C(8) | C(9)},
            {"draenei", 11, true, C(1) | C(2) | C(3) | C(5) | C(6) | C(7) | C(8)},
        };

        RaceToken const* FindRace(std::uint8_t race)
        {
            for (RaceToken const& r : kRaces)
                if (r.id == race)
                    return &r;
            return nullptr;
        }

        void AppendString(std::ostringstream& s, std::string_view v)
        {
            s << '"' << DcLabJson::Escape(v) << '"';
        }

        void AppendStrings(std::ostringstream& s, std::vector<std::string> const& list)
        {
            s << '[';
            for (std::size_t i = 0; i < list.size(); ++i)
            {
                if (i)
                    s << ',';
                AppendString(s, list[i]);
            }
            s << ']';
        }

        std::vector<std::string> ReadStrings(DcLabJson::Value const& v)
        {
            std::vector<std::string> out;
            if (v.IsArray())
                for (DcLabJson::Value const& e : v.arr)
                    out.push_back(e.AsString());
            return out;
        }
    }

    std::uint8_t ParseClass(std::string_view text)
    {
        std::string const key = Squash(text);
        if (key == "dk")
            return 6;
        for (ClassToken const& c : kClasses)
            if (key == c.token)
                return c.id;
        return 0;
    }

    char const* ClassName(std::uint8_t classId)
    {
        for (ClassToken const& c : kClasses)
            if (c.id == classId)
                return c.token;
        return "unknown";
    }

    std::uint8_t ParseRace(std::string_view text)
    {
        std::string const key = Squash(text);
        if (key == "forsaken")
            return 5;
        for (RaceToken const& r : kRaces)
            if (key == r.token)
                return r.id;
        return 0;
    }

    char const* RaceName(std::uint8_t race)
    {
        RaceToken const* r = FindRace(race);
        return r ? r->token : "unknown";
    }

    int ParseGender(std::string_view text)
    {
        std::string const key = Squash(text);
        if (key == "male" || key == "m")
            return 0;
        if (key == "female" || key == "f")
            return 1;
        return -1;
    }

    char const* GenderName(std::uint8_t gender)
    {
        return gender == 0 ? "male" : gender == 1 ? "female" : "unknown";
    }

    bool IsValidRaceClass(std::uint8_t race, std::uint8_t classId)
    {
        RaceToken const* r = FindRace(race);
        return r && classId >= 1 && classId <= 11 && (r->classMask & C(classId)) != 0;
    }

    bool IsAllianceRace(std::uint8_t race)
    {
        RaceToken const* r = FindRace(race);
        return r && r->alliance;
    }

    std::string ValidatePoolName(std::string_view pool)
    {
        if (pool.empty())
            return "the pool needs a name";
        if (pool.size() > kMaxPoolName)
            return "pool name '" + std::string(pool) + "' is longer than " + std::to_string(kMaxPoolName) +
                   " characters (the account names would not fit)";
        if (!std::islower(static_cast<unsigned char>(pool[0])))
            return "pool name '" + std::string(pool) + "' must start with a lowercase letter";
        for (char c : pool)
            if (!std::islower(static_cast<unsigned char>(c)) && !std::isdigit(static_cast<unsigned char>(c)))
                return "pool name '" + std::string(pool) + "' may only hold lowercase letters and digits";
        return "";
    }

    TemplateParse ParseTemplate(std::string_view text, std::string const& pool)
    {
        TemplateParse out;
        out.tmpl.pool = pool;
        Template& t = out.tmpl;

        auto fail = [&](std::size_t line, std::string const& why) -> TemplateParse&
        {
            out.ok = false;
            out.err = line ? "line " + std::to_string(line) + ": " + why : why;
            return out;
        };

        bool sawIlvl = false, sawTier = false, sawLevel = false, sawQuality = false, sawNames = false,
             sawExclude = false, sawReputation = false;
        std::vector<std::size_t> memberLines;
        std::size_t lineNo = 0;
        std::size_t pos = 0;
        while (pos <= text.size())
        {
            std::size_t const nl = text.find('\n', pos);
            std::string_view raw = text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
            pos = nl == std::string_view::npos ? text.size() + 1 : nl + 1;
            ++lineNo;

            if (std::size_t const hash = raw.find('#'); hash != std::string_view::npos)
                raw = raw.substr(0, hash);
            raw = Trim(raw);
            if (raw.empty())
                continue;

            std::size_t const eq = raw.find('=');
            if (eq == std::string_view::npos)
                return fail(lineNo, "expected 'key = value'");
            std::string const key = Lower(Trim(raw.substr(0, eq)));
            std::string_view const val = Trim(raw.substr(eq + 1));

            auto once = [&](bool& seen) -> bool
            {
                if (seen)
                    return false;
                seen = true;
                return true;
            };

            if (key == "ilvl")
            {
                if (!once(sawIlvl))
                    return fail(lineNo, "ilvl is set twice");
                if (!ParseU32(val, t.ilvl) || t.ilvl < 1 || t.ilvl > 400)
                    return fail(lineNo, "ilvl must be 1-400");
            }
            else if (key == "tier")
            {
                if (!once(sawTier))
                    return fail(lineNo, "tier is set twice");
                if (!ParseU32(val, t.tier) || t.tier > kMaxTier)
                    return fail(lineNo, "tier must be 0-" + std::to_string(kMaxTier));
            }
            else if (key == "level")
            {
                if (!once(sawLevel))
                    return fail(lineNo, "level is set twice");
                if (!ParseU32(val, t.level) || t.level < 1 || t.level > 80)
                    return fail(lineNo, "level must be 1-80");
            }
            else if (key == "quality")
            {
                if (!once(sawQuality))
                    return fail(lineNo, "quality is set twice");
                t.quality = DcTestGearTiers::ParseQuality(Lower(val));
                if (!t.quality)
                    return fail(lineNo, "quality must be normal|uncommon|rare|epic|legendary or 1-5");
            }
            else if (key == "names")
            {
                if (!once(sawNames))
                    return fail(lineNo, "names is set twice");
                if (!AllLetters(val) || val.size() > kMaxNamePrefix)
                    return fail(lineNo, "names must be 1-" + std::to_string(kMaxNamePrefix) + " letters");
                t.namePrefix = Capitalize(val);
            }
            else if (key == "exclude")
            {
                if (!once(sawExclude))
                    return fail(lineNo, "exclude is set twice");
                if (std::optional<std::string> const bad = AddNames(val, t.exclude, IsGearSource))
                    return fail(lineNo, "exclude takes " + DcRosterGear::GearSourceNames() + ", not '" + *bad + "'");
            }
            else if (key == "reputation")
            {
                if (!once(sawReputation))
                    return fail(lineNo, "reputation is set twice");
                if (std::optional<std::string> const bad = AddNames(val, t.reputation, IsReputation))
                    return fail(lineNo, "reputation takes " + DcRosterGear::ReputationNames() + ", not '" + *bad + "'");
            }
            else if (key == "member")
            {
                std::vector<std::string_view> const f = SplitCommas(val);
                if (f.size() != 4 && f.size() != 5)
                    return fail(lineNo, "member needs 'class, spec, race, gender[, name]'");
                TemplateMember m;
                m.classId = ParseClass(f[0]);
                if (!m.classId)
                    return fail(lineNo, "unknown class '" + std::string(f[0]) + "'");
                m.spec = Lower(f[1]);
                if (m.spec.empty())
                    return fail(lineNo, "member has no spec");
                m.race = ParseRace(f[2]);
                if (!m.race)
                    return fail(lineNo, "unknown race '" + std::string(f[2]) + "'");
                int const gender = ParseGender(f[3]);
                if (gender < 0)
                    return fail(lineNo, "gender must be male or female, not '" + std::string(f[3]) + "'");
                m.gender = static_cast<std::uint8_t>(gender);
                if (!IsValidRaceClass(m.race, m.classId))
                    return fail(lineNo, std::string("a ") + RaceName(m.race) + " cannot be a " + ClassName(m.classId));
                if (f.size() == 5)
                {
                    if (!AllLetters(f[4]) || f[4].size() < 2 || f[4].size() > 12)
                        return fail(lineNo, "name '" + std::string(f[4]) + "' must be 2-12 letters");
                    m.name = Capitalize(f[4]);
                }
                t.members.push_back(std::move(m));
                memberLines.push_back(lineNo);
            }
            else
                return fail(lineNo, "unknown key '" + key + "'");
        }

        if (!sawIlvl)
            return fail(0, "the template sets no 'ilvl = N'");
        if (t.members.empty())
            return fail(0, "the template lists no 'member = ...' lines");
        if (t.members.size() > kMaxMembers)
            return fail(0, "a pool holds at most " + std::to_string(kMaxMembers) + " members");

        if (t.namePrefix.empty())
        {
            std::string letters;
            for (char c : pool)
                if (std::isalpha(static_cast<unsigned char>(c)))
                    letters += c;
            t.namePrefix = Capitalize(letters.substr(0, kMaxNamePrefix));
        }
        if (t.namePrefix.empty())
            return fail(0, "set 'names = ...', the pool name has no letters to build names from");

        bool const alliance = IsAllianceRace(t.members.front().race);
        for (std::size_t i = 0; i < t.members.size(); ++i)
        {
            TemplateMember const& m = t.members[i];
            if (IsAllianceRace(m.race) != alliance)
                return fail(memberLines[i], "every member must be of one faction, they share a raid group");
            if (m.classId == 6 && t.level < kDeathKnightMinLevel)
                return fail(memberLines[i], "death knights start at level " + std::to_string(kDeathKnightMinLevel));
        }

        // An explicit name may not equal another member's generated one: create adopts a
        // name already on the pool's own account as that member's character.
        for (std::size_t i = 0; i < t.members.size(); ++i)
        {
            std::string const mine = Lower(MemberName(t, i, 0));
            for (std::size_t j = i + 1; j < t.members.size(); ++j)
                if (mine == Lower(MemberName(t, j, 0)))
                    return fail(memberLines[j], "name '" + MemberName(t, j, 0) + "' is used twice");
        }

        out.ok = true;
        return out;
    }

    std::string AccountName(std::string const& pool, std::size_t memberIndex)
    {
        return "dcroster" + pool + std::to_string(memberIndex / kCharsPerAccount + 1);
    }

    bool AccountClashesWithPrefix(std::string_view account, std::string_view prefix)
    {
        if (prefix.empty() || prefix.size() > account.size())
            return false;
        return Lower(account.substr(0, prefix.size())) == Lower(prefix);
    }

    std::string MemberName(Template const& tmpl, std::size_t memberIndex, std::uint32_t attempt)
    {
        if (memberIndex >= tmpl.members.size())
            return "";
        if (!tmpl.members[memberIndex].name.empty())
            return attempt == 0 ? tmpl.members[memberIndex].name : "";
        if (attempt >= kNameAttempts || memberIndex >= 26 * 26)
            return "";
        std::string name = tmpl.namePrefix;
        name += static_cast<char>('a' + memberIndex / 26);
        name += static_cast<char>('a' + memberIndex % 26);
        if (attempt)
            name += static_cast<char>('a' + attempt - 1);
        return name;
    }

    std::string TemplateFile(std::string const& pool)
    {
        return "dc_roster_" + pool + ".conf";
    }

    std::string RecordFile(std::string const& pool)
    {
        return "dc_roster_" + pool + ".json";
    }

    MemberRecord* Record::Find(std::uint32_t index)
    {
        for (MemberRecord& m : members)
            if (m.index == index)
                return &m;
        return nullptr;
    }

    MemberRecord const* Record::Find(std::uint32_t index) const
    {
        for (MemberRecord const& m : members)
            if (m.index == index)
                return &m;
        return nullptr;
    }

    MemberRecord& Record::Upsert(std::uint32_t index)
    {
        if (MemberRecord* m = Find(index))
            return *m;
        auto const at = std::find_if(members.begin(), members.end(),
                                     [index](MemberRecord const& m) { return m.index > index; });
        MemberRecord fresh;
        fresh.index = index;
        return *members.insert(at, fresh);
    }

    float Record::AverageIlvl() const
    {
        float sum = 0.f;
        std::size_t n = 0;
        for (MemberRecord const& m : members)
            if (m.provisioned)
            {
                sum += m.ilvl;
                ++n;
            }
        return n ? sum / static_cast<float>(n) : 0.f;
    }

    std::string ToJson(Record const& rec)
    {
        std::ostringstream s;
        s << "{\"schema\":" << rec.schema << ",\"pool\":";
        AppendString(s, rec.pool);
        s << ",\"ilvl\":" << rec.ilvl << ",\"tier\":" << rec.tier << ",\"level\":" << rec.level
          << ",\"quality\":" << rec.quality << ",\"exclude\":";
        AppendStrings(s, rec.exclude);
        s << ",\"reputation\":";
        AppendStrings(s, rec.reputation);
        s << ",\"updatedAtMs\":" << rec.updatedAtMs << ",\"members\":[";
        for (std::size_t i = 0; i < rec.members.size(); ++i)
        {
            MemberRecord const& m = rec.members[i];
            char ilvl[32];
            std::snprintf(ilvl, sizeof(ilvl), "%.1f", static_cast<double>(m.ilvl));
            s << (i ? ",\n" : "\n") << "{\"index\":" << m.index << ",\"name\":";
            AppendString(s, m.name);
            s << ",\"guid\":" << m.guid << ",\"account\":";
            AppendString(s, m.account);
            s << ",\"class\":";
            AppendString(s, ClassName(m.classId));
            s << ",\"spec\":";
            AppendString(s, m.spec);
            s << ",\"race\":";
            AppendString(s, RaceName(m.race));
            s << ",\"gender\":";
            AppendString(s, GenderName(m.gender));
            s << ",\"role\":";
            AppendString(s, m.role);
            s << ",\"level\":" << m.level << ",\"ilvl\":" << ilvl << ",\"cap\":" << m.cap
              << ",\"provisioned\":" << (m.provisioned ? "true" : "false") << '}';
        }
        s << "\n]}\n";
        return s.str();
    }

    bool FromJson(std::string_view text, Record& out, std::string* err)
    {
        auto fail = [&](std::string const& why) -> bool
        {
            if (err)
                *err = why;
            return false;
        };

        DcLabJson::Value root;
        std::string parseErr;
        if (!DcLabJson::Parse(text, root, &parseErr))
            return fail("not valid JSON: " + parseErr);
        if (!root.IsObject() || !root["members"].IsArray())
            return fail("not a roster pool record (no members list)");

        Record rec;
        rec.schema = static_cast<std::uint32_t>(root["schema"].AsU64(1));
        rec.pool = root["pool"].AsString();
        rec.ilvl = static_cast<std::uint32_t>(root["ilvl"].AsU64());
        rec.tier = static_cast<std::uint32_t>(root["tier"].AsU64());
        rec.level = static_cast<std::uint32_t>(root["level"].AsU64(80));
        rec.quality = static_cast<std::uint32_t>(root["quality"].AsU64(4));
        rec.exclude = ReadStrings(root["exclude"]);
        rec.reputation = ReadStrings(root["reputation"]);
        rec.updatedAtMs = root["updatedAtMs"].AsU64();

        for (DcLabJson::Value const& v : root["members"].arr)
        {
            if (!v.IsObject())
                return fail("a member entry is not an object");
            MemberRecord m;
            m.index = static_cast<std::uint32_t>(v["index"].AsU64());
            if (rec.Find(m.index))
                return fail("member index " + std::to_string(m.index) + " appears twice");
            m.name = v["name"].AsString();
            m.guid = v["guid"].AsU64();
            m.account = v["account"].AsString();
            m.classId = ParseClass(v["class"].AsString());
            m.spec = v["spec"].AsString();
            m.race = ParseRace(v["race"].AsString());
            int const gender = ParseGender(v["gender"].AsString());
            m.gender = gender < 0 ? 0 : static_cast<std::uint8_t>(gender);
            m.role = v["role"].AsString();
            m.level = static_cast<std::uint32_t>(v["level"].AsU64());
            m.ilvl = static_cast<float>(v["ilvl"].AsNumber());
            m.cap = static_cast<std::uint32_t>(v["cap"].AsU64());
            m.provisioned = v["provisioned"].AsBool();
            if (!m.classId || !m.race)
                return fail("member " + std::to_string(m.index + 1) + " has an unknown class or race");
            rec.Upsert(m.index) = m;
        }

        out = std::move(rec);
        return true;
    }

    WorkPlan PlanCreate(Template const& tmpl, Record const& rec)
    {
        WorkPlan plan;
        for (std::size_t i = 0; i < tmpl.members.size(); ++i)
        {
            TemplateMember const& t = tmpl.members[i];
            std::uint32_t const index = static_cast<std::uint32_t>(i);
            MemberRecord const* m = rec.Find(index);
            if (!m || !m->guid)
            {
                plan.work.push_back({index, true, true});
                continue;
            }
            if (m->classId != t.classId || m->race != t.race || m->gender != t.gender)
            {
                plan.err = "member " + std::to_string(i + 1) + " (" + m->name + ") is a " + GenderName(m->gender) +
                           " " + RaceName(m->race) + " " + ClassName(m->classId) + " but the template line says " +
                           GenderName(t.gender) + " " + RaceName(t.race) + " " + ClassName(t.classId) +
                           ": restore the line, or remove the member from " + RecordFile(tmpl.pool);
                plan.work.clear();
                return plan;
            }
            if (!m->provisioned || Lower(m->spec) != Lower(t.spec) || m->level != tmpl.level)
                plan.work.push_back({index, false, true});
        }
        plan.ok = true;
        return plan;
    }

    WorkPlan PlanGear(Record const& rec)
    {
        WorkPlan plan;
        for (MemberRecord const& m : rec.members)
            if (m.guid)
                plan.work.push_back({m.index, false, !m.provisioned});
        if (plan.work.empty())
        {
            plan.err = "pool '" + rec.pool + "' has no characters yet, run `.dc test roster create " + rec.pool + "`";
            return plan;
        }
        plan.ok = true;
        return plan;
    }

    WorkPlan PlanRespec(Record const& rec)
    {
        WorkPlan plan;
        for (MemberRecord const& m : rec.members)
            if (m.guid && m.provisioned)
                plan.work.push_back({m.index, false, false});
        plan.ok = true;
        return plan;
    }

    TreePoints LinkPoints(std::vector<std::vector<std::uint32_t>> const& link)
    {
        TreePoints points{};
        for (std::vector<std::uint32_t> const& entry : link)
            if (entry.size() >= 4 && entry[0] < points.size())
                points[entry[0]] += entry[3];
        return points;
    }

    std::size_t MainTree(TreePoints const& points)
    {
        std::size_t best = 0;
        for (std::size_t i = 1; i < points.size(); ++i)
            if (points[i] > points[best])
                best = i;
        return best;
    }

    std::string SpecDrift(TreePoints const& have, std::uint32_t allowance, TreePoints const& spec,
                          std::string const& role, std::string const& recordedRole)
    {
        std::uint32_t const spent = have[0] + have[1] + have[2];
        std::uint32_t const want = std::min(allowance, spec[0] + spec[1] + spec[2]);
        if (!want)
            return "";
        if (spent < want)
            return std::to_string(spent) + " of " + std::to_string(want) + " talent points spent";
        if (MainTree(have) != MainTree(spec))
            return "most points in tree " + std::to_string(MainTree(have) + 1) + ", the spec's in tree " +
                   std::to_string(MainTree(spec) + 1);
        if (!recordedRole.empty() && role != recordedRole)
            return "talents read " + role + ", recorded " + recordedRole;
        return "";
    }

    WorkPlan PlanProfessions(Record const& rec)
    {
        WorkPlan plan;
        for (MemberRecord const& m : rec.members)
            if (m.guid && m.provisioned)
                plan.work.push_back({m.index, false, false});
        plan.ok = true;
        return plan;
    }

    Placement PlanPlacement(std::uint8_t classId, std::uint32_t mapId, std::uint32_t homebindMapId)
    {
        Placement p;
        if (classId != kDeathKnightClass)
            return p;
        p.rebind = homebindMapId == kEbonHoldMap;
        p.move = p.rebind || mapId == kEbonHoldMap;
        return p;
    }

    bool RespecComplete(RespecOutcome const& o)
    {
        return o.mapAfter != kEbonHoldMap && o.homeAfter != kEbonHoldMap && o.allowance > 0 &&
               o.talentsAfter >= o.allowance;
    }

    std::string DescribeRespec(RespecOutcome const& o)
    {
        auto change = [](std::uint32_t before, std::uint32_t after)
        {
            return before == after ? std::to_string(after) : std::to_string(before) + " -> " + std::to_string(after);
        };
        std::string out = "#" + std::to_string(o.index + 1) + " " + o.name + " (" + o.spec + ", " + o.roleAfter + "): ";
        if (o.respecced)
            out += "respecced from " + o.readBefore + " (" + o.drift + "), ";
        else
            out += "already on its spec, ";
        if (o.mapBefore != o.mapAfter || o.homeBefore != o.homeAfter)
            out += "map " + change(o.mapBefore, o.mapAfter) + ", homebind " + change(o.homeBefore, o.homeAfter) +
                   ", ";
        out += "talents " + (o.respecced ? std::to_string(o.talentsBefore) + " -> " : std::string()) +
               std::to_string(o.talentsAfter) + " of " + std::to_string(o.allowance);
        if (o.respecced && !o.roleBefore.empty() && o.roleBefore != o.roleAfter)
            out += ", recorded role was " + o.roleBefore;
        if (o.mapAfter == kEbonHoldMap || o.homeAfter == kEbonHoldMap)
            out += ", still on Ebon Hold";
        else if (o.talentsAfter < o.allowance)
            out += ", " + std::to_string(o.allowance - o.talentsAfter) + " points unspent";
        return out;
    }
}
