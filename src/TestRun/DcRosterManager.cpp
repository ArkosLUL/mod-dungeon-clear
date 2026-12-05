/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "TestRun/DcRosterManager.h"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <system_error>
#include <unordered_set>

#include "AccountMgr.h"
#include "AreaDefines.h"
#include "CharacterCache.h"
#include "Config.h"
#include "DBCStores.h"
#include "DatabaseEnv.h"
#include "Item.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QueryResult.h"
#include "ReputationMgr.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "StringFormat.h"
#include "World.h"

#include "AiFactory.h"
#include "PlayerbotAI.h"
#include "PlayerbotFactory.h"
#include "Playerbots.h"
#include "RandomPlayerbotMgr.h"
#include "StatsWeightCalculator.h"

#include "TestRun/DcRosterGear.h"
#include "TestRun/DcRosterProfessions.h"
#include "TestRun/DcTestRunManager.h"
#include "Util/DcBotProvisioning.h"
#include "Util/DcPlayerbotsConfig.h"
#include "Util/DcPoolBots.h"
#include "Util/DcProgressionTier.h"
#include "Util/DcProvisionBudget.h"

static_assert(DcRosterPool::kEbonHoldMap == static_cast<uint32>(MAP_EBON_HOLD));
static_assert(static_cast<uint32>(DcRosterPool::kDeathKnightClass) == static_cast<uint32>(CLASS_DEATH_KNIGHT));
static_assert(DcRosterProfessions::kPrimary[0].skill == SKILL_ALCHEMY &&
              DcRosterProfessions::kPrimary[1].skill == SKILL_BLACKSMITHING &&
              DcRosterProfessions::kPrimary[2].skill == SKILL_ENCHANTING &&
              DcRosterProfessions::kPrimary[3].skill == SKILL_ENGINEERING &&
              DcRosterProfessions::kPrimary[4].skill == SKILL_HERBALISM &&
              DcRosterProfessions::kPrimary[5].skill == SKILL_INSCRIPTION &&
              DcRosterProfessions::kPrimary[6].skill == SKILL_JEWELCRAFTING &&
              DcRosterProfessions::kPrimary[7].skill == SKILL_LEATHERWORKING &&
              DcRosterProfessions::kPrimary[8].skill == SKILL_MINING &&
              DcRosterProfessions::kPrimary[9].skill == SKILL_SKINNING &&
              DcRosterProfessions::kPrimary[10].skill == SKILL_TAILORING);
static_assert(DcRosterProfessions::kAlchemy == SKILL_ALCHEMY);
static_assert(DcRosterGear::kRaid10Normal == static_cast<std::size_t>(RAID_DIFFICULTY_10MAN_NORMAL) &&
              DcRosterGear::kRaid25Normal == static_cast<std::size_t>(RAID_DIFFICULTY_25MAN_NORMAL) &&
              DcRosterGear::kRaid10Heroic == static_cast<std::size_t>(RAID_DIFFICULTY_10MAN_HEROIC) &&
              DcRosterGear::kRaid25Heroic == static_cast<std::size_t>(RAID_DIFFICULTY_25MAN_HEROIC) &&
              DcRosterGear::kRaidDifficulties == static_cast<std::size_t>(MAX_RAID_DIFFICULTY));

struct DcRosterManager::Job
{
    enum class Kind : uint8
    {
        Create,
        Gear,
        Respec,
        Professions,
    };

    enum class Stage : uint8
    {
        Accounts,
        Characters,
        Flush,
        Login,
        Provision,
        Done,
    };

    enum class Step : uint8
    {
        Login,
        Ready,
        Place,
        Roll,
        Rolled,
        Probe,
        Respec,
        Saved,
        Professions,
        Finish,
        Done,
        Failed,
    };

    struct SavedItem
    {
        uint8 slot = 0;
        uint32 entry = 0;
        int32 randomProp = 0;
    };

    struct Item
    {
        DcRosterPool::Work work;
        std::string account;  // create only
        uint32 accountId = 0;
        ObjectGuid guid;
        std::string name;
        Step step = Step::Login;
        bool parked = false;
        uint32 logins = 0;
        uint32 offlineMs = 0;
        uint32 placeMs = 0;
        int specNo = -1;
        std::string spec;
        DcRosterGear::Search search;
        std::vector<SavedItem> best;
        DcRosterPool::RespecOutcome respec;
        bool judged = false;
        uint32 saveWaitMs = 0;
        std::set<uint32> talentRows;  // the character_talent spells its last save leaves
        DcRosterProfessions::Outcome professions;
        std::shared_ptr<std::unordered_set<uint32> const> excluded;
        std::string error;
    };

    struct Granted
    {
        FactionEntry const* faction = nullptr;
        std::vector<uint32> items;
    };

    Kind kind = Kind::Create;
    std::string pool;
    DcRosterPool::Template tmpl;  // create only
    DcRosterPool::Record rec;
    uint32 target = 0;
    std::vector<Item> items;
    Stage stage = Stage::Login;
    uint32 stageMs = 0;
    uint32 pollMs = 0;
    bool loginsIssued = false;
    std::map<std::string, uint32> accounts;  // name -> id, 0 until readable
    std::set<std::string> accountsCreated;
    std::vector<std::size_t> flushPending;
    std::size_t cursor = 0;
    std::string failure;
    std::shared_ptr<std::unordered_set<uint32> const> excluded;
    std::vector<Granted> reputations;

    char const* Mode() const
    {
        switch (kind)
        {
            case Kind::Create: return "create";
            case Kind::Gear:   return "gear";
            case Kind::Respec: return "respec";
            case Kind::Professions: return "professions";
        }
        return "?";
    }
    std::string Tag() const { return "ROSTER " + pool; }
};

namespace
{
    using Job = DcRosterManager::Job;

    constexpr uint32 kPollMs = 500;
    constexpr uint32 kAccountWaitMs = 30 * 1000;
    constexpr uint32 kFlushWaitMs = 60 * 1000;
    constexpr uint32 kLoginBaseMs = 60 * 1000;
    constexpr uint32 kLoginPerMemberMs = 3 * 1000;
    constexpr uint32 kReloginAfterMs = 5 * 1000;
    constexpr uint32 kMaxLogins = 3;
    constexpr uint32 kPlaceWaitMs = 30 * 1000;
    constexpr uint32 kSaveWaitMs = 60 * 1000;

    uint64 NowUnixMs()
    {
        return static_cast<uint64>(std::time(nullptr)) * 1000;
    }

    char const* StageName(Job const& j)
    {
        switch (j.stage)
        {
            case Job::Stage::Accounts:   return "accounts";
            case Job::Stage::Characters: return "characters";
            case Job::Stage::Flush:      return "saving characters";
            case Job::Stage::Login:      return "logging in";
            case Job::Stage::Provision:
                return j.kind == Job::Kind::Respec        ? "respeccing"
                       : j.kind == Job::Kind::Professions ? "learning professions"
                                                          : "gearing";
            case Job::Stage::Done:       return "done";
        }
        return "?";
    }

    bool ReadFile(std::string const& path, std::string& out)
    {
        std::ifstream in(path, std::ios::in | std::ios::binary);
        if (!in.is_open())
            return false;
        std::ostringstream ss;
        ss << in.rdbuf();
        out = ss.str();
        return true;
    }

