/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _DC_TEST_RUNS_ONLY_H
#define _DC_TEST_RUNS_ONLY_H

#include <string_view>

class Player;

// `DungeonClear.TestRunsOnly` (default 0). At 1 the module keeps its hands off
// every bot that no live `.dc test` run holds: DcStrategyGate installs nothing
// on it and strips what it finds, `dc on` refuses, the stock values and actions
// DC registers over (dps target, party member to heal, loot roll, auto release)
// answer as stock, and the queue fills open nothing. Read live, so `.reload
// config` applies it within one strategy-gate sweep.
namespace DcTestRunsOnly
{
    constexpr bool Allows(bool testRunsOnly, bool inTestRun)
    {
        return !testRunsOnly || inTestRun;
    }

    bool Enabled();

    // Whether DC may act on this bot. Safe from map threads.
    bool Allows(Player* bot);

    // The chat keywords that start a clear: `dc on` / `dungeon clear on`, with
    // or without a wing, any case.
    bool IsStartKeyword(std::string_view msg);

    char const* RefusalText();
}

#endif  // _DC_TEST_RUNS_ONLY_H
