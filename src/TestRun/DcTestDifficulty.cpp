/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcTestDifficulty.h"

#include <algorithm>
#include <cctype>

namespace DcTestDifficulty
{
    namespace
    {
        std::string Offered(std::array<bool, kRaidCount> const& available, bool heroicOnly)
        {
            std::string out;
            for (Raid r : {Raid::Normal10, Raid::Heroic10, Raid::Normal25, Raid::Heroic25})
                if (available[Value(r)] && (!heroicOnly || IsHeroic(r)))
                    out += (out.empty() ? "" : ", ") + std::string(Token(r));
            return out;
        }
    }

    std::optional<Raid> Parse(std::string const& text)
    {
        std::string lower = text;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (Raid d : {Raid::Normal10, Raid::Normal25, Raid::Heroic10, Raid::Heroic25})
            if (lower == Token(d))
                return d;
        return std::nullopt;
    }

    char const* Token(Raid d)
    {
        switch (d)
        {
            case Raid::Normal10: return "10n";
            case Raid::Normal25: return "25n";
            case Raid::Heroic10: return "10h";
            case Raid::Heroic25: return "25h";
        }
        return "?";
    }

    Resolved Resolve(std::string const& token, bool raidMap, bool rowHeroic, bool heroicKeyword,
                     std::optional<Raid> requested, std::array<bool, kRaidCount> const& available)
    {
        Resolved out;
        std::string const quoted = "'" + token + "'";

        if (!raidMap)
        {
            if (requested)
                out.err = quoted + " is a 5-man: diff= picks a raid difficulty, use heroic here";
            else if (heroicKeyword && !rowHeroic)
                out.err = quoted + " has no heroic mode (classic dungeons have none)";
            out.heroic = heroicKeyword;
            out.value = heroicKeyword ? 1 : 0;
            return out;
        }

        if (heroicKeyword)
        {
            std::string const heroics = Offered(available, true);
            if (heroics.empty())
            {
                std::string const offered = Offered(available, false);
                out.err = quoted + " has no heroic mode (offers " +
                          (offered.empty() ? std::string("none") : offered) + ")";
            }
            else
                out.err = quoted + " is a raid: pick heroic with diff= (" + heroics + ")";
            return out;
        }

        Raid const d = requested.value_or(Raid::Normal10);
        if (requested && !available[Value(d)])
        {
            std::string const offered = Offered(available, false);
            out.err = quoted + " has no " + Token(d) + " difficulty (offers " +
                      (offered.empty() ? std::string("none") : offered) + ")";
            return out;
        }
        out.value = Value(d);
        out.heroic = IsHeroic(d);
        return out;
    }

    std::uint32_t DefaultSize(std::uint32_t size, std::optional<Raid> requested, std::uint32_t cap,
                              std::uint32_t hardMax)
    {
        if (size || !requested)
            return size;
        return std::min(cap ? cap : NominalSize(*requested), hardMax);
    }

    std::string Label(bool heroic5, std::optional<Raid> requested)
    {
        if (requested)
            return std::string(" (") + Token(*requested) + ")";
        return heroic5 ? " (heroic)" : "";
    }
}