    // tmp + rename, so a crash mid-write never leaves a torn record
    bool WriteFileAtomic(std::string const& path, std::string const& text, std::string* why)
    {
        std::string const tmp = path + ".tmp";
        {
            std::ofstream f(tmp, std::ios::out | std::ios::trunc | std::ios::binary);
            if (!f.is_open())
            {
                *why = "cannot open " + tmp + " for writing";
                return false;
            }
            f << text;
            if (!f.good())
            {
                *why = "write to " + tmp + " failed";
                return false;
            }
        }
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec)
        {
            *why = "cannot move " + tmp + " over " + path + ": " + ec.message();
            return false;
        }
        return true;
    }

    void WriteRecord(Job& j)
    {
        j.rec.updatedAtMs = NowUnixMs();
        std::string why;
        if (!WriteFileAtomic(DcRosterManager::PathOf(DcRosterPool::RecordFile(j.pool)), DcRosterPool::ToJson(j.rec),
                             &why))
            LOG_ERROR("playerbots.dungeonclear", "{} could not save the pool record: {}", j.Tag(), why);
    }

    uint32 GearLimit(uint32 cap, uint32 quality)
    {
        return PlayerbotFactory::CalcMixedGearScore(cap, quality);
    }

    using ItemSet = std::unordered_set<uint32>;

    std::string JoinIds(std::vector<uint32> const& ids)
    {
        std::string joined;
        for (uint32 id : ids)
        {
            if (!joined.empty())
                joined += ',';
            joined += std::to_string(id);
        }
        return joined;
    }

    void AddLoot(char const* table, std::vector<uint32> lootIds, ItemSet& items)
    {
        std::set<uint32> seenRefs;
        while (!lootIds.empty())
        {
            std::vector<uint32> refs;
            if (QueryResult result =
                    WorldDatabase.Query("SELECT Item, Reference FROM {} WHERE Entry IN ({})", table, JoinIds(lootIds)))
                do
                {
                    Field const* fields = result->Fetch();
                    int32 const ref = fields[1].Get<int32>();
                    if (ref <= 0)
                        items.insert(fields[0].Get<uint32>());
                    else if (seenRefs.insert(static_cast<uint32>(ref)).second)
                        refs.push_back(static_cast<uint32>(ref));
                } while (result->NextRow());
            table = "reference_loot_template";
            lootIds = std::move(refs);
        }
    }

    bool AddSourceLootIds(DcRosterGear::GearSource const& source, bool excluded, std::vector<uint32>& creatureLoot,
                          std::vector<uint32>& chestLoot, std::string* why)
    {
        std::set<uint32> creatures;
        for (uint32 boss : source.bosses)
        {
            if (!sObjectMgr->GetCreatureTemplate(boss))
            {
                *why = Acore::StringFormat("'{}' names creature {}, which the world DB lacks", source.name, boss);
                return false;
            }
            creatures.insert(boss);
        }
        if (source.map)
            for (auto const& [spawn, data] : sObjectMgr->GetAllCreatureData())
                if (data.mapid == source.map)
                    for (uint32 entry : {data.id, data.id2, data.id3})
                        if (entry)
                            creatures.insert(entry);

        for (std::size_t d = 0; d < DcRosterGear::kRaidDifficulties; ++d)
        {
            if (source.excluded[d] != excluded)
                continue;
            for (uint32 creature : creatures)
            {
                CreatureTemplate const* base = sObjectMgr->GetCreatureTemplate(creature);
                uint32 const entry = !base ? 0 : d ? base->DifficultyEntry[d - 1] : creature;
                if (CreatureTemplate const* t = entry ? sObjectMgr->GetCreatureTemplate(entry) : nullptr; t && t->lootid)
                    creatureLoot.push_back(t->lootid);
            }
            for (DcRosterGear::PerDifficulty const& chest : source.chests)
            {
                GameObjectTemplate const* t = sObjectMgr->GetGameObjectTemplate(chest[d]);
                if (!t || !t->GetLootId())
                {
                    *why = Acore::StringFormat("'{}' names chest {}, which has no loot in the world DB", source.name,
                                               chest[d]);
                    return false;
                }
                chestLoot.push_back(t->GetLootId());
            }
        }
        return true;
    }

    struct Recipe
    {
        uint32 made = 0;
        std::vector<uint32> needs;
    };

    std::vector<Recipe> const& Recipes()
    {
        static std::vector<Recipe> const recipes = []
        {
            std::vector<Recipe> out;
            if (QueryResult result =
                    WorldDatabase.Query("SELECT DISTINCT item, ExtendedCost FROM npc_vendor WHERE ExtendedCost > 0"))
                do
                {
                    Field const* fields = result->Fetch();
                    int32 const item = fields[0].Get<int32>();
                    ItemExtendedCostEntry const* cost = sItemExtendedCostStore.LookupEntry(fields[1].Get<uint32>());
                    if (item <= 0 || !cost)
                        continue;
                    Recipe bought{static_cast<uint32>(item), {}};
                    for (uint32 req : cost->reqitem)
                        if (req)
                            bought.needs.push_back(req);
                    if (!bought.needs.empty())
                        out.push_back(std::move(bought));
                } while (result->NextRow());

            for (uint32 id = 0; id < sSpellMgr->GetSpellInfoStoreSize(); ++id)
            {
                SpellInfo const* spell = sSpellMgr->GetSpellInfo(id);
                if (!spell)
                    continue;
                std::vector<uint32> reagents;
                for (int32 reagent : spell->Reagent)
                    if (reagent > 0)
                        reagents.push_back(static_cast<uint32>(reagent));
                if (reagents.empty())
                    continue;
                for (SpellEffectInfo const& effect : spell->GetEffects())
                    if (effect.Effect == SPELL_EFFECT_CREATE_ITEM && effect.ItemType)
                        out.push_back({effect.ItemType, reagents});
            }
            return out;
        }();
        return recipes;
    }

    bool Blocks(DcRosterGear::GearSource const& source, ItemSet const& items, uint32 need)
    {
        if (std::find(source.currencies.begin(), source.currencies.end(), need) != source.currencies.end())
            return true;
        if (!items.contains(need))
            return false;
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(need);
        return proto && proto->Class != ITEM_CLASS_MONEY;
    }

    void AddMadeFrom(DcRosterGear::GearSource const& source, ItemSet& items)
    {
        for (bool grew = true; grew;)
        {
            grew = false;
            for (Recipe const& recipe : Recipes())
                if (!items.contains(recipe.made) &&
                    std::any_of(recipe.needs.begin(), recipe.needs.end(),
                                [&](uint32 need) { return Blocks(source, items, need); }))
                {
                    items.insert(recipe.made);
                    grew = true;
                }
        }
    }

    void AddByName(DcRosterGear::GearSource const& source, ItemSet& items)
    {
        std::set<std::pair<std::string, uint32>> named;
        for (uint32 item : items)
            if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(item))
                named.emplace(proto->Name1, proto->ItemLevel);
        for (auto const& [id, proto] : *sObjectMgr->GetItemTemplateStore())
            if (named.contains({proto.Name1, proto.ItemLevel}) ||
                (!source.namePrefix.empty() && std::string_view(proto.Name1).starts_with(source.namePrefix)))
                items.insert(id);
    }

    bool BuildGearSource(DcRosterGear::GearSource const& source, ItemSet& out, std::string* why)
    {
        std::vector<uint32> creatureLoot, chestLoot, keptCreatureLoot, keptChestLoot;
        if (!AddSourceLootIds(source, true, creatureLoot, chestLoot, why) ||
            !AddSourceLootIds(source, false, keptCreatureLoot, keptChestLoot, why))
            return false;

        ItemSet drops, kept;
        AddLoot("creature_loot_template", creatureLoot, drops);
        AddLoot("gameobject_loot_template", chestLoot, drops);
        AddLoot("creature_loot_template", keptCreatureLoot, kept);
        AddLoot("gameobject_loot_template", keptChestLoot, kept);

        out.insert(source.items.begin(), source.items.end());
        for (uint32 item : drops)
            if (ItemTemplate const* proto = sObjectMgr->GetItemTemplate(item);
                proto && proto->Quality >= ITEM_QUALITY_EPIC && !kept.contains(item))
                out.insert(item);
        AddMadeFrom(source, out);
        AddByName(source, out);
        if (out.empty())
        {
            *why = Acore::StringFormat("'{}' matched no items in the world DB", source.name);
            return false;
        }
        return true;
    }

    bool ResolveExcluded(std::vector<std::string> const& names, std::shared_ptr<ItemSet const>& out, std::string* why)
    {
        static std::map<std::string, ItemSet> built;
        out.reset();
        if (names.empty())
            return true;
        auto all = std::make_shared<ItemSet>();
        for (std::string const& name : names)
        {
            DcRosterGear::GearSource const* source = DcRosterGear::FindGearSource(name);
            if (!source)
            {
                *why = "exclude takes " + DcRosterGear::GearSourceNames() + ", not '" + name + "'";
                return false;
            }
            auto found = built.find(name);
            if (found == built.end())
            {
                ItemSet items;
                if (!BuildGearSource(*source, items, why))
                    return false;
                LOG_INFO("playerbots.dungeonclear", "ROSTER gear source '{}': {} items kept off pool members", name,
                         items.size());
                found = built.emplace(name, std::move(items)).first;
            }
            all->insert(found->second.begin(), found->second.end());
        }
        out = std::move(all);
        return true;
    }

    std::string ExcludeNote(std::vector<std::string> const& exclude)
    {
        std::string note;
        for (std::string const& name : exclude)
            note += (note.empty() ? ", excluding " : ", ") + name;
        return note;
    }

    bool ResolveReputations(std::vector<std::string> const& names, std::vector<Job::Granted>& out, std::string* why)
    {
        out.clear();
        for (std::string const& name : names)
        {
            DcRosterGear::Reputation const* rep = DcRosterGear::FindReputation(name);
            if (!rep)
            {
                *why = "reputation takes " + DcRosterGear::ReputationNames() + ", not '" + name + "'";
                return false;
            }
            Job::Granted granted;
            granted.faction = sFactionStore.LookupEntry(rep->faction);
            if (!granted.faction || granted.faction->reputationListID < 0)
            {
                *why = Acore::StringFormat("reputation '{}' names faction {}, which the client data lacks", name,
                                           rep->faction);
                return false;
            }
            for (auto const& [id, proto] : *sObjectMgr->GetItemTemplateStore())
                if (proto.RequiredReputationFaction == rep->faction &&
                    (proto.Class == ITEM_CLASS_WEAPON || proto.Class == ITEM_CLASS_ARMOR))
                    granted.items.push_back(id);
            out.push_back(std::move(granted));
        }
        return true;
    }

    std::shared_ptr<ItemSet const> MemberExcluded(Job const& j, Player* bot)
    {
        bool const anyItems = std::any_of(j.reputations.begin(), j.reputations.end(),
                                          [](Job::Granted const& g) { return !g.items.empty(); });
        if (!anyItems)
            return j.excluded;

        auto excluded = j.excluded ? std::make_shared<ItemSet>(*j.excluded) : std::make_shared<ItemSet>();
        StatsWeightCalculator calculator(bot);
        for (Job::Granted const& granted : j.reputations)
        {
            uint32 best = 0;
            float bestScore = 0.f;
            for (uint32 item : granted.items)
                if (float const score = calculator.CalculateItem(item); !best || score > bestScore)
                {
                    best = item;
                    bestScore = score;
                }
            for (uint32 item : granted.items)
                if (item != best)
                    excluded->insert(item);
        }
        return excluded;
    }

    bool WearsAny(Player* bot, ItemSet const& items)
    {
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
            if (Item const* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot); item && items.contains(item->GetEntry()))
                return true;
        return false;
    }

    std::string ReputationNote(std::vector<std::string> const& reputation)
    {
        std::string note;
        for (std::string const& name : reputation)
            note += (note.empty() ? ", exalted with " : ", ") + name;
        return note;
    }

    // the masterless login hands a member the random-bot strategies, this keeps it put
    void Park(Player* bot)
    {
        if (PlayerbotAI* ai = GET_PLAYERBOT_AI(bot))
        {
            ai->ChangeStrategy("+stay", BOT_STATE_NON_COMBAT);
            ai->ChangeStrategy("+passive", BOT_STATE_NON_COMBAT);
            ai->ChangeStrategy("+passive", BOT_STATE_COMBAT);
        }
    }

    void Logout(ObjectGuid guid)
    {
        if (guid && sRandomPlayerbotMgr.GetPlayerBot(guid))
            sRandomPlayerbotMgr.LogoutPlayerBot(guid);
    }

    uint32 SpentTalentPoints(Player* bot)
    {
        uint32 spent = 0;
        for (auto const& tab : AiFactory::GetPlayerSpecTabs(bot))
            spent += tab.second;
        return spent;
    }

    char const* RoleOf(Player* bot)
    {
        return PlayerbotAI::IsTank(bot, true) ? "tank" : PlayerbotAI::IsHeal(bot, true) ? "heal" : "dps";
    }

    DcRosterPool::TreePoints TreePointsOf(Player* bot)
    {
        DcRosterPool::TreePoints points{};
        for (auto const& tab : AiFactory::GetPlayerSpecTabs(bot))
            if (static_cast<std::size_t>(tab.first) < points.size())
                points[tab.first] = tab.second;
        return points;
    }

    // the link InitTalentsBySpecNo starts from at the member's level
    std::vector<std::vector<uint32>> const& SpecLink(Player* bot, int specNo)
    {
        auto const& links = DC_PB_CONFIG(ParsedSpecLinkOrder, parsedSpecLinkOrder)[bot->getClass()][specNo];
        uint32 level = std::min<uint32>(bot->GetLevel(), DEFAULT_MAX_LEVEL);
        while (level > 1 && level < DEFAULT_MAX_LEVEL && links[level].empty())
            --level;
        return links[level];
    }

    // the character_talent rows the member's talents stand for once every queued save has landed
    std::set<uint32> TalentRowsDue(Player* bot)
    {
        std::set<uint32> out;
        for (auto const& entry : bot->GetTalentMap())
            if (entry.second->State != PLAYERSPELL_NEW && entry.second->State != PLAYERSPELL_TEMPORARY)
                out.insert(entry.first);
        return out;
    }

    // Saves are queued, and with CharacterDatabase.WorkerThreads above 1 a later save can land
    // before an earlier one: talents saved while an older save is still queued come back mixed
    // with its rows (over the allowance, so the next login resets them all) or not at all.
    bool TalentRowsAre(ObjectGuid guid, std::set<uint32> const& due)
    {
        std::set<uint32> saved;
        if (QueryResult result =
                CharacterDatabase.Query("SELECT spell FROM character_talent WHERE guid = {}", guid.GetCounter()))
        {
            do
            {
                saved.insert((*result)[0].Get<uint32>());
            } while (result->NextRow());
        }
        return saved == due;
    }

    std::vector<Job::SavedItem> SnapshotGear(Player* bot)
    {
        std::vector<Job::SavedItem> out;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
            if (Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
                out.push_back({slot, item->GetEntry(), item->GetItemRandomPropertyId()});
        return out;
    }

    // re-equips a snapshot the way InitEquipment equips: fresh items, random suffix applied after.
    // No CanEquipNewItem gate: it refuses while the bot casts, is stunned or fights, and the
    // snapshot is a set the bot wore a few ticks ago, so a self-buff would leave it naked
    void RestoreGear(Player* bot, std::vector<Job::SavedItem> const& items)
    {
        bot->InterruptNonMeleeSpells(true);
        DcBotProvisioning::StripEquipment(bot);
        for (Job::SavedItem const& s : items)
        {
            uint16 const dest = (INVENTORY_SLOT_BAG_0 << 8) | s.slot;
            Item* item = bot->EquipNewItem(dest, s.entry, true);
            if (item && s.randomProp)
            {
                bot->_ApplyItemMods(item, s.slot, false);
                item->SetItemRandomProperties(s.randomProp);
                bot->_ApplyItemMods(item, s.slot, true);
            }
        }
    }

    uint32 KnownSpells(Player* bot)
    {
        uint32 n = 0;
        for (auto const& entry : bot->GetSpellMap())
            n += entry.second->State != PLAYERSPELL_REMOVED ? 1 : 0;
        return n;
    }

    uint32 ProfessionsAt(Player* bot, uint32 target)
    {
        uint32 n = 0;
        for (DcRosterProfessions::Profession const& p : DcRosterProfessions::kPrimary)
            n += bot->HasSkill(p.skill) && bot->GetPureSkillValue(p.skill) >= target ? 1 : 0;
        return n;
    }

    uint32 ProfessionEnchants(Player* bot)
    {
        static constexpr EnchantmentSlot kSlots[] = {PERM_ENCHANTMENT_SLOT, SOCK_ENCHANTMENT_SLOT,
                                                     SOCK_ENCHANTMENT_SLOT_2, SOCK_ENCHANTMENT_SLOT_3,
                                                     PRISMATIC_ENCHANTMENT_SLOT};
        uint32 n = 0;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (!item)
                continue;
            for (EnchantmentSlot e : kSlots)
            {
                SpellItemEnchantmentEntry const* enchant =
                    sSpellItemEnchantmentStore.LookupEntry(item->GetEnchantmentId(e));
                if (!enchant)
                    continue;
                ItemTemplate const* gem = enchant->GemID ? sObjectMgr->GetItemTemplate(enchant->GemID) : nullptr;
                uint32 const skill = enchant->requiredSkill ? enchant->requiredSkill : gem ? gem->RequiredSkill : 0;
                n += DcRosterProfessions::IsPrimary(skill) ? 1 : 0;
            }
        }
        return n;
    }

    void ReadPerks(Player* bot, DcRosterProfessions::Outcome& o)
    {
        for (DcRosterProfessions::Profession const& p : DcRosterProfessions::kPrimary)
        {
            uint32 const value = bot->GetPureSkillValue(p.skill);
            std::map<uint32, SkillLineAbilityEntry const*> topRank;
            for (SkillLineAbilityEntry const* a : GetSkillLineAbilitiesBySkillLine(p.skill))
            {
                if (a->AcquireMethod != SKILL_LINE_ABILITY_LEARNED_ON_SKILL_VALUE || a->MinSkillLineRank <= 1 ||
                    a->MinSkillLineRank > value)
                    continue;
                if ((a->RaceMask && !(a->RaceMask & bot->getRaceMask())) ||
                    (a->ClassMask && !(a->ClassMask & bot->getClassMask())))
                    continue;
                SkillLineAbilityEntry const*& best = topRank[sSpellMgr->GetFirstSpellInChain(a->Spell)];
                if (!best || a->MinSkillLineRank > best->MinSkillLineRank)
                    best = a;
            }
            for (auto const& chain : topRank)
            {
                uint32 const spell = chain.second->Spell;
                SpellInfo const* info = sSpellMgr->GetSpellInfo(spell);
                if (!info)
                    continue;
                if (!bot->HasSpell(spell))
                {
                    ++o.perksMissing;
                    continue;
                }
                uint32 const rank = info->GetRank();
                o.perks.push_back(rank ? Acore::StringFormat("{} {}", info->SpellName[0], rank)
                                       : std::string(info->SpellName[0]));
            }
        }
        o.mixology = bot->HasSpell(DcRosterProfessions::kMixology);
        if (o.mixology)
            o.perks.emplace_back("Mixology");
    }

    void LearnProfessions(Player* bot, PlayerbotFactory& factory, uint32 memberIndex, DcRosterProfessions::Outcome& o)
    {
        using namespace DcRosterProfessions;
        o.index = memberIndex;
        o.name = bot->GetName();
        o.target = TargetSkill(bot->GetLevel(), sWorld->getIntConfig(CONFIG_EXPANSION));
        o.professions = static_cast<uint32>(kPrimary.size());
        o.atTargetBefore = ProfessionsAt(bot, o.target);
        uint32 const spellsBefore = KnownSpells(bot);
        uint32 const ranks = RanksFor(o.target);

        for (Profession const& p : kPrimary)
        {
            uint32 rankSpell = p.firstRankSpell;
            for (uint32 r = 0; rankSpell && r < ranks; ++r, rankSpell = sSpellMgr->GetNextSpellInChain(rankSpell))
                if (!bot->HasSpell(rankSpell))
                    bot->learnSpell(rankSpell, false);
            if (bot->GetPureSkillValue(p.skill) < o.target)
                bot->SetSkill(p.skill, static_cast<uint16>(ranks), static_cast<uint16>(o.target),
                              std::max<uint16>(bot->GetPureMaxSkillValue(p.skill), static_cast<uint16>(o.target)));
        }

        // one pick per account: mod-shared-professions copies a specialization to every character on it
        uint32 const pick = memberIndex / static_cast<uint32>(DcRosterPool::kCharsPerAccount);
        for (Specialization const& s : Specializations())
            if (Choice const* c = ToLearn(s, [bot](uint32 spell) { return bot->HasSpell(spell); },
                                          bot->GetBaseSkillValue(s.skill), bot->GetLevel(), pick))
                bot->learnSpell(c->spell, false);
        for (Specialization const& s : Specializations())
            for (Choice const& c : s.choices)
                if (bot->HasSpell(c.spell))
                    o.specializations.emplace_back(c.name);

        if (bot->GetBaseSkillValue(kAlchemy) >= kMixologyMinSkill && !bot->HasSpell(kMixology))
            bot->learnSpell(kMixology, false);

        // keep after the skill loop, trainers only teach up to the skill the bot has
        factory.InitAvailableSpells();

        o.atTargetAfter = ProfessionsAt(bot, o.target);
        ReadPerks(bot, o);
        uint32 const spellsAfter = KnownSpells(bot);
        o.spellsLearned = spellsAfter > spellsBefore ? spellsAfter - spellsBefore : 0;
    }

    void ProfessionsPass(Player* bot, PlayerbotFactory& factory, uint32 memberIndex, DcRosterProfessions::Outcome& o)
    {
        o.enchantsBefore = ProfessionEnchants(bot);
        LearnProfessions(bot, factory, memberIndex, o);
        if (bot->GetLevel() >= DC_PB_CONFIG(MinEnchantingBotLevel, minEnchantingBotLevel))
            factory.ApplyEnchantAndGemsNew();
        o.enchantsAfter = ProfessionEnchants(bot);
    }

    void Enter(Job& j, Job::Stage s)
    {
        j.stage = s;
        j.stageMs = 0;
        j.pollMs = kPollMs;  // first poll of a stage is immediate
    }

    void Fail(Job& j, std::string const& why)
    {
        j.failure = why;
        Enter(j, Job::Stage::Done);
    }

    void FailItem(Job& j, Job::Item& it, std::string const& why)
    {
        it.step = Job::Step::Failed;
        it.error = why;
        Logout(it.guid);
        LOG_WARN("playerbots.dungeonclear", "{} member {} ({}): {}", j.Tag(), it.work.index + 1,
                 it.name.empty() ? std::string("no character") : it.name, why);
    }

    // True once the character database holds the talent rows every save queued for the member
    // leaves, polled every kPollMs. Fails the member with `why` once kSaveWaitMs have gone by
    // since the caller last zeroed saveWaitMs.
    bool SavesLanded(Job& j, Job::Item& it, Player* bot, uint32 diff, char const* why)
    {
        it.saveWaitMs += diff;
        if (j.pollMs < kPollMs)
            return false;
        j.pollMs = 0;
        if (TalentRowsAre(it.guid, TalentRowsDue(bot)))
            return true;
        if (it.saveWaitMs >= kSaveWaitMs)
            FailItem(j, it, why);
        return false;
    }

    void TickAccounts(Job& j)
    {
        if (j.pollMs < kPollMs)
            return;
        j.pollMs = 0;

        bool pending = false;
        for (auto& [name, id] : j.accounts)
        {
            if (id)
                continue;
            id = AccountMgr::GetId(name);
            if (id)
                continue;
            if (!j.accountsCreated.count(name))
            {
                AccountOpResult const res = sAccountMgr->CreateAccount(name, DcBotProvisioning::RandomPassword());
                if (res != AOR_OK && res != AOR_NAME_ALREADY_EXIST)
                {
                    Fail(j, "could not create account '" + name + "' (error " +
                                std::to_string(static_cast<uint32>(res)) + ")");
                    return;
                }
                j.accountsCreated.insert(name);
                LOG_INFO("playerbots.dungeonclear",
                         "{} created account '{}' (random password, not recorded: `account set password` if needed)",
                         j.Tag(), name);
            }
            pending = true;
        }
        if (pending)
        {
            if (j.stageMs >= kAccountWaitMs)
                Fail(j, "the new accounts never showed up in the login database");
            return;
        }

        auto const& rnd = DC_PB_CONFIG(RandomBotAccounts, randomBotAccounts);
        for (auto const& [name, id] : j.accounts)
            if (std::find(rnd.begin(), rnd.end(), id) != rnd.end())
            {
                Fail(j, "account '" + name + "' is one of Playerbots.RandomBotAccounts, the bot rotation would "
                        "log its characters in and out");
                return;
            }
        for (Job::Item& it : j.items)
            if (auto const found = j.accounts.find(it.account); found != j.accounts.end())
                it.accountId = found->second;
        Enter(j, Job::Stage::Characters);
    }

    void TickCharacters(Job& j)
    {
        for (std::size_t i = 0; i < j.items.size(); ++i)
        {
            Job::Item& it = j.items[i];
            if (!it.work.needsCharacter || it.step == Job::Step::Failed)
                continue;
            DcRosterPool::TemplateMember const& tm = j.tmpl.members[it.work.index];

            for (uint32 attempt = 0;; ++attempt)
            {
                std::string const name = DcRosterPool::MemberName(j.tmpl, it.work.index, attempt);
                if (name.empty())
                {
                    FailItem(j, it, "no usable character name left (" + DcRosterPool::MemberName(j.tmpl, it.work.index, 0) +
                                        " and its variants are taken or not allowed)");
                    break;
                }

                if (ObjectGuid const existing = sCharacterCache->GetCharacterGuidByName(name))
                {
                    CharacterCacheEntry const* entry = sCharacterCache->GetCharacterCacheByGuid(existing);
                    if (!entry || entry->AccountId != it.accountId)
                        continue;
                    // ours from an earlier create whose record was lost
                    if (entry->Class != tm.classId || entry->Race != tm.race)
                    {
                        FailItem(j, it, "'" + name + "' on " + it.account + " is not the " + DcRosterPool::RaceName(tm.race) +
                                            " " + DcRosterPool::ClassName(tm.classId) + " the template lists");
                        break;
                    }
                    it.guid = existing;
                    it.name = name;
                    LOG_INFO("playerbots.dungeonclear", "{} member {} is the existing {} on {}", j.Tag(),
                             it.work.index + 1, name, it.account);
                    break;
                }

                if (ObjectMgr::CheckPlayerName(name, true) != CHAR_NAME_SUCCESS)
                    continue;

                std::string why;
                ObjectGuid created;
                if (!DcBotProvisioning::CreateCharacter(it.accountId, name, tm.race, tm.classId, tm.gender, &created, &why))
                {
                    FailItem(j, it, why);
                    break;
                }
                it.guid = created;
                it.name = name;
                j.flushPending.push_back(i);
                LOG_INFO("playerbots.dungeonclear", "{} created member {} {} ({} {} {}) on {}", j.Tag(),
                         it.work.index + 1, name, DcRosterPool::RaceName(tm.race), DcRosterPool::ClassName(tm.classId),
                         tm.spec, it.account);
                break;
            }

            if (it.step == Job::Step::Failed)
                continue;
            DcRosterPool::MemberRecord& m = j.rec.Upsert(it.work.index);
            m.name = it.name;
            m.guid = it.guid.GetRawValue();
            m.account = it.account;
            m.classId = tm.classId;
            m.spec = tm.spec;
            m.race = tm.race;
            m.gender = tm.gender;
            m.provisioned = false;
        }
        WriteRecord(j);
        Enter(j, Job::Stage::Flush);
    }

    // a fresh character can't log in until its queued save is readable
    void TickFlush(Job& j)
    {
        if (j.pollMs < kPollMs)
            return;
        j.pollMs = 0;

        while (!j.flushPending.empty())
        {
            Job::Item& it = j.items[j.flushPending.front()];
            CharacterDatabasePreparedStatement* stmt = CharacterDatabase.GetPreparedStatement(CHAR_SEL_CHECK_NAME);
            stmt->SetData(0, it.name);
            if (!CharacterDatabase.Query(stmt))
                break;
            j.flushPending.erase(j.flushPending.begin());
        }
        if (j.flushPending.empty())
        {
            Enter(j, Job::Stage::Login);
            return;
        }
        if (j.stageMs >= kFlushWaitMs)
        {
            for (std::size_t i : j.flushPending)
                FailItem(j, j.items[i], "its save never reached the character database");
            j.flushPending.clear();
            Enter(j, Job::Stage::Login);
        }
    }

    void TickLogin(Job& j)
    {
        if (!j.loginsIssued)
        {
            j.loginsIssued = true;
            for (Job::Item& it : j.items)
            {
                if (it.step == Job::Step::Failed)
                    continue;
                if (ObjectAccessor::FindConnectedPlayer(it.guid))
                {
                    if (!sRandomPlayerbotMgr.GetPlayerBot(it.guid))
                        FailItem(j, it, "is logged in by a player or another bot holder");
                    continue;
                }
                sRandomPlayerbotMgr.AddPlayerBot(it.guid, 0);
                ++it.logins;
            }
        }

        bool waiting = false;
        for (Job::Item& it : j.items)
        {
            if (it.step != Job::Step::Login)
                continue;
            Player* bot = ObjectAccessor::FindPlayer(it.guid);
            if (bot && bot->IsInWorld() && GET_PLAYERBOT_AI(bot))
            {
                // pool members are guildless by construction
                DcBotProvisioning::UndoLoginGuild(bot, 0, j.Tag());
                Park(bot);
                it.parked = true;
                it.step = Job::Step::Ready;
            }
            else
                waiting = true;
        }
        if (waiting)
        {
            if (j.stageMs < kLoginBaseMs + kLoginPerMemberMs * static_cast<uint32>(j.items.size()))
                return;
            for (Job::Item& it : j.items)
                if (it.step == Job::Step::Login)
                    FailItem(j, it, "did not finish logging in");
        }
        Enter(j, Job::Stage::Provision);
    }

    void Measure(Job& j, Job::Item& it, Player* bot)
    {
        uint32 const cap = it.search.cap;
        float const avg = DcBotProvisioning::AverageItemLevel(bot);
        if (DcRosterGear::Feed(it.search, avg))
            it.best = SnapshotGear(bot);
        LOG_DEBUG("playerbots.dungeonclear", "{} {} gear roll {} at cap {}: average {:.1f}", j.Tag(), it.name,
                  it.search.probes, cap, avg);
        it.step = it.search.done ? Job::Step::Finish : Job::Step::Probe;
    }

    void FinishItem(Job& j, Job::Item& it, Player* bot)
    {
        if (!it.search.LastIsBest())
        {
            RestoreGear(bot, it.best);
            float const restored = DcBotProvisioning::AverageItemLevel(bot);
            if (restored + 1.f < it.search.bestAvg)
            {
                FailItem(j, it, Acore::StringFormat("best roll restored at average ilvl {:.1f}, rolled {:.1f}",
                                                    restored, it.search.bestAvg));
                return;
            }
        }
        DcProgressionTier::Hold(bot, static_cast<uint8>(j.rec.tier));

        PlayerbotFactory factory(bot, bot->GetLevel(), j.rec.quality, GearLimit(it.search.bestCap, j.rec.quality));
        ProfessionsPass(bot, factory, it.work.index, it.professions);
        factory.InitAmmo();

        DcRosterPool::MemberRecord& m = j.rec.Upsert(it.work.index);
        m.name = bot->GetName();
        m.guid = it.guid.GetRawValue();
        if (!it.account.empty())
            m.account = it.account;
        m.classId = bot->getClass();
        m.race = bot->getRace();
        m.gender = bot->getGender();
        m.spec = it.spec;
        m.role = RoleOf(bot);
        m.level = bot->GetLevel();
        m.ilvl = DcBotProvisioning::AverageItemLevel(bot);
        m.cap = it.search.bestCap;
        // a rolled member is geared once TickSaved finds its new talents in the character database
        m.provisioned = !it.work.fullRoll;

        bot->SaveToDB(false, false);
        WriteRecord(j);
        LOG_INFO("playerbots.dungeonclear", "{} member {} {} geared: {} {}, level {}, average ilvl {:.1f} at cap {} "
                 "({} rolls), tier {}",
                 j.Tag(), it.work.index + 1, m.name, m.spec, m.role, m.level, m.ilvl, m.cap, it.search.probes,
                 DcProgressionTier::Get(bot));
        LOG_INFO("playerbots.dungeonclear", "{} member {}", j.Tag(), DcRosterProfessions::Describe(it.professions));
        if (it.work.fullRoll)
            it.talentRows = TalentRowsDue(bot);
        Logout(it.guid);
        it.saveWaitMs = 0;
        it.step = it.work.fullRoll ? Job::Step::Saved : Job::Step::Done;
    }

    void ProfessionsItem(Job& j, Job::Item& it, Player* bot)
    {
        PlayerbotFactory factory(bot, bot->GetLevel());
        ProfessionsPass(bot, factory, it.work.index, it.professions);
        bot->SaveToDB(false, false);
        LOG_INFO("playerbots.dungeonclear", "{} member {}", j.Tag(), DcRosterProfessions::Describe(it.professions));
        Logout(it.guid);
        it.step = Job::Step::Done;
    }

    bool OnEbonHold(Player* bot)
    {
        return DcRosterPool::PlanPlacement(bot->getClass(), bot->GetMapId(), bot->m_homebindMapId).move;
    }

    // True once the member stands and is bound where the core grants all its talent points. The
    // far teleport ends on the holder's worldport ack a tick later; until then EvictToCapital is false.
    bool Place(Job& j, Job::Item& it, Player* bot, uint32 diff)
    {
        DcRosterPool::Placement const p =
            DcRosterPool::PlanPlacement(bot->getClass(), bot->GetMapId(), bot->m_homebindMapId);
        if (!p.move)
            return true;

        bool const alliance = bot->GetTeamId(true) == TEAM_ALLIANCE;
        if (!DcPoolBots::EvictToCapital(bot, alliance, j.Tag().c_str(), j.Mode()))
        {
            it.placeMs += diff;
            if (it.placeMs >= kPlaceWaitMs)
                FailItem(j, it, Acore::StringFormat("did not reach {} from map {}", DcPoolBots::CapitalName(alliance),
                                                    bot->GetMapId()));
            return false;
        }
        if (p.rebind)
            bot->SetHomebind(bot->GetWorldLocation(), bot->GetAreaId());
        LOG_INFO("playerbots.dungeonclear", "{} member {} {} placed in {} from map {}{}", j.Tag(), it.work.index + 1,
                 it.name, DcPoolBots::CapitalName(alliance), it.respec.mapBefore,
                 p.rebind ? ", homebind moved there" : "");
        return true;
    }

    // Reads the talents against the recorded spec into the outcome. False when the spec has no
    // talent link to learn, the member failed.
    bool Judge(Job& j, Job::Item& it, Player* bot)
    {
        DcRosterPool::TreePoints const spec = DcRosterPool::LinkPoints(SpecLink(bot, it.specNo));
        if (!spec[0] && !spec[1] && !spec[2])
        {
            FailItem(j, it, "no Playerbots.PremadeSpecLink for '" + it.spec + "' at level " +
                                std::to_string(bot->GetLevel()));
            return false;
        }

        // forms off, as the run reads it: a cat druid in bear form reads tank
        bot->RemoveAurasByType(SPELL_AURA_MOD_SHAPESHIFT);
        std::string const role = RoleOf(bot);
        DcRosterPool::MemberRecord const* m = j.rec.Find(it.work.index);
        DcRosterPool::RespecOutcome& o = it.respec;
        o.index = it.work.index;
        o.name = bot->GetName();
        o.spec = it.spec;
        o.roleBefore = m ? m->role : std::string();
        o.readBefore = AiFactory::GetPlayerSpecName(bot) + " " + role;
        o.drift = DcRosterPool::SpecDrift(TreePointsOf(bot), bot->CalculateTalentsPoints(), spec, role, o.roleBefore);
        return true;
    }

    void ReadAfter(DcRosterPool::RespecOutcome& o, Player* bot)
    {
        o.roleAfter = RoleOf(bot);
        o.mapAfter = bot->GetMapId();
        o.homeAfter = bot->m_homebindMapId;
        o.talentsAfter = SpentTalentPoints(bot);
        o.allowance = bot->CalculateTalentsPoints();
    }

    void LeaveAlone(Job& j, Job::Item& it, Player* bot)
    {
        ReadAfter(it.respec, bot);
        LOG_INFO("playerbots.dungeonclear", "{} member {}", j.Tag(), DcRosterPool::DescribeRespec(it.respec));
        Logout(it.guid);
        it.step = Job::Step::Done;
    }

    // The talent half of a roll: the same spec template, then glyphs, which read the talents.
    void RespecItem(Job& j, Job::Item& it, Player* bot)
    {
        // free points still hold the allowance the login worked out, on Ebon Hold if it was there
        bot->InitTalentForLevel();
        PlayerbotFactory::InitTalentsBySpecNo(bot, it.specNo, true);

        PlayerbotFactory factory(bot, bot->GetLevel());
        factory.InitGlyphs(false);

        DcRosterPool::RespecOutcome& o = it.respec;
        o.respecced = true;
        ReadAfter(o, bot);

        // a run picks members by the recorded role and refuses one whose talents read another
        j.rec.Upsert(it.work.index).role = o.roleAfter;
        bot->SaveToDB(false, false);
        it.talentRows = TalentRowsDue(bot);
        WriteRecord(j);
        Logout(it.guid);
        it.saveWaitMs = 0;
        it.step = Job::Step::Saved;
    }

    // logged out by now, done once its respec or final roster save has reached the character database
    void TickSaved(Job& j, Job::Item& it, uint32 diff)
    {
        it.saveWaitMs += diff;
        if (j.pollMs < kPollMs)
            return;
        j.pollMs = 0;
        if (TalentRowsAre(it.guid, it.talentRows))
        {
            if (j.kind == Job::Kind::Respec)
                LOG_INFO("playerbots.dungeonclear", "{} member {}", j.Tag(), DcRosterPool::DescribeRespec(it.respec));
            else
            {
                j.rec.Upsert(it.work.index).provisioned = true;
                WriteRecord(j);
            }
            it.step = Job::Step::Done;
            ++j.cursor;
        }
        else if (it.saveWaitMs >= kSaveWaitMs)
            FailItem(j, it, "its new talents never showed up in the character database");
    }

    void TickProvision(Job& j, uint32 diff)
    {
        while (j.cursor < j.items.size() &&
               (j.items[j.cursor].step == Job::Step::Done || j.items[j.cursor].step == Job::Step::Failed))
            ++j.cursor;
        if (j.cursor >= j.items.size())
        {
            Enter(j, Job::Stage::Done);
            return;
        }

        Job::Item& it = j.items[j.cursor];
        if (it.step == Job::Step::Saved)
        {
            TickSaved(j, it, diff);
            return;
        }
        Player* bot = ObjectAccessor::FindPlayer(it.guid);
        if (!bot || !bot->IsInWorld() || !GET_PLAYERBOT_AI(bot))
        {
            // Playerbots.DisabledWithoutRealPlayer logs every bot out while no player is online
            it.parked = false;
            it.offlineMs += diff;
            if (!ObjectAccessor::FindConnectedPlayer(it.guid) && it.offlineMs >= kReloginAfterMs)
            {
                if (it.logins >= kMaxLogins)
                {
                    FailItem(j, it, "kept getting logged out (Playerbots.DisabledWithoutRealPlayer?)");
                    return;
                }
                sRandomPlayerbotMgr.AddPlayerBot(it.guid, 0);
                ++it.logins;
                it.offlineMs = 0;
            }
            else if (it.offlineMs >= kLoginBaseMs)
                FailItem(j, it, "went offline and did not come back");
            return;
        }
        it.offlineMs = 0;
        if (!it.parked)
        {
            DcBotProvisioning::UndoLoginGuild(bot, 0, j.Tag());
            Park(bot);
            it.parked = true;
            // The roll's talents lived in memory and the logout saved them while Randomize's own save
            // could still be queued, so the reloaded talents may be mixed or reset: roll again.
            if (it.work.fullRoll)
            {
                it.saveWaitMs = 0;
                if (it.step == Job::Step::Rolled || it.step == Job::Step::Probe || it.step == Job::Step::Finish)
                    it.step = Job::Step::Ready;
            }
        }

        uint8 const tier = static_cast<uint8>(j.rec.tier);
        switch (it.step)
        {
            case Job::Step::Ready:
            {
                DcRosterPool::MemberRecord const* m = j.rec.Find(it.work.index);
                std::string const spec =
                    j.kind == Job::Kind::Create ? j.tmpl.members[it.work.index].spec : (m ? m->spec : std::string());
                it.spec = spec;
                if (it.work.fullRoll || j.kind == Job::Kind::Respec)
                {
                    std::string picked;
                    it.specNo = DcBotProvisioning::ResolveSpecNo(bot->getClass(), spec.c_str(), spec.c_str(), &picked);
                    if (it.specNo < 0)
                    {
                        FailItem(j, it, std::string("no Playerbots.PremadeSpecName '") + spec + "' for " +
                                            DcRosterPool::ClassName(bot->getClass()));
                        return;
                    }
                    it.spec = picked;
                }
                DcProgressionTier::Hold(bot, tier);
                for (Job::Granted const& granted : j.reputations)
                    bot->GetReputationMgr().SetReputation(granted.faction,
                                                          static_cast<float>(ReputationMgr::Reputation_Cap));
                it.excluded.reset();
                it.search = DcRosterGear::StartSearch(j.target);
                it.respec.mapBefore = bot->GetMapId();
                it.respec.homeBefore = bot->m_homebindMapId;
                it.respec.talentsBefore = SpentTalentPoints(bot);
                it.step = Job::Step::Place;
                return;
            }
            case Job::Step::Place:
                if (!Place(j, it, bot, diff))
                    return;
                if (j.kind == Job::Kind::Respec)
                    it.step = Job::Step::Respec;
                else if (j.kind == Job::Kind::Professions)
                    it.step = Job::Step::Professions;
                else if (it.work.fullRoll)
                {
                    it.saveWaitMs = 0;
                    it.step = Job::Step::Roll;
                }
                else
                    it.step = Job::Step::Probe;
                return;
            case Job::Step::Roll:
                // talents learned on Ebon Hold stop at its allowance
                if (OnEbonHold(bot))
                {
                    it.step = Job::Step::Place;
                    return;
                }
                // the roll rewrites the talents, which a login save landing after it would delete or mix
                if (!SavesLanded(j, it, bot, diff, "its login save never settled in the character database"))
                    return;
                if (!DcProvisionBudget::Take())
                    return;
                DcBotProvisioning::Roll(bot, j.rec.level, j.rec.quality, GearLimit(it.search.cap, j.rec.quality),
                                        it.specNo, j.excluded.get());
                // a spec or level change rerolls a geared member, which is not geared again until TickSaved
                if (DcRosterPool::MemberRecord& m = j.rec.Upsert(it.work.index); m.provisioned)
                {
                    m.provisioned = false;
                    WriteRecord(j);
                }
                Park(bot);
                // Randomize puts the bot in a bot guild
                DcBotProvisioning::UndoLoginGuild(bot, 0, j.Tag());
                it.saveWaitMs = 0;
                it.step = Job::Step::Rolled;
                return;
            case Job::Step::Rolled:
                // Randomize clears every rewarded quest, the tier quests too, and each reward Hold gives
                // back saves the bot in full, the spec's talents with it: none may overtake Randomize's save
                if (!SavesLanded(j, it, bot, diff, "its roll's save never settled in the character database"))
                    return;
                DcProgressionTier::Hold(bot, tier);
                it.saveWaitMs = 0;
                it.excluded = MemberExcluded(j, bot);
                if (it.excluded && WearsAny(bot, *it.excluded))
                    it.step = Job::Step::Probe;
                else
                    Measure(j, it, bot);
                return;
            case Job::Step::Probe:
            {
                if (!DcProvisionBudget::Take())
                    return;
                if (!it.excluded)
                    it.excluded = MemberExcluded(j, bot);
                PlayerbotFactory factory(bot, bot->GetLevel(), j.rec.quality, GearLimit(it.search.cap, j.rec.quality));
                factory.SetExcludedItems(it.excluded.get());
                factory.InitEquipment(false, true);
                Measure(j, it, bot);
                return;
            }
            case Job::Step::Respec:
                if (OnEbonHold(bot))
                {
                    it.step = Job::Step::Place;
                    return;
                }
                if (!it.judged)
                {
                    it.judged = true;
                    if (!Judge(j, it, bot))
                        return;
                    if (it.respec.drift.empty())
                    {
                        LeaveAlone(j, it, bot);
                        ++j.cursor;
                        return;
                    }
                    it.saveWaitMs = 0;
                }
                // a login that reset the talents queued a save deleting them
                if (!SavesLanded(j, it, bot, diff, "its login save never settled in the character database"))
                    return;
                if (!DcProvisionBudget::Take())
                    return;
                RespecItem(j, it, bot);
                return;
            case Job::Step::Professions:
                if (!DcProvisionBudget::Take())
                    return;
                ProfessionsItem(j, it, bot);
                ++j.cursor;
                return;
            case Job::Step::Finish:
                // the final save must not overtake Hold's either, they carry the spec's talents in a pool with a tier
                if (it.work.fullRoll &&
                    !SavesLanded(j, it, bot, diff, "its tier quest saves never settled in the character database"))
                    return;
                if (!DcProvisionBudget::Take())
                    return;
                FinishItem(j, it, bot);
                return;
            default:
                return;
        }
    }
}

