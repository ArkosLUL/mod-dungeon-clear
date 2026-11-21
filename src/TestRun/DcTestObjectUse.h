/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCTESTOBJECTUSE_H
#define _PLAYERBOT_DCTESTOBJECTUSE_H

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "Ai/Dungeon/DungeonClear/Util/DcDoorPolicy.h"

// What a row's once-per-run GameObject use (Row::useObjects) has to hand its user first: the
// key item of the object's lock. Engine-free; the job reads the lock's slots off the DBC.
namespace DcTestObjectUse
{
    // The item entries of the lock's key-item slots, in slot order.
    inline std::vector<std::uint32_t> KeyItems(DcDoorPolicy::LockSlot const* slots, std::size_t count)
    {
        std::vector<std::uint32_t> items;
        for (std::size_t i = 0; i < count; ++i)
            if (slots[i].keyType == LOCK_KEY_ITEM && slots[i].index)
                items.push_back(slots[i].index);
        return items;
    }

    // The one item to grant the user: the first key item, when the lock asks for items and the
    // user holds none of them. Nothing for a lock without key items, or one the user can open.
    template <typename HasItemFn>
    std::optional<std::uint32_t> KeyToGrant(DcDoorPolicy::LockSlot const* slots, std::size_t count,
                                            HasItemFn&& hasItem)
    {
        std::vector<std::uint32_t> const items = KeyItems(slots, count);
        for (std::uint32_t item : items)
            if (hasItem(item))
                return std::nullopt;
        if (items.empty())
            return std::nullopt;
        return items.front();
    }
}

#endif  // _PLAYERBOT_DCTESTOBJECTUSE_H
