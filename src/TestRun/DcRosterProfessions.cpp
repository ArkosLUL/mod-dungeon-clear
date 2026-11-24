/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcRosterProfessions.h"

#include <algorithm>

namespace DcRosterProfessions
{
    bool IsPrimary(std::uint32_t skill)
    {
        return std::any_of(kPrimary.begin(), kPrimary.end(), [skill](Profession const& p) { return p.skill == skill; });
    }

    std::uint32_t TargetSkill(std::uint32_t level, std::uint32_t expansion)
    {
        std::uint32_t const exp = std::min<std::uint32_t>(expansion, 2);
        std::uint32_t const cap = 300 + exp * kSkillPerRank;
        std::uint32_t const maxLevel = 60 + exp * 10;
        return std::min(cap, level * cap / maxLevel);
    }

    std::uint32_t RanksFor(std::uint32_t target)
    {
        return std::min(kMaxRanks, (target + kSkillPerRank - 1) / kSkillPerRank);
    }

    std::vector<Specialization> const& Specializations()
    {
        static std::vector<Specialization> const table = {
            {171, 325, 68, 0, {{28672, "Transmutation Master"}, {28677, "Elixir Master"}, {28675, "Potion Master"}}},
            {202, 200, 30, 0, {{20222, "Goblin Engineer"}, {20219, "Gnomish Engineer"}}},
            {165, 225, 41, 0,
             {{10656, "Dragonscale Leatherworking"}, {10658, "Elemental Leatherworking"},
              {10660, "Tribal Leatherworking"}}},
            {197, 350, 60, 0,
             {{26797, "Spellfire Tailoring"}, {26798, "Mooncloth Tailoring"}, {26801, "Shadoweave Tailoring"}}},
            {164, 225, 0, 0, {{9788, "Armorsmith"}, {9787, "Weaponsmith"}}},
            {164, 250, 50, 9787,
             {{17040, "Master Hammersmith"}, {17041, "Master Axesmith"}, {17039, "Master Swordsmith"}}},
        };
        return table;
    }

    Choice const* ToLearn(Specialization const& s, std::function<bool(std::uint32_t)> const& known,
                          std::uint32_t skillValue, std::uint32_t level, std::uint32_t memberIndex)
    {
        if (s.choices.empty() || skillValue < s.minSkill || level < s.minLevel)
            return nullptr;
        if (s.prerequisiteSpell && !known(s.prerequisiteSpell))
            return nullptr;
        for (Choice const& c : s.choices)
            if (known(c.spell))
                return nullptr;
        return &s.choices[memberIndex % s.choices.size()];
    }

    bool Complete(Outcome const& o)
    {
        return o.professions > 0 && o.atTargetAfter == o.professions && o.perksMissing == 0 &&
               (o.mixology || o.target < kMixologyMinSkill);
    }

    std::string Describe(Outcome const& o)
    {
        auto change = [](std::uint32_t before, std::uint32_t after)
        {
            return before == after ? std::to_string(after) : std::to_string(before) + " -> " + std::to_string(after);
        };
        auto join = [](std::vector<std::string> const& names)
        {
            std::string out;
            for (std::string const& n : names)
                out += (out.empty() ? "" : ", ") + n;
            return out;
        };

        std::string out = "#" + std::to_string(o.index + 1) + " " + o.name + ": professions " +
                          change(o.atTargetBefore, o.atTargetAfter) + " of " + std::to_string(o.professions) + " at " +
                          std::to_string(o.target) + ", " + std::to_string(o.spellsLearned) + " spells learned";
        if (!o.specializations.empty())
            out += "; specializations " + join(o.specializations);
        out += "; perks " + (o.perks.empty() ? std::string("none") : join(o.perks));
        out += "; profession enchants and gems " + change(o.enchantsBefore, o.enchantsAfter);
        if (o.perksMissing)
            out += ", " + std::to_string(o.perksMissing) + " perk(s) missing";
        if (!o.mixology && o.target >= kMixologyMinSkill)
            out += ", no Mixology";
        return out;
    }
}