DcRosterManager& DcRosterManager::Instance()
{
    static DcRosterManager instance;
    return instance;
}

DcRosterManager::DcRosterManager() = default;
DcRosterManager::~DcRosterManager() = default;

std::string DcRosterManager::PathOf(std::string const& file)
{
    // string-valued, so DcSettings can't hold it; showLogs=false, the default is the answer
    std::string const dir = sConfigMgr->GetOption<std::string>("DungeonClear.TestRun.RosterDir", "", false);
    if (dir.empty())
        return file;
    return dir.back() == '/' ? dir + file : dir + "/" + file;
}

bool DcRosterManager::StartJob(std::unique_ptr<Job> job, std::string* msg)
{
    auto busy = [&](std::string const& name) -> bool
    {
        if (msg)
            *msg = "Roster pool '" + job->pool + "' busy: a live test run holds " + name + ", .dc test stop it or wait";
        return false;
    };
    for (Job::Item const& it : job->items)
        if (it.guid && DcTestRunManager::Instance().IsReserved(it.guid))
            return busy(it.name);
    for (DcRosterPool::MemberRecord const& m : job->rec.members)
        if (m.guid && DcTestRunManager::Instance().IsReserved(ObjectGuid(m.guid)))
            return busy(m.name);

    if (msg && job->kind == Job::Kind::Respec)
        *msg = Acore::StringFormat("Roster pool '{}': respec started for {} member(s). Each one whose talents "
                                   "disagree with its recorded spec learns that spec's talents and glyphs again, "
                                   "the others are left alone. .dc test roster list {} shows progress and, once "
                                   "done, each member's result.",
                                   job->pool, job->items.size(), job->pool);
    else if (msg && job->kind == Job::Kind::Professions)
        *msg = Acore::StringFormat("Roster pool '{}': professions started for {} member(s): all {} primary "
                                   "professions to {} with their perks and recipes, then enchants and gems. .dc test "
                                   "roster list {} shows progress and, once done, each member's result.",
                                   job->pool, job->items.size(), DcRosterProfessions::kPrimary.size(),
                                   DcRosterProfessions::TargetSkill(job->rec.level,
                                                                    sWorld->getIntConfig(CONFIG_EXPANSION)),
                                   job->pool);
    else if (msg)
        *msg = Acore::StringFormat("Roster pool '{}': {} started for {} member(s), target ilvl {}{}{}. "
                                   ".dc test roster list {} shows progress.",
                                   job->pool, job->Mode(), job->items.size(), job->target,
                                   job->rec.tier ? Acore::StringFormat(", tier {}", job->rec.tier) : std::string(),
                                   ExcludeNote(job->rec.exclude) + ReputationNote(job->rec.reputation), job->pool);
    LOG_INFO("playerbots.dungeonclear", "{} {} started: {} member(s), target ilvl {}, tier {}, record {}", job->Tag(),
             job->Mode(), job->items.size(), job->target, job->rec.tier,
             PathOf(DcRosterPool::RecordFile(job->pool)));
    _job = std::move(job);
    return true;
}

