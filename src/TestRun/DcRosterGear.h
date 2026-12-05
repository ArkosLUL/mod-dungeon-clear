/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCROSTERGEAR_H
#define _PLAYERBOT_DCROSTERGEAR_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// PlayerbotFactory's gear limit caps each item (item level x quality factor), it isn't an
// average: the worn average lands below it, and InitEquipment's random candidate skip makes
// every roll differ. So a pool member's cap is searched: roll, measure, move the cap.
namespace DcRosterGear
{
    // the core's EquipmentSlots
    inline constexpr std::size_t kSlotCount = 19;
    inline constexpr std::size_t kSlotBody = 3;
    inline constexpr std::size_t kSlotMainHand = 15;
    inline constexpr std::size_t kSlotOffHand = 16;
    inline constexpr std::size_t kSlotTabard = 18;
    inline constexpr std::size_t kCountedSlots = 17;

    struct SlotItem
    {
        bool present = false;
        std::uint32_t ilvl = 0;
        bool twoHand = false;
    };

    // Over the 17 slots that hold gear (not shirt or tabard), an empty slot as 0. A two-hander
    // with an empty off hand counts twice, so a staff caster isn't a slot behind a dual wielder.
    float AverageItemLevel(std::array<SlotItem, kSlotCount> const& slots);

    inline constexpr float kDefaultTolerance = 1.0f;
    inline constexpr std::uint32_t kDefaultMaxProbes = 8;
    inline constexpr std::uint32_t kCapBelow = 10;
    inline constexpr std::uint32_t kCapAbove = 40;

    // Bisects the cap over [target - kCapBelow, target + kCapAbove], starting at the target.
    // Keeps the probe closest to the target, since a later roll can come out worse.
    struct Search
    {
        std::uint32_t target = 0;
        float tolerance = kDefaultTolerance;
        std::uint32_t maxProbes = kDefaultMaxProbes;
        std::uint32_t lo = 0;
        std::uint32_t hi = 0;
        std::uint32_t cap = 0;  // next cap to roll at; once done, the last one rolled
        std::uint32_t probes = 0;
        bool done = false;
        bool haveBest = false;
        std::uint32_t bestCap = 0;
        float bestAvg = 0.f;
        std::uint32_t bestProbe = 0;  // 1-based

        bool LastIsBest() const { return haveBest && bestProbe == probes; }
    };

    Search StartSearch(std::uint32_t target, float tolerance = kDefaultTolerance,
                       std::uint32_t maxProbes = kDefaultMaxProbes);

    // The average the roll at s.cap came out at. True when that roll is the new best, so the
    // caller snapshots the worn set.
    bool Feed(Search& s, float avg);

    inline constexpr std::size_t kRaid10Normal = 0;
    inline constexpr std::size_t kRaid25Normal = 1;
    inline constexpr std::size_t kRaid10Heroic = 2;
    inline constexpr std::size_t kRaid25Heroic = 3;
    inline constexpr std::size_t kRaidDifficulties = 4;

    using PerDifficulty = std::array<std::uint32_t, kRaidDifficulties>;

    struct GearSource
    {
        std::string_view name;
        std::array<bool, kRaidDifficulties> excluded{};
        std::uint32_t map = 0;
        std::vector<std::uint32_t> bosses;
        std::vector<PerDifficulty> chests;
        std::vector<std::uint32_t> currencies;
        std::vector<std::uint32_t> items;
        std::string_view namePrefix;
    };

    std::vector<GearSource> const& GearSources();
    GearSource const* FindGearSource(std::string_view name);
    std::string GearSourceNames();

    struct Reputation
    {
        std::string_view name;
        std::uint32_t faction = 0;
    };

    std::vector<Reputation> const& Reputations();
    Reputation const* FindReputation(std::string_view name);
    std::string ReputationNames();
}

#endif  // _PLAYERBOT_DCROSTERGEAR_H
