/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCMAPUPDATEWATCH_H
#define _PLAYERBOT_DCMAPUPDATEWATCH_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace DcMapUpdateWatch
{
    namespace Detail
    {
        inline std::mutex guard;
        inline std::unordered_map<std::uint32_t, std::uint32_t> counts;
        inline std::atomic<bool> any{false};
    }

    inline void Watch(std::uint32_t instanceId)
    {
        std::lock_guard<std::mutex> lock(Detail::guard);
        Detail::counts[instanceId] = 0;
        Detail::any.store(true, std::memory_order_release);
    }

    inline void Unwatch(std::uint32_t instanceId)
    {
        std::lock_guard<std::mutex> lock(Detail::guard);
        Detail::counts.erase(instanceId);
        Detail::any.store(!Detail::counts.empty(), std::memory_order_release);
    }

    inline std::uint32_t Updates(std::uint32_t instanceId)
    {
        std::lock_guard<std::mutex> lock(Detail::guard);
        auto const it = Detail::counts.find(instanceId);
        return it == Detail::counts.end() ? 0 : it->second;
    }

    // called from map threads, several at once
    inline void Updated(std::uint32_t instanceId)
    {
        if (!Detail::any.load(std::memory_order_acquire))
            return;
        std::lock_guard<std::mutex> lock(Detail::guard);
        if (auto const it = Detail::counts.find(instanceId); it != Detail::counts.end())
            ++it->second;
    }
}

#endif  // _PLAYERBOT_DCMAPUPDATEWATCH_H
