/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCROSTERPROFESSIONS_H
#define _PLAYERBOT_DCROSTERPROFESSIONS_H

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace DcRosterProfessions
{
    struct Profession
    {
        std::uint16_t skill;
        char const* name;
        std::uint32_t firstRankSpell;
    };

    inline constexpr std::array<Profession, 11> kPrimary = {{
        {171, "Alchemy", 2259},
        {164, "Blacksmithing", 2018},
        {333, "Enchanting", 7411},
        {202, "Engineering", 4036},
        {182, "Herbalism", 2366},
        {773, "Inscription", 45357},
        {755, "Jewelcrafting", 25229},
        {165, "Leatherworking", 2108},
        {186, "Mining", 2575},
        {393, "Skinning", 8613},
        {197, "Tailoring", 3908},
    }};

    inline constexpr std::uint16_t kAlchemy = 171;
    inline constexpr std::uint32_t kMixology = 53042;
    inline constexpr std::uint32_t kMixologyMinSkill = 50;
    inline constexpr std::uint32_t kMaxRanks = 6;
    inline constexpr std::uint32_t kSkillPerRank = 75;

    bool IsPrimary(std::uint32_t skill);

    std::uint32_t TargetSkill(std::uint32_t level, std::uint32_t expansion);
    std::uint32_t RanksFor(std::uint32_t target);

    struct Choice
    {
        std::uint32_t spell;
        char const* name;
    };

    struct Specialization
    {
        std::uint16_t skill;
        std::uint32_t minSkill;
        std::uint32_t minLevel;
        std::uint32_t prerequisiteSpell;
        std::vector<Choice> choices;
    };

    std::vector<Specialization> const& Specializations();

    Choice const* ToLearn(Specialization const& s, std::function<bool(std::uint32_t)> const& known,
                          std::uint32_t skillValue, std::uint32_t level, std::uint32_t memberIndex);

    struct Outcome
    {
        std::uint32_t index = 0;
        std::string name;
        std::uint32_t target = 0;
        std::uint32_t professions = 0;
        std::uint32_t atTargetBefore = 0;
        std::uint32_t atTargetAfter = 0;
        std::uint32_t spellsLearned = 0;
        std::vector<std::string> specializations;
        std::vector<std::string> perks;
        std::uint32_t perksMissing = 0;
        bool mixology = false;
        std::uint32_t enchantsBefore = 0;
        std::uint32_t enchantsAfter = 0;
    };

    bool Complete(Outcome const& o);
    std::string Describe(Outcome const& o);
}

#endif  // _PLAYERBOT_DCROSTERPROFESSIONS_H