bool DcRosterManager::Create(std::string const& pool, std::string* msg)
{
    auto fail = [&](std::string const& why) -> bool
    {
        if (msg)
            *msg = "Roster pool not created: " + why;
        return false;
    };

    if (std::string const bad = DcRosterPool::ValidatePoolName(pool); !bad.empty())
        return fail(bad);
    if (_job)
        return fail(std::string("a roster ") + _job->Mode() + " for pool '" + _job->pool + "' is still running");

    std::string const tmplPath = PathOf(DcRosterPool::TemplateFile(pool));
    std::string text;
    if (!ReadFile(tmplPath, text))
        return fail("no template at " + tmplPath + " (directory: DungeonClear.TestRun.RosterDir)");
    DcRosterPool::TemplateParse parsed = DcRosterPool::ParseTemplate(text, pool);
    if (!parsed.ok)
        return fail(tmplPath + ", " + parsed.err);

    // The record keeps the resolved name, so a partial spec ("prot") compared as typed would
    // re-roll its member on every create.
    for (std::size_t i = 0; i < parsed.tmpl.members.size(); ++i)
    {
        DcRosterPool::TemplateMember& m = parsed.tmpl.members[i];
        std::string picked;
        if (DcBotProvisioning::ResolveSpecNo(m.classId, m.spec.c_str(), m.spec.c_str(), &picked) < 0)
            return fail(tmplPath + ", member " + std::to_string(i + 1) + ": no Playerbots.PremadeSpecName '" +
                        m.spec + "' for " + DcRosterPool::ClassName(m.classId));
        m.spec = picked;
    }

    std::string const prefix = DC_PB_CONFIG(RandomBotAccountPrefix, randomBotAccountPrefix);
    for (std::size_t i = 0; i < parsed.tmpl.members.size(); i += DcRosterPool::kCharsPerAccount)
    {
        std::string const account = DcRosterPool::AccountName(pool, i);
        if (DcRosterPool::AccountClashesWithPrefix(account, prefix))
            return fail("account '" + account + "' starts with Playerbots.RandomBotAccountPrefix '" + prefix +
                        "', the random bot rotation would take it over");
    }

    auto job = std::make_unique<Job>();
    job->kind = Job::Kind::Create;
    job->pool = pool;

    std::string const recPath = PathOf(DcRosterPool::RecordFile(pool));
    std::string recText;
    if (ReadFile(recPath, recText))
    {
        std::string why;
        if (!DcRosterPool::FromJson(recText, job->rec, &why))
            return fail(recPath + ": " + why);
        if (job->rec.pool != pool)
            return fail(recPath + " belongs to pool '" + job->rec.pool + "'");
    }

    DcRosterPool::WorkPlan const plan = DcRosterPool::PlanCreate(parsed.tmpl, job->rec);
    if (!plan.ok)
        return fail(plan.err);
    if (plan.work.empty())
    {
        // runs hold the record's tier at every login, so a tier fixed in the template needs no regear
        std::string note;
        bool const tierChanged = job->rec.tier != parsed.tmpl.tier;
        bool const excludeChanged = job->rec.exclude != parsed.tmpl.exclude;
        bool const reputationChanged = job->rec.reputation != parsed.tmpl.reputation;
        if (tierChanged || excludeChanged || reputationChanged)
        {
            job->rec.tier = parsed.tmpl.tier;
            job->rec.exclude = parsed.tmpl.exclude;
            job->rec.reputation = parsed.tmpl.reputation;
            job->rec.updatedAtMs = NowUnixMs();
            std::string why;
            if (!WriteFileAtomic(recPath, DcRosterPool::ToJson(job->rec), &why))
                return fail(why);
            if (tierChanged)
                note = Acore::StringFormat(", tier now {}", job->rec.tier);
            if (excludeChanged)
                note += job->rec.exclude.empty() ? ", excluding nothing now" : ExcludeNote(job->rec.exclude) + " now";
            if (reputationChanged)
                note += job->rec.reputation.empty() ? ", no reputation now"
                                                    : ReputationNote(job->rec.reputation) + " now";
        }
        if (msg)
            *msg = Acore::StringFormat("Roster pool '{}' already has all {} members geared{}; "
                                       ".dc test roster gear {} <ilvl> re-gears it.",
                                       pool, parsed.tmpl.members.size(), note, pool);
        return true;
    }

    job->rec.pool = pool;
    job->rec.tier = parsed.tmpl.tier;
    job->rec.level = parsed.tmpl.level;
    job->rec.quality = parsed.tmpl.quality;
    job->rec.exclude = parsed.tmpl.exclude;
    job->rec.reputation = parsed.tmpl.reputation;
    if (std::string why; !ResolveExcluded(job->rec.exclude, job->excluded, &why) ||
                         !ResolveReputations(job->rec.reputation, job->reputations, &why))
        return fail(tmplPath + ", " + why);
    if (!job->rec.ilvl)
        job->rec.ilvl = parsed.tmpl.ilvl;
    job->target = job->rec.ilvl;
    job->tmpl = std::move(parsed.tmpl);

    for (DcRosterPool::Work const& w : plan.work)
    {
        Job::Item it;
        it.work = w;
        it.account = DcRosterPool::AccountName(pool, w.index);
        if (DcRosterPool::MemberRecord const* m = job->rec.Find(w.index); m && m->guid)
        {
            it.guid = ObjectGuid(m->guid);
            it.name = m->name;
        }
        if (w.needsCharacter)
            job->accounts.emplace(it.account, 0);
        job->items.push_back(std::move(it));
    }
    Enter(*job, job->accounts.empty() ? Job::Stage::Login : Job::Stage::Accounts);
    return StartJob(std::move(job), msg);
}

