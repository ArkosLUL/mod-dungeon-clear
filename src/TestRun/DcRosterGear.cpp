/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcRosterGear.h"

#include <cmath>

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
}
