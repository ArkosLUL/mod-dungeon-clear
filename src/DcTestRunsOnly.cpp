/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "DcTestRunsOnly.h"

#include <cctype>
#include <string>

#include "ObjectGuid.h"
#include "Player.h"

#include "Ai/Dungeon/DungeonClear/Settings/DcSettings.h"
#include "TestRun/DcTestRunManager.h"

namespace DcTestRunsOnly
{
    bool Enabled()
    {
        return DcSettings::GetBool(ObjectGuid::Empty, "TestRunsOnly");
    }

    bool Allows(Player* bot)
    {
        if (!Enabled())
            return true;
        return bot && DcTestRunManager::Instance().HoldsBot(bot->GetGUID());
    }

    bool IsStartKeyword(std::string_view msg)
    {
        std::size_t const first = msg.find_first_not_of(" \t");
        if (first == std::string_view::npos)
            return false;
        std::size_t const last = msg.find_last_not_of(" \t");

        std::string text;
        for (char c : msg.substr(first, last - first + 1))
            text += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

        for (std::string_view const keyword : {std::string_view("dc on"), std::string_view("dungeon clear on")})
        {
            std::string_view const view(text);
            if (view == keyword)
                return true;
            if (view.size() > keyword.size() && view.substr(0, keyword.size()) == keyword &&
                view[keyword.size()] == ' ')
                return true;
        }
        return false;
    }

    char const* RefusalText()
    {
        return "Dungeon clear only runs inside .dc test runs on this server "
               "(DungeonClear.TestRunsOnly = 1).";
    }
}