bool DcRosterManager::Gear(std::string const& pool, uint32 ilvl, std::string* msg)
{
    auto fail = [&](std::string const& why) -> bool
    {
        if (msg)
            *msg = "Roster pool not re-geared: " + why;
        return false;
    };

    if (std::string const bad = DcRosterPool::ValidatePoolName(pool); !bad.empty())
        return fail(bad);
    if (ilvl < 1 || ilvl > 400)
        return fail("ilvl must be 1-400");
    if (_job)
        return fail(std::string("a roster ") + _job->Mode() + " for pool '" + _job->pool + "' is still running");

    auto job = std::make_unique<Job>();
    std::string const recPath = PathOf(DcRosterPool::RecordFile(pool));
    std::string recText;
    if (!ReadFile(recPath, recText))
        return fail("pool '" + pool + "' has no record at " + recPath + ", .dc test roster create " + pool + " first");
    std::string why;
    if (!DcRosterPool::FromJson(recText, job->rec, &why))
        return fail(recPath + ": " + why);

    DcRosterPool::WorkPlan const plan = DcRosterPool::PlanGear(job->rec);
    if (!plan.ok)
        return fail(plan.err);
    if (!ResolveExcluded(job->rec.exclude, job->excluded, &why) ||
        !ResolveReputations(job->rec.reputation, job->reputations, &why))
        return fail(recPath + ", " + why);

    job->kind = Job::Kind::Gear;
    job->pool = pool;
    job->rec.pool = pool;
    job->rec.ilvl = ilvl;
    job->target = ilvl;
    for (DcRosterPool::Work const& w : plan.work)
    {
        Job::Item it;
        it.work = w;
        if (DcRosterPool::MemberRecord const* m = job->rec.Find(w.index))
        {
            it.guid = ObjectGuid(m->guid);
            it.name = m->name;
        }
        job->items.push_back(std::move(it));
    }
    Enter(*job, Job::Stage::Login);
    return StartJob(std::move(job), msg);
}

