/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcTestBlessings.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

#include "ObjectAccessor.h"
#include "ObjectGuid.h"
#include "Player.h"
#include "SpellInfo.h"
#include "SpellMgr.h"

#include "PaladinBlessingAction.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"

// PaladinBlessingPlanner::Plan() only hands out the next cast. The assignment it makes on the way,
// and the blessings it found on the members, are private, so they are reached the way
// AiObjectContextAccess.h reaches its registries: a rename over there fails to compile here.
namespace dc_blessing_access
{
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-template-friend"
#endif

    template <typename Tag, typename Tag::type Ptr>
    struct Robber
    {
        friend typename Tag::type get(Tag) { return Ptr; }
    };

    struct IntendedTag
    {
        typedef std::unordered_map<ObjectGuid, ai::blessing::BaseBlessingCategory>
            ai::blessing::PaladinBlessingPlanner::*type;
        friend type get(IntendedTag);
    };
    struct CoverageTag
    {
        typedef ai::blessing::CoverageMap ai::blessing::PaladinBlessingPlanner::*type;
        friend type get(CoverageTag);
    };

    template struct Robber<IntendedTag, &ai::blessing::PaladinBlessingPlanner::_intended>;
    template struct Robber<CoverageTag, &ai::blessing::PaladinBlessingPlanner::_coverage>;

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
}

using namespace ai::blessing;

namespace
{
    std::string NameOf(BaseBlessingCategory category)
    {
        return BlessingSpellName(ToSingleVariant(category));
    }

    // The core refuses our aura under a stronger "highest wins" buff (Battle Shout against Might),
    // and the planner leaves such a member alone.
    bool Outranked(Player* paladin, Player* member, BaseBlessingCategory category)
    {
        std::optional<uint32> id = HighestKnownBlessingRank(paladin, category, true);
        if (!id)
            id = HighestKnownBlessingRank(paladin, category, false);
        SpellInfo const* const spell = id ? sSpellMgr->GetSpellInfo(*id) : nullptr;
        if (!spell)
            return false;

        uint8 auraMask = 0;
        for (uint8 i = 0; i < MAX_SPELL_EFFECTS; ++i)
            if (spell->Effects[i].IsAura())
                auraMask |= 1 << i;
        for (uint8 i = 0; i < MAX_SPELL_EFFECTS; ++i)
            if ((auraMask & (1 << i)) &&
                !member->IsHighestExclusiveAuraEffect(spell, spell->Effects[i].ApplyAuraName,
                                                      spell->Effects[i].CalcValue(paladin), auraMask))
                return true;
        return false;
    }

    // the checks the planner's own picks run before they call a member uncovered
    bool Given(PlayerbotAI* botAI, Player* member, BaseBlessingCategory category, CoverageMap const& coverage)
    {
        Player* const paladin = botAI->GetBot();
        return IsCoveredByMe(botAI, member, category, coverage) || HasHumanBlessing(member, category, coverage) ||
               HasStrongerBlessing(member, category, HighestKnownBlessingStrength(paladin, category), coverage) ||
               Outranked(paladin, member, category);
    }
}

std::vector<DcTestRepull::PaladinPlan> DcTestBlessings::Plans(std::vector<Player*> const& members)
{
    std::vector<DcTestRepull::PaladinPlan> plans;
    for (Player* paladin : members)
    {
        PlayerbotAI* const botAI = paladin->getClass() == CLASS_PALADIN ? GET_PLAYERBOT_AI(paladin) : nullptr;
        // keep equal to CastBlessingAction::isUseful
        if (!botAI || (botAI->IsInVehicle() && !botAI->IsInVehicle(false, false, true)))
            continue;

        PaladinBlessingPlanner planner(botAI);
        PendingBlessing const next = planner.Plan();

        DcTestRepull::PaladinPlan plan;
        plan.paladin = paladin->GetName();
        CoverageMap const& coverage = planner.*get(dc_blessing_access::CoverageTag{});
        for (auto const& [guid, category] : planner.*get(dc_blessing_access::IntendedTag{}))
            if (Player* member = guid.IsPlayer() ? ObjectAccessor::FindPlayer(guid) : nullptr)
                plan.planned.push_back(
                    {NameOf(category), member->GetName(), Given(botAI, member, category, coverage)});
        if (Unit* target = next.spellId ? botAI->GetUnit(next.target) : nullptr)
        {
            plan.castBlessing = NameOf(next.category);
            plan.castTarget = target->GetName();
        }
        plans.push_back(std::move(plan));
    }
    return plans;
}
