/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCTESTDIFFICULTY_H
#define _PLAYERBOT_DCTESTDIFFICULTY_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

// The difficulty a `.dc test` run enters its instance at. A 5-man takes the bare
// `heroic` keyword. A raid takes `diff=10n|10h|25n|25h`, and a raid run that
// names no diff= runs 10-man normal (difficulty 0), as every raid run did before
// diff= existed. diff= on a 5-man is refused rather than mapped onto heroic, so
// there is one spelling per kind of instance. Engine-free: the caller passes the
// map's MapDifficulty rows in.
namespace DcTestDifficulty
{
    // Valued as the core's Difficulty on a raid map:
    // RAID_DIFFICULTY_10MAN_NORMAL 0, 25MAN_NORMAL 1, 10MAN_HEROIC 2, 25MAN_HEROIC 3.
    enum class Raid : std::uint8_t
    {
        Normal10 = 0,
        Normal25 = 1,
        Heroic10 = 2,
        Heroic25 = 3,
    };

    inline constexpr std::size_t kRaidCount = 4;

    constexpr std::uint8_t Value(Raid d) { return static_cast<std::uint8_t>(d); }
    constexpr bool IsHeroic(Raid d) { return d == Raid::Heroic10 || d == Raid::Heroic25; }
    constexpr std::uint32_t NominalSize(Raid d)
    {
        return d == Raid::Normal25 || d == Raid::Heroic25 ? 25u : 10u;
    }

    // "10n" | "10h" | "25n" | "25h", any case. nullopt for anything else.
    std::optional<Raid> Parse(std::string const& text);
    char const* Token(Raid d);

    // A run's difficulty request checked against its row.
    struct Resolved
    {
        std::string err;          // "" = accepted
        std::uint8_t value = 0;   // core Difficulty the group is set to
        bool heroic = false;      // a heroic difficulty, 5-man or raid
    };

    // raidMap: the row's map is a raid. rowHeroic: the row offers a 5-man
    // heroic (heroicLevel != 0). available[d]: the map has a MapDifficulty row
    // for raid difficulty d; a raid's refusals name what it does offer.
    Resolved Resolve(std::string const& token, bool raidMap, bool rowHeroic, bool heroicKeyword,
                     std::optional<Raid> requested, std::array<bool, kRaidCount> const& available);

    // The size a run fields when it names none. A raid run that named its
    // difficulty fills it: `cap` players (0 = unknown, the nominal 10 or 25),
    // never past hardMax. Anything else keeps `size`, where 0 means the classic
    // 5-man comp.
    std::uint32_t DefaultSize(std::uint32_t size, std::optional<Raid> requested, std::uint32_t cap,
                              std::uint32_t hardMax);

    // " (heroic)", " (25n)" or "": what status lines print after the token.
    std::string Label(bool heroic5, std::optional<Raid> requested);
}

#endif  // _PLAYERBOT_DCTESTDIFFICULTY_H