bool DcRosterManager::Respec(std::string const& pool, std::string* msg)
{
    auto fail = [&](std::string const& why) -> bool
    {
        if (msg)
            *msg = "Roster pool not respecced: " + why;
        return false;
    };

    if (std::string const bad = DcRosterPool::ValidatePoolName(pool); !bad.empty())
        return fail(bad);
    if (_job)
        return fail(std::string("a roster ") + _job->Mode() + " for pool '" + _job->pool + "' is still running");

    auto job = std::make_unique<Job>();
    std::string const recPath = PathOf(DcRosterPool::RecordFile(pool));
    std::string recText;
    if (!ReadFile(recPath, recText))
        return fail("pool '" + pool + "' has no record at " + recPath + ", .dc test roster create " + pool + " first");
    std::string why;
    if (!DcRosterPool::FromJson(recText, job->rec, &why))
        return fail(recPath + ": " + why);

    DcRosterPool::WorkPlan const plan = DcRosterPool::PlanRespec(job->rec);
    if (plan.work.empty())
    {
        if (msg)
            *msg = "Roster pool '" + pool + "' has no geared member, nothing to respec.";
        return true;
    }

    job->kind = Job::Kind::Respec;
    job->pool = pool;
    job->rec.pool = pool;
    job->target = job->rec.ilvl;
    for (DcRosterPool::Work const& w : plan.work)
    {
        Job::Item it;
        it.work = w;
        if (DcRosterPool::MemberRecord const* m = job->rec.Find(w.index))
        {
            it.guid = ObjectGuid(m->guid);
            it.name = m->name;
        }
        job->items.push_back(std::move(it));
    }
    Enter(*job, Job::Stage::Login);
    return StartJob(std::move(job), msg);
}

