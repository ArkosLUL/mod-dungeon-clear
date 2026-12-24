/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCROSTERPICK_H
#define _PLAYERBOT_DCROSTERPICK_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Which roster pool members a run fields: the comp a fight needs (tanks, healers, minimum
// counts of classes or specs) met from the pool in template order, so the same members
// come out every run. Engine-free.
namespace DcRosterPick
{
    enum class Role : std::uint8_t
    {
        Any,
        Tank,
        Heal,
        Dps,
    };

    // "tank" | "heal" | "dps", "" for Any
    char const* RoleToken(Role r);
    // the three tokens above; nullopt for anything else
    std::optional<Role> ParseRole(std::string_view text);

    // At least `count` picked members matching class (0 = any), spec ("" = any spec of the
    // class, a Playerbots.PremadeSpecName otherwise) and role.
    struct Need
    {
        std::uint8_t classId = 0;
        std::string spec;
        Role role = Role::Any;
        std::uint32_t count = 1;
    };

    inline Need NeedClass(std::uint8_t classId, std::uint32_t count, Role role = Role::Any)
    {
        return Need{classId, "", role, count};
    }

    inline Need NeedSpec(std::uint8_t classId, std::string spec, std::uint32_t count = 1)
    {
        return Need{classId, std::move(spec), Role::Any, count};
    }

    // "2 deathknight", "1 priest shadow pve", "1 deathknight dps"
    std::string Describe(Need const& n);

    struct Comp
    {
        std::uint32_t tanks = 0;
        std::uint32_t healers = 0;
        std::vector<Need> needs;
        // the first slot, the group's main tank, goes to the first pool tank matching the first of these that
        // any pool tank matches, so a pool without the preferred class still gets a fitting main tank
        std::vector<Need> mainTank;
    };

    // a row's comp for one party size
    struct SizedComp
    {
        std::uint32_t size = 0;
        Comp comp;
        bool heroic = false;
    };

    // the comp declared for `size`, on heroic its heroic one first, nullptr when the row declares none
    Comp const* CompFor(std::vector<SizedComp> const& comps, std::size_t size, bool heroic = false);

    // DcTestComp::RoleQuota's tanks and healers, nothing required
    Comp DefaultComp(std::size_t size);

    // "" when the comp can be fielded at `size` by some pool
    std::string ValidateComp(Comp const& comp, std::size_t size);

    struct Member
    {
        std::string name;
        std::uint8_t classId = 0;
        std::string spec;
        Role role = Role::Dps;  // never Any
        bool usable = true;     // false skips it (not provisioned yet, or no character)
    };

    struct Result
    {
        bool ok = false;
        std::string err;
        // indices into the member list in slot order: tanks (main tank first), healers, dps,
        // each in template order
        std::vector<std::size_t> picked;
    };

    // Main tank first, then each Need in order, then the role quotas, every step taking the
    // first fitting member in template order. Greedy: a pool that could meet the comp only by
    // a different assignment is refused, so keep the members a Need wants early in the template.
    Result Pick(std::vector<Member> const& members, Comp const& comp, std::size_t size);
}

#endif  // _PLAYERBOT_DCROSTERPICK_H
