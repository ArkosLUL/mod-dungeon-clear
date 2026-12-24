/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcRosterPick.h"

#include <algorithm>
#include <cctype>

#include "TestRun/DcRosterPool.h"
#include "TestRun/DcTestComp.h"

namespace DcRosterPick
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

        std::size_t Slot(Role r)
        {
            return static_cast<std::size_t>(r);
        }

        bool Matches(Member const& m, Need const& n)
        {
            return (n.classId == 0 || m.classId == n.classId) && (n.spec.empty() || Lower(m.spec) == Lower(n.spec)) &&
                   (n.role == Role::Any || m.role == n.role);
        }

        std::string Plural(std::uint32_t n, char const* word)
        {
            return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
        }
    }

    char const* RoleToken(Role r)
    {
        switch (r)
        {
            case Role::Tank: return "tank";
            case Role::Heal: return "heal";
            case Role::Dps:  return "dps";
            case Role::Any:  break;
        }
        return "";
    }

    std::optional<Role> ParseRole(std::string_view text)
    {
        if (text == "tank")
            return Role::Tank;
        if (text == "heal")
            return Role::Heal;
        if (text == "dps")
            return Role::Dps;
        return std::nullopt;
    }

    std::string Describe(Need const& n)
    {
        std::string out = std::to_string(n.count) + " " +
                          (n.classId ? std::string(DcRosterPool::ClassName(n.classId)) : std::string("member"));
        if (!n.spec.empty())
            out += " " + n.spec;
        if (n.role != Role::Any)
            out += std::string(" ") + RoleToken(n.role);
        return out;
    }

    Comp const* CompFor(std::vector<SizedComp> const& comps, std::size_t size, bool heroic)
    {
        for (bool const wanted : {heroic, false})
            for (SizedComp const& c : comps)
                if (c.size == size && c.heroic == wanted)
                    return &c.comp;
        return nullptr;
    }

    Comp DefaultComp(std::size_t size)
    {
        DcTestComp::Quota const q = DcTestComp::RoleQuota(size);
        Comp c;
        c.tanks = static_cast<std::uint32_t>(q.tanks);
        c.healers = static_cast<std::uint32_t>(q.healers);
        return c;
    }

    std::string ValidateComp(Comp const& comp, std::size_t size)
    {
        if (size == 0)
            return "a comp needs a party size";
        if (comp.tanks + comp.healers > size)
            return "the comp's " + Plural(comp.tanks, "tank") + " and " + Plural(comp.healers, "healer") +
                   " do not fit " + std::to_string(size) + " players";
        std::uint32_t const dps = static_cast<std::uint32_t>(size) - comp.tanks - comp.healers;
        std::uint32_t const quota[] = {static_cast<std::uint32_t>(size), comp.tanks, comp.healers, dps};

        auto check = [&](Need const& n) -> std::string
        {
            if (n.count == 0)
                return "a need for 0 " + Describe(n).substr(2) + " asks for nothing";
            if (n.classId && std::string(DcRosterPool::ClassName(n.classId)) == "unknown")
                return "a need names class id " + std::to_string(n.classId);
            if (n.count > quota[Slot(n.role)])
                return "the comp needs " + Describe(n) + " but has room for " + std::to_string(quota[Slot(n.role)]);
            return "";
        };

        if (!comp.mainTank.empty())
        {
            if (comp.tanks == 0)
                return "a main tank needs at least one tank in the comp";
            for (Need const& mt : comp.mainTank)
            {
                if (mt.role != Role::Any && mt.role != Role::Tank)
                    return "the main tank must be a tank";
                if (std::string const why = check(mt); !why.empty())
                    return why;
            }
        }
        for (Need const& n : comp.needs)
            if (std::string const why = check(n); !why.empty())
                return why;
        return "";
    }

    Result Pick(std::vector<Member> const& members, Comp const& comp, std::size_t size)
    {
        Result out;
        auto fail = [&](std::string const& why) -> Result&
        {
            out.ok = false;
            out.err = why;
            out.picked.clear();
            return out;
        };

        if (std::string const bad = ValidateComp(comp, size); !bad.empty())
            return fail(bad);

        std::uint32_t const dps = static_cast<std::uint32_t>(size) - comp.tanks - comp.healers;
        std::uint32_t quota[] = {0, comp.tanks, comp.healers, dps};
        std::vector<bool> taken(members.size(), false);
        std::vector<std::size_t> picks;

        auto open = [&](std::size_t i)
        {
            return members[i].usable && !taken[i] && members[i].role != Role::Any && quota[Slot(members[i].role)] > 0;
        };
        auto take = [&](std::size_t i)
        {
            taken[i] = true;
            --quota[Slot(members[i].role)];
            picks.push_back(i);
        };
        auto usableMatching = [&](Need const& n)
        {
            std::uint32_t total = 0;
            for (Member const& m : members)
                if (m.usable && Matches(m, n))
                    ++total;
            return total;
        };
        std::string const layout = " within " + Plural(comp.tanks, "tank") + ", " + Plural(comp.healers, "healer") +
                                   " and " + std::to_string(dps) + " dps";

        std::optional<std::size_t> mainTank;
        if (!comp.mainTank.empty())
        {
            std::string wanted;
            for (Need mt : comp.mainTank)
            {
                mt.role = Role::Tank;
                mt.count = 1;
                for (std::size_t i = 0; i < members.size() && !mainTank; ++i)
                    if (open(i) && Matches(members[i], mt))
                    {
                        take(i);
                        mainTank = i;
                    }
                if (mainTank)
                    break;
                wanted += (wanted.empty() ? "" : " or ") + Describe(mt).substr(2);
            }
            if (!mainTank)
                return fail("no tank in the pool fits the main tank (" + wanted + ")");
        }

        for (Need const& n : comp.needs)
        {
            std::uint32_t have = 0;
            for (std::size_t i : picks)
                if (Matches(members[i], n))
                    ++have;
            for (std::size_t i = 0; i < members.size() && have < n.count; ++i)
                if (open(i) && Matches(members[i], n))
                {
                    take(i);
                    ++have;
                }
            if (have < n.count)
            {
                std::uint32_t const total = usableMatching(n);
                return fail("the comp needs " + Describe(n) + " but the pool " +
                            (total < n.count ? "has " + std::to_string(total)
                                             : "can give only " + std::to_string(have) + layout));
            }
        }

        for (Role r : {Role::Tank, Role::Heal, Role::Dps})
        {
            for (std::size_t i = 0; i < members.size() && quota[Slot(r)] > 0; ++i)
                if (open(i) && members[i].role == r)
                    take(i);
            if (quota[Slot(r)] > 0)
            {
                Need any;
                any.role = r;
                std::string const wanted = r == Role::Tank   ? Plural(comp.tanks, "tank")
                                           : r == Role::Heal ? Plural(comp.healers, "healer")
                                                             : std::to_string(dps) + " dps";
                return fail("the comp needs " + wanted + " but the pool has " + std::to_string(usableMatching(any)));
            }
        }

        if (mainTank)
            out.picked.push_back(*mainTank);
        for (Role r : {Role::Tank, Role::Heal, Role::Dps})
            for (std::size_t i = 0; i < members.size(); ++i)
                if (taken[i] && members[i].role == r && (!mainTank || i != *mainTank))
                    out.picked.push_back(i);
        out.ok = true;
        return out;
    }
}