bool DcRosterManager::Professions(std::string const& pool, std::string* msg)
{
    auto fail = [&](std::string const& why) -> bool
    {
        if (msg)
            *msg = "Roster pool not given professions: " + why;
        return false;
    };

    if (std::string const bad = DcRosterPool::ValidatePoolName(pool); !bad.empty())
        return fail(bad);
    if (_job)
        return fail(std::string("a roster ") + _job->Mode() + " for pool '" + _job->pool + "' is still running");

    auto job = std::make_unique<Job>();
    std::string const recPath = PathOf(DcRosterPool::RecordFile(pool));
    std::string recText;
    if (!ReadFile(recPath, recText))
        return fail("pool '" + pool + "' has no record at " + recPath + ", .dc test roster create " + pool + " first");
    std::string why;
    if (!DcRosterPool::FromJson(recText, job->rec, &why))
        return fail(recPath + ": " + why);

    DcRosterPool::WorkPlan const plan = DcRosterPool::PlanProfessions(job->rec);
    if (plan.work.empty())
    {
        if (msg)
            *msg = "Roster pool '" + pool + "' has no geared member, nothing to give professions to.";
        return true;
    }

    job->kind = Job::Kind::Professions;
    job->pool = pool;
    job->rec.pool = pool;
    job->target = job->rec.ilvl;
    for (DcRosterPool::Work const& w : plan.work)
    {
        Job::Item it;
        it.work = w;
        if (DcRosterPool::MemberRecord const* m = job->rec.Find(w.index))
        {
            it.guid = ObjectGuid(m->guid);
            it.name = m->name;
        }
        job->items.push_back(std::move(it));
    }
    Enter(*job, Job::Stage::Login);
    return StartJob(std::move(job), msg);
}

