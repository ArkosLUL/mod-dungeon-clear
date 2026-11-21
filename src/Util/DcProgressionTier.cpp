/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "Util/DcProgressionTier.h"

#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"

namespace DcProgressionTier
{
    bool Available()
    {
        return sObjectMgr->GetQuestTemplate(kQuestBase + 1) != nullptr;
    }

    std::uint8_t Get(Player* player)
    {
        if (!player)
            return 0;
        std::uint8_t tier = 0;
        for (std::uint8_t i = 1; i <= kMaxTier; ++i)
            if (player->GetQuestStatus(kQuestBase + i) == QUEST_STATUS_REWARDED)
                tier = i;
        return tier;
    }

    bool Hold(Player* player, std::uint8_t tier)
    {
        if (!player || !tier || !Available())
            return false;
        if (tier > kMaxTier)
            tier = kMaxTier;

        bool changed = false;
        for (std::uint8_t i = tier + 1; i <= kMaxTier; ++i)
            if (player->GetQuestStatus(kQuestBase + i) == QUEST_STATUS_REWARDED)
            {
                player->RemoveRewardedQuest(kQuestBase + i);
                changed = true;
            }

        for (std::uint8_t i = 1; i <= tier; ++i)
        {
            std::uint32_t const questId = kQuestBase + i;
            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            if (!quest || player->GetQuestStatus(questId) == QUEST_STATUS_REWARDED)
                continue;
            player->AddQuest(quest, nullptr);
            player->CompleteQuest(questId);
            player->RewardQuest(quest, 0, player, false, false);
            changed = true;
        }
        return changed;
    }
}
