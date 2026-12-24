/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcRosterGear.h"

#include <cmath>
#include <utility>

namespace DcRosterGear
{
    float AverageItemLevel(std::array<SlotItem, kSlotCount> const& slots)
    {
        std::uint32_t sum = 0;
        for (std::size_t i = 0; i < kSlotCount; ++i)
        {
            if (i == kSlotBody || i == kSlotTabard)
                continue;
            if (slots[i].present)
                sum += slots[i].ilvl;
            else if (i == kSlotOffHand && slots[kSlotMainHand].present && slots[kSlotMainHand].twoHand)
                sum += slots[kSlotMainHand].ilvl;
        }
        return static_cast<float>(sum) / static_cast<float>(kCountedSlots);
    }

    Search StartSearch(std::uint32_t target, float tolerance, std::uint32_t maxProbes)
    {
        Search s;
        s.target = target;
        s.tolerance = tolerance;
        s.maxProbes = maxProbes ? maxProbes : 1;
        s.lo = target > kCapBelow ? target - kCapBelow : 1;
        s.hi = target + kCapAbove;
        s.cap = target ? target : 1;
        return s;
    }

    bool Feed(Search& s, float avg)
    {
        if (s.done)
            return false;

        ++s.probes;
        float const miss = std::fabs(avg - static_cast<float>(s.target));
        bool const best = !s.haveBest || miss < std::fabs(s.bestAvg - static_cast<float>(s.target));
        if (best)
        {
            s.haveBest = true;
            s.bestCap = s.cap;
            s.bestAvg = avg;
            s.bestProbe = s.probes;
        }

        if (miss <= s.tolerance || s.probes >= s.maxProbes)
        {
            s.done = true;
            return best;
        }

        if (avg < static_cast<float>(s.target))
            s.lo = s.cap + 1;
        else if (s.cap > 1)
            s.hi = s.cap - 1;
        else
            s.hi = 0;

        if (s.lo > s.hi)
        {
            s.done = true;
            return best;
        }
        s.cap = s.lo + (s.hi - s.lo) / 2;
        return best;
    }

    namespace
    {
        constexpr std::uint32_t kLordMarrowgar = 36612;
        constexpr std::uint32_t kLadyDeathwhisper = 36855;
        constexpr std::uint32_t kFestergut = 36626;
        constexpr std::uint32_t kRotface = 36627;
        constexpr std::uint32_t kProfessorPutricide = 36678;
        constexpr std::uint32_t kPrinceValanar = 37970;
        constexpr std::uint32_t kBloodQueenLanathel = 37955;
        constexpr std::uint32_t kSindragosa = 36853;
        constexpr std::uint32_t kLichKing = 36597;

        constexpr PerDifficulty kGunshipArmoryAlliance{201873, 201874, 201872, 201875};
        constexpr PerDifficulty kGunshipArmoryHorde{202178, 202180, 202177, 202179};
        constexpr PerDifficulty kDeathbringersCache{202239, 202240, 202238, 202241};
        constexpr PerDifficulty kCacheOfTheDreamwalker{201959, 202339, 202338, 202340};

        constexpr std::uint32_t kBaltharus = 39751;
        constexpr std::uint32_t kSavianaRagefire = 39747;
        constexpr std::uint32_t kGeneralZarithrian = 39746;
        constexpr std::uint32_t kHalion = 39863;

        constexpr std::uint32_t kIcecrownCitadelMap = 631;
        constexpr std::uint32_t kRubySanctumMap = 724;
        constexpr std::uint32_t kEmblemOfFrost = 49426;
        constexpr std::uint32_t kShadowsEdge = 49888;
        constexpr std::uint32_t kAshenVerdict = 1156;

        std::vector<std::uint32_t> const kIccBosses = {
            kLordMarrowgar, kLadyDeathwhisper, kFestergut, kRotface, kProfessorPutricide,
            kPrinceValanar, kBloodQueenLanathel, kSindragosa, kLichKing,
        };
        std::vector<PerDifficulty> const kIccChests = {
            kGunshipArmoryAlliance, kGunshipArmoryHorde, kDeathbringersCache, kCacheOfTheDreamwalker,
        };

        GearSource RaidLoot(std::string_view name, std::array<bool, kRaidDifficulties> excluded, std::uint32_t map,
                            std::vector<std::uint32_t> bosses, std::vector<PerDifficulty> chests,
                            std::vector<std::uint32_t> items = {})
        {
            GearSource source;
            source.name = name;
            source.excluded = excluded;
            source.map = map;
            source.bosses = std::move(bosses);
            source.chests = std::move(chests);
            source.items = std::move(items);
            return source;
        }

        GearSource BoughtWith(std::string_view name, std::uint32_t currency)
        {
            GearSource source;
            source.name = name;
            source.currencies = {currency};
            return source;
        }

        GearSource NamedLike(std::string_view name, std::string_view namePrefix)
        {
            GearSource source;
            source.name = name;
            source.namePrefix = namePrefix;
            return source;
        }

        template <typename T>
        T const* FindByName(std::vector<T> const& list, std::string_view name)
        {
            for (T const& entry : list)
                if (entry.name == name)
                    return &entry;
            return nullptr;
        }

        template <typename T>
        std::string JoinNames(std::vector<T> const& list)
        {
            std::string names;
            for (T const& entry : list)
            {
                if (!names.empty())
                    names += ", ";
                names += entry.name;
            }
            return names;
        }
    }

    std::vector<GearSource> const& GearSources()
    {
        static std::vector<GearSource> const sources = {
            RaidLoot("icc", {true, true, true, true}, kIcecrownCitadelMap, kIccBosses, kIccChests, {kShadowsEdge}),
            RaidLoot("icc heroic", {false, false, true, true}, kIcecrownCitadelMap, kIccBosses, kIccChests),
            RaidLoot("ruby sanctum", {true, true, true, true}, kRubySanctumMap,
                     {kBaltharus, kSavianaRagefire, kGeneralZarithrian, kHalion}, {}),
            RaidLoot("ruby sanctum heroic", {false, false, true, true}, kRubySanctumMap,
                     {kBaltharus, kSavianaRagefire, kGeneralZarithrian, kHalion}, {}),
            BoughtWith("emblem of frost", kEmblemOfFrost),
            NamedLike("wrathful gladiator", "Wrathful Gladiator's "),
        };
        return sources;
    }

    GearSource const* FindGearSource(std::string_view name)
    {
        return FindByName(GearSources(), name);
    }

    std::string GearSourceNames()
    {
        return JoinNames(GearSources());
    }

    std::vector<Reputation> const& Reputations()
    {
        static std::vector<Reputation> const reputations = {
            {"ashen verdict", kAshenVerdict},
        };
        return reputations;
    }

    Reputation const* FindReputation(std::string_view name)
    {
        return FindByName(Reputations(), name);
    }

    std::string ReputationNames()
    {
        return JoinNames(Reputations());
    }
}