DcRosterManager::LoadResult DcRosterManager::LoadForRun(std::string const& pool, DcRosterPool::Record* out,
                                                        std::string* why) const
{
    if (_job && _job->pool == pool)
    {
        if (why)
            *why = std::string("a roster ") + _job->Mode() + " is working on pool '" + pool + "'";
        return LoadResult::Busy;
    }
    std::string const recPath = PathOf(DcRosterPool::RecordFile(pool));
    std::string text;
    if (!ReadFile(recPath, text))
    {
        if (why)
            *why = "no roster pool '" + pool + "' (no " + recPath + "): .dc test roster create " + pool;
        return LoadResult::Missing;
    }
    std::string err;
    if (!DcRosterPool::FromJson(text, *out, &err))
    {
        if (why)
            *why = recPath + ": " + err;
        return LoadResult::Missing;
    }
    return LoadResult::Ok;
}

bool DcRosterManager::Holds(ObjectGuid guid) const
{
    if (!_job)
        return false;
    return std::any_of(_job->items.begin(), _job->items.end(),
                       [guid](Job::Item const& it) { return it.guid == guid; });
}

std::vector<std::string> DcRosterManager::List(std::string const& pool) const
{
    std::vector<std::string> out;
    if (std::string const bad = DcRosterPool::ValidatePoolName(pool); !bad.empty())
    {
        out.push_back(bad);
        return out;
    }

    std::string const recPath = PathOf(DcRosterPool::RecordFile(pool));
    std::string text;
    DcRosterPool::Record rec;
    std::string err;
    if (!ReadFile(recPath, text))
    {
        std::string const tmplPath = PathOf(DcRosterPool::TemplateFile(pool));
        std::string tmplText;
        out.push_back(ReadFile(tmplPath, tmplText)
                          ? "Roster pool '" + pool + "' is not created yet: .dc test roster create " + pool +
                                " (template " + tmplPath + ")"
                          : "No roster pool '" + pool + "': write " + tmplPath + ", then .dc test roster create " + pool);
    }
    else if (!DcRosterPool::FromJson(text, rec, &err))
        out.push_back(recPath + ": " + err);
    else
    {
        std::size_t geared = 0;
        for (DcRosterPool::MemberRecord const& m : rec.members)
            geared += m.provisioned ? 1 : 0;
        out.push_back(Acore::StringFormat("Roster pool '{}': {} members ({} geared), target ilvl {}, worn average {:.1f}, "
                                          "tier {}, level {}{}, record {}",
                                          pool, rec.members.size(), geared, rec.ilvl, rec.AverageIlvl(),
                                          rec.tier, rec.level, ExcludeNote(rec.exclude) + ReputationNote(rec.reputation),
                                          recPath));
        for (DcRosterPool::MemberRecord const& m : rec.members)
            out.push_back(Acore::StringFormat("  #{:<2} {:<12} {:<11} {:<13} {:<4} ilvl {:5.1f} cap {:<3} level {:<2} "
                                              "guid {} {}{}",
                                              m.index + 1, m.name, DcRosterPool::ClassName(m.classId), m.spec,
                                              m.role.empty() ? "-" : m.role, m.ilvl, m.cap, m.level, m.guid,
                                              m.account, m.provisioned ? "" : " (not geared yet)"));
    }

    if (_job && _job->pool == pool)
    {
        std::size_t done = 0, failed = 0;
        for (Job::Item const& it : _job->items)
        {
            done += it.step == Job::Step::Done ? 1 : 0;
            failed += it.step == Job::Step::Failed ? 1 : 0;
        }
        out.push_back(Acore::StringFormat("  {} running: {}, {}/{} done, {} failed", _job->Mode(),
                                          StageName(*_job), done, _job->items.size(), failed));
    }
    else if (auto const last = _lastJobs.find(pool); last != _lastJobs.end())
    {
        out.push_back("  last job: " + last->second.outcome);
        for (std::string const& line : last->second.members)
            out.push_back("    " + line);
    }
    return out;
}

void DcRosterManager::EndJob(std::string const& outcome, std::vector<std::string> members)
{
    for (Job::Item const& it : _job->items)
        Logout(it.guid);
    LOG_INFO("playerbots.dungeonclear", "{} {} {}", _job->Tag(), _job->Mode(), outcome);
    LastJob& last = _lastJobs[_job->pool];
    last.outcome = "pool '" + _job->pool + "' " + _job->Mode() + " " + outcome;
    last.members = std::move(members);
    _job.reset();
}

void DcRosterManager::Tick(uint32 diff)
{
    if (!_job)
        return;

    Job& j = *_job;
    j.stageMs += diff;
    j.pollMs += diff;
    switch (j.stage)
    {
        case Job::Stage::Accounts:
            TickAccounts(j);
            break;
        case Job::Stage::Characters:
            TickCharacters(j);
            break;
        case Job::Stage::Flush:
            TickFlush(j);
            break;
        case Job::Stage::Login:
            TickLogin(j);
            break;
        case Job::Stage::Provision:
            TickProvision(j, diff);
            break;
        case Job::Stage::Done:
            break;
    }
    if (j.stage != Job::Stage::Done)
        return;

    if (!j.failure.empty())
    {
        EndJob("failed: " + j.failure);
        return;
    }

    std::size_t done = 0;
    std::size_t complete = 0;
    std::size_t respecced = 0;
    std::string failures;
    std::vector<std::string> members;
    for (Job::Item const& it : j.items)
    {
        std::string const failure =
            Acore::StringFormat("#{} {}: {}", it.work.index + 1, it.name.empty() ? "-" : it.name,
                                it.error.empty() ? std::string("not finished") : it.error);
        bool const professions = j.kind == Job::Kind::Professions;
        if (it.step == Job::Step::Done)
        {
            ++done;
            if (professions)
                complete += DcRosterProfessions::Complete(it.professions) ? 1 : 0;
            else
                complete += DcRosterPool::RespecComplete(it.respec) ? 1 : 0;
            respecced += it.respec.respecced ? 1 : 0;
        }
        else
            failures += "; " + failure;
        if (j.kind == Job::Kind::Respec)
            members.push_back(it.step == Job::Step::Done ? DcRosterPool::DescribeRespec(it.respec) : failure);
        else if (professions)
            members.push_back(it.step == Job::Step::Done ? DcRosterProfessions::Describe(it.professions) : failure);
    }
    WriteRecord(j);
    if (j.kind == Job::Kind::Respec)
        EndJob(Acore::StringFormat("finished: {} respecced, {} already on their spec, {}/{} at full talents off "
                                   "Ebon Hold{}",
                                   respecced, done - respecced, complete, j.items.size(), failures),
               std::move(members));
    else if (j.kind == Job::Kind::Professions)
        EndJob(Acore::StringFormat("finished: {}/{} with every primary profession at {}, its perks and Mixology{}",
                                   complete, j.items.size(),
                                   DcRosterProfessions::TargetSkill(j.rec.level,
                                                                    sWorld->getIntConfig(CONFIG_EXPANSION)),
                                   failures),
               std::move(members));
    else
        EndJob(Acore::StringFormat("finished: {}/{} geared, pool average ilvl {:.1f} (target {}){}", done,
                                   j.items.size(), j.rec.AverageIlvl(), j.target, failures));
}
