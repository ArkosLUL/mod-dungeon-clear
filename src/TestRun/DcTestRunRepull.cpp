/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

// DcTestRunJob's re-pull glue: samples the instance for DcTestRepull and
// carries out its actions.

#include "TestRun/DcTestRunJob.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <list>
#include <utility>
#include <vector>

#include "CellImpl.h"
#include "CharmInfo.h"
#include "Creature.h"
#include "DBCStores.h"
#include "GameObject.h"
#include "GossipDef.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "InstanceScript.h"
#include "Item.h"
#include "Log.h"
#include "Map.h"
#include "MotionMaster.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Pet.h"
#include "Player.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "StringFormat.h"
#include "Transport.h"
#include "TypeContainerVisitor.h"
#include "Vehicle.h"
#include "WorldPacket.h"
#include "WorldSession.h"

#include "AiFactory.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotFactory.h"
#include "Playerbots.h"

#include "Ai/Dungeon/DungeonClear/DcApproachState.h"
#include "Ai/Dungeon/DungeonClear/DcPullContext.h"
#include "Ai/Dungeon/DungeonClear/DcValueKeys.h"
#include "Ai/Dungeon/DungeonClear/Settings/DcSettings.h"
#include "Ai/Dungeon/DungeonClear/Util/ChunkedPathfinder.h"
#include "Ai/Dungeon/DungeonClear/Util/DcRun.h"
#include "Ai/Dungeon/DungeonClear/Util/DcTargeting.h"
#include "Ai/Dungeon/DungeonClear/Util/DungeonClearTuning.h"
#include "TestRun/DcTestBlessings.h"
#include "TestRun/DcTestObjectUse.h"
#include "Util/DcProvisionBudget.h"

using DcTestDungeonRegistry::GossipPick;

namespace
{
    constexpr uint32 kSpellSpiritOfRedemption = 27827;
    constexpr uint32 kSpellExhaustion = 57723;
    constexpr uint32 kSpellSated = 57724;
    constexpr uint32 kSpellMisdirection = 34477;
    constexpr uint32 kSpellTricksOfTheTrade = 57934;

    // grid search range for script summons, the spawn store never holds them
    constexpr float kSummonScanRange = 200.0f;
    // a held gossip start names the gossip NPCs this close to the raid
    constexpr float kGossipScanRange = 50.0f;
    constexpr std::size_t kMaxNamedInHold = 5;
    // how much farther off its vehicle a rider may stand after the vehicle's move
    constexpr float kCarryToleranceYd = 5.0f;
    // keep equal to the range of playerbots' "nearest vehicles far", the only vehicles a bot boards
    constexpr float kBoardSightRange = 200.0f;

    std::string JoinEntries(std::vector<uint32> const& entries)
    {
        std::string out;
        for (uint32 entry : entries)
            out += (out.empty() ? "" : "/") + std::to_string(entry);
        return out;
    }

    char const* YesNo(bool b)
    {
        return b ? "yes" : "no";
    }

    struct SpawnBodies
    {
        Creature* living = nullptr;
        Creature* dead = nullptr;
    };

    SpawnBodies BodiesOfSpawn(Map* map, uint32 spawnId)
    {
        SpawnBodies out;
        auto const bounds = map->GetCreatureBySpawnIdStore().equal_range(spawnId);
        for (auto it = bounds.first; it != bounds.second; ++it)
            if (Creature* c = it->second; c && c->IsInWorld())
                (c->IsAlive() ? out.living : out.dead) = c;
        return out;
    }

    struct EntryCollector
    {
        std::vector<uint32> const& entries;
        std::vector<Creature*> out{};

        void Visit(std::unordered_map<ObjectGuid, Creature*>& m)
        {
            for (auto const& kv : m)
                if (kv.second && std::find(entries.begin(), entries.end(), kv.second->GetEntry()) != entries.end())
                    out.push_back(kv.second);
        }

        template <class T>
        void Visit(std::unordered_map<ObjectGuid, T*>&)
        {
        }
    };

    std::string DescribeObjectState(GameObject const* go)
    {
        GOState const state = go->GetGoState();
        char const* const stateName = state == GO_STATE_READY    ? "ready"
                                      : state == GO_STATE_ACTIVE ? "active"
                                                                 : "active alternative";
        char const* lootName = "not ready";
        switch (go->getLootState())
        {
            case GO_NOT_READY:        lootName = "not ready"; break;
            case GO_READY:            lootName = "ready"; break;
            case GO_ACTIVATED:        lootName = "activated"; break;
            case GO_JUST_DEACTIVATED: lootName = "just deactivated"; break;
        }
        return Acore::StringFormat("{}, loot {}{}", stateName, lootName,
                                   go->HasGameObjectFlag(GO_FLAG_IN_USE) ? ", in use" : "");
    }

    // shared by every run's refresh; world thread only, like every job tick
    DcTestRepull::RefreshPacer g_refreshPacer;

    std::vector<DcTestRepull::VehicleSeen> VehiclesSeenBy(Player* bot)
    {
        std::list<Creature*> nearby;
        Acore::AnyUnitInObjectRangeCheck check(bot, kBoardSightRange);
        Acore::CreatureListSearcher<Acore::AnyUnitInObjectRangeCheck> searcher(bot, nearby, check);
        Cell::VisitObjects(bot, searcher, kBoardSightRange);

        std::vector<DcTestRepull::VehicleSeen> seen;
        for (Creature* c : nearby)
        {
            Vehicle* kit = c->GetVehicleKit();
            if (!kit || c->GetVehicleBase())
                continue;
            DcTestRepull::VehicleSeen v;
            v.entry = c->GetEntry();
            v.distance = bot->GetExactDist(c);
            v.spellClick = c->HasNpcFlag(UNIT_NPC_FLAG_SPELLCLICK);
            v.inUse = kit->IsVehicleInUse();
            v.freeSeats = kit->GetAvailableSeatCount();
            v.inSight = bot->IsWithinLOSInMap(c);
            seen.push_back(v);
        }
        return seen;
    }

    uint64 NowEpochMs()
    {
        return static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::system_clock::now().time_since_epoch())
                                       .count());
    }

    uint64 SteadyMs()
    {
        return static_cast<uint64>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                       std::chrono::steady_clock::now().time_since_epoch())
                                       .count());
    }

    void RevivePet(Player* owner, Pet* pet)
    {
        float x, y, z;
        owner->GetClosePoint(x, y, z, pet->GetCombatReach(), PET_FOLLOW_DIST, pet->GetFollowAngle());
        pet->NearTeleportTo(x, y, z, owner->GetOrientation());
        pet->Relocate(x, y, z, owner->GetOrientation());
        pet->ReplaceAllDynamicFlags(UNIT_DYNFLAG_NONE);
        pet->RemoveUnitFlag(UNIT_FLAG_SKINNABLE);
        pet->setDeathState(DeathState::Alive);
        pet->ClearUnitState(uint32(UNIT_STATE_ALL_STATE & ~(UNIT_STATE_POSSESSED)));
        pet->SetHealth(pet->GetMaxHealth());
        pet->SetDisplayId(pet->GetNativeDisplayId());
        if (CharmInfo* ci = pet->GetCharmInfo())
        {
            ci->SetIsAtStay(false);
            ci->SetIsFollowing(false);
        }
        pet->SavePetToDB(PET_SAVE_AS_CURRENT);
    }

    constexpr uint32 kNpcGhostpawAlpha = 3825;
    constexpr uint32 kNpcTundraCrawler = 25454;
    constexpr char kTundraCrawlerTalents[] = "21003100312120101112";

    CreatureTemplate const* Npc(uint32 entry)
    {
        return sObjectMgr->GetCreatureTemplate(entry);
    }

    struct PetTalentPick
    {
        TalentEntry const* talent;
        uint32 rank;
    };

    std::vector<PetTalentPick> PetTalentPicks(Pet* pet, std::string const& link)
    {
        std::vector<PetTalentPick> picks;
        CreatureFamilyEntry const* family = sCreatureFamilyStore.LookupEntry(pet->GetCreatureTemplate()->family);
        if (!family || family->petTalentType < 0)
            return picks;

        uint32 const typeMask = 1u << family->petTalentType;
        for (std::vector<uint32> const& order : PlayerbotAIConfig::ParseTempPetTalentsOrder(family->petTalentType, link))
        {
            for (uint32 i = 0; i < sTalentStore.GetNumRows(); ++i)
            {
                TalentEntry const* talent = sTalentStore.LookupEntry(i);
                if (!talent || talent->Row != order[0] || talent->Col != order[1])
                    continue;
                TalentTabEntry const* tab = sTalentTabStore.LookupEntry(talent->TalentTab);
                if (tab && (tab->petTalentMask & typeMask))
                {
                    picks.push_back({talent, order[2]});
                    break;
                }
            }
        }
        std::sort(picks.begin(), picks.end(), [](PetTalentPick const& a, PetTalentPick const& b)
                  { return a.talent->Row != b.talent->Row ? a.talent->Row < b.talent->Row : a.talent->Col < b.talent->Col; });
        return picks;
    }

    uint32 PetTalentRank(Pet* pet, TalentEntry const* talent)
    {
        for (uint32 rank = MAX_TALENT_RANK; rank > 0; --rank)
            if (talent->RankID[rank - 1] && pet->HasSpell(talent->RankID[rank - 1]))
                return rank;
        return 0;
    }

    bool HoldsTalents(Pet* pet, std::vector<PetTalentPick> const& picks)
    {
        uint32 spent = 0;
        for (PetTalentPick const& pick : picks)
        {
            if (PetTalentRank(pet, pick.talent) != pick.rank)
                return false;
            spent += pick.rank;
        }
        return uint32(pet->GetMaxTalentPointsForLevel(pet->GetLevel())) == spent + uint32(pet->GetFreeTalentPoints());
    }

    void LearnTalents(Player* owner, Pet* pet, std::vector<PetTalentPick> const& picks)
    {
        pet->resetTalents();
        for (PetTalentPick const& pick : picks)
            owner->LearnPetTalent(pet->GetGUID(), pick.talent->TalentID, pick.rank - 1);
        owner->SendTalentsInfoData(true);
    }

    void DropHunterPets(Player* bot)
    {
        if (Pet* pet = bot->GetPet())
            bot->RemovePet(pet, PET_SAVE_AS_DELETED);
        if (PetStable* stable = bot->GetPetStable())
        {
            if (stable->CurrentPet && stable->CurrentPet->Type == HUNTER_PET)
            {
                Pet::DeleteFromDB(stable->CurrentPet->PetNumber);
                stable->CurrentPet.reset();
            }
            for (auto it = stable->UnslottedPets.begin(); it != stable->UnslottedPets.end();)
            {
                if (it->Type != HUNTER_PET)
                {
                    ++it;
                    continue;
                }
                Pet::DeleteFromDB(it->PetNumber);
                it = stable->UnslottedPets.erase(it);
            }
        }
        // SavePetToDB silently skips a hunter pet while another pet is stored as temp unsummoned
        bot->SetTemporaryUnsummonedPetNumber(0);
    }

    Pet* TamePet(Player* bot, uint32 entry)
    {
        Pet* pet = bot->CreateTamedPetFrom(entry, 0);
        if (!pet)
            return nullptr;
        pet->GetMap()->AddToMap(pet->ToCreature());
        bot->SetMinion(pet, true);
        pet->InitTalentForLevel();
        pet->SavePetToDB(PET_SAVE_AS_CURRENT);
        bot->PetSpellInitialize();
        return pet;
    }

    std::string SetPoolHunterPet(Player* bot)
    {
        if (bot->getClass() != CLASS_HUNTER || bot->GetVehicle())
            return "";

        bool const beastMastery = AiFactory::GetPlayerSpecTab(bot) == HUNTER_TAB_BEAST_MASTERY;
        CreatureTemplate const* want = Npc(beastMastery ? kNpcTundraCrawler : kNpcGhostpawAlpha);
        if (!want)
            return "";

        Pet* pet = bot->GetPet();
        PetStable const* stable = bot->GetPetStable();
        uint32 held = 0;
        if (pet)
            held = pet->GetEntry();
        else if (stable && stable->CurrentPet)
            held = stable->CurrentPet->CreatureId;
        else if (PetStable::PetInfo const* unslotted = stable ? stable->GetUnslottedHunterPet() : nullptr)
            held = unslotted->CreatureId;

        std::string changed;
        CreatureTemplate const* heldNpc = held ? Npc(held) : nullptr;
        if (!heldNpc || heldNpc->family != want->family)
        {
            DropHunterPets(bot);
            pet = TamePet(bot, want->Entry);
            if (!pet)
                return "could not tame " + want->Name;
            PlayerbotFactory factory(bot, bot->GetLevel());
            factory.InitPet();
            if (!beastMastery)
                factory.InitPetTalents();
            changed = (heldNpc ? heldNpc->Name : std::string("no pet")) + " replaced by " + want->Name;
        }

        if (pet && beastMastery)
        {
            std::vector<PetTalentPick> const picks = PetTalentPicks(pet, kTundraCrawlerTalents);
            if (!HoldsTalents(pet, picks))
            {
                LearnTalents(bot, pet, picks);
                changed += changed.empty() ? "worm talents set" : ", worm talents set";
            }
        }

        if (pet && !changed.empty())
            pet->SavePetToDB(PET_SAVE_AS_CURRENT);
        return changed;
    }
}

Player* DcTestRunJob::AnchorInInstance() const
{
    auto const inInstance = [this](Player* p)
    {
        return p && p->IsInWorld() && p->GetMapId() == _mapId && p->GetInstanceId() == _destInstanceId;
    };
    if (Player* tank = FindTank(); inInstance(tank))
        return tank;
    for (Slot const& slot : _slots)
        if (Player* bot = ObjectAccessor::FindPlayer(slot.guid); inInstance(bot))
            return bot;
    return nullptr;
}

Creature* DcTestRunJob::FindOnMap(Player* anchor, uint32 entry)
{
    if (!anchor || !entry)
        return nullptr;
    Map* map = anchor->GetMap();
    if (!map)
        return nullptr;

    for (auto const& kv : map->GetCreatureBySpawnIdStore())
    {
        Creature* c = kv.second;
        if (c && c->GetEntry() == entry && c->IsInWorld() && c->IsAlive())
            return c;
    }
    return anchor->FindNearestCreature(entry, kSummonScanRange, /*alive*/ true);
}

Creature* DcTestRunJob::FindGossipNpc(Player* anchor) const
{
    for (uint32 entry : _start.npcEntries)
        if (Creature* npc = FindOnMap(anchor, entry))
            return npc;
    return nullptr;
}

std::string DcTestRunJob::GossipNpcList() const
{
    return JoinEntries(_start.npcEntries);
}

void DcTestRunJob::LogStartHeld(Player* anchor, DcTestRepull::Focus const& focus,
                                DcTestRepull::StartHold const& hold) const
{
    std::string why;
    auto const add = [&why](std::string const& part) { why += (why.empty() ? "" : "; ") + part; };
    if (hold.members)
        add("members not ready: " + MembersNotReady());
    if (hold.focus)
        add(Acore::StringFormat("focus {}: present {}, alive {}, in combat {}, returning {}, attackable {}{}",
                                _focusSpawns.empty() ? JoinEntries(_focus)
                                                     : DescribeFocusSpawns(anchor->GetMap()),
                                YesNo(focus.present), YesNo(focus.alive),
                                YesNo(focus.inCombat), YesNo(focus.returning), YesNo(focus.attackable),
                                focus.requireAttackable ? " (required)" : ""));
    if (hold.gossip)
        add(DescribeGossipNpc(anchor));
    if (hold.preStep)
        add("the once-per-run object use has not run: " + _lastPreStepWhy);
    if (hold.seated)
        add("members not in a vehicle: " + MembersNotSeated() + "; riding: " + MembersRiding());
    if (hold.transport)
        add(DescribeStartTransport(anchor));
    if (hold.aboard)
        add("members off the transport: " + MembersOffTransport(StartTransport(anchor)));
    if (hold.item)
        add(Acore::StringFormat("item {} not equipped, {}s of {}s aboard: {}", _start.equipItem,
                                _pullTracker.AboardForMs() / 1000, _start.equipItemWaitS, MembersUnequipped()));
    if (hold.retry)
        add(Acore::StringFormat("the last use of the start object set nothing going, the next one in {}s at the "
                                "earliest",
                                (_pullTracker.StartRetryInMs() + 999) / 1000));
    if (hold.blessings)
        add(Acore::StringFormat("blessings, {}s of {}s: {}", _pullTracker.BlessWaitMs() / 1000,
                                DcTestRepull::kBlessWaitMs / 1000, DcTestRepull::DescribeLacks(_blessingLacks)));
    LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}/{}: start held {}s past the settle: {}", _record.runId,
             _pullTracker.pulls + 1, _pullCap, _pullTracker.SettledForMs() / 1000, why);
}

std::string DcTestRunJob::StartHoldText() const
{
    if (!_repull || _stage.load() != Stage::Monitoring)
        return "";
    return DcTestRepull::DescribeHold(_startHold, _blessingLacks.size(), _pullTracker.BlessWaitMs());
}

std::vector<DcTestRepull::BlessingLack> DcTestRunJob::SampleBlessings() const
{
    std::vector<Player*> members;
    for (Slot const& slot : _slots)
        if (Player* bot = ObjectAccessor::FindPlayer(slot.guid))
            members.push_back(bot);
    return DcTestRepull::BlessingLacks(DcTestBlessings::Plans(members));
}

std::string DcTestRunJob::MembersNotReady() const
{
    std::string out;
    std::size_t named = 0;
    std::size_t unnamed = 0;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        std::string state;
        if (!bot)
            state = "offline or not in world";
        else if (!bot->IsAlive() || bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
            state = "dead";
        else if (bot->GetMapId() != _mapId || bot->GetInstanceId() != _destInstanceId)
            state = Acore::StringFormat("map {} instance {}", bot->GetMapId(), bot->GetInstanceId());
        else if (bot->IsBeingTeleported())
            state = "mid-teleport";
        else
            continue;

        if (named == kMaxNamedInHold)
        {
            ++unnamed;
            continue;
        }
        ++named;
        std::string const name =
            bot ? bot->GetName() : (slot.rosterName.empty() ? slot.guid.ToString() : slot.rosterName);
        out += (out.empty() ? "" : ", ") + name + " (" + state + ")";
    }
    if (unnamed)
        out += Acore::StringFormat(" and {} more", unnamed);
    return out.empty() ? std::string("none found") : out;
}

std::string DcTestRunJob::DescribeGossipNpc(Player* anchor) const
{
    std::string out = "gossip NPC " + GossipNpcList();
    if (Creature* npc = FindGossipNpc(anchor))
        return out + Acore::StringFormat(": {} {} {}, {:.1f}yd from {}, {}", npc->GetEntry(), npc->GetName(),
                                         npc->GetGUID().ToString(), anchor->GetDistance(npc), anchor->GetName(),
                                         npc->HasNpcFlag(UNIT_NPC_FLAG_GOSSIP) ? "gossip flag set" : "no gossip flag");

    // an earlier stage's NPC standing there instead tells where the instance got stuck
    std::list<Creature*> nearby;
    Acore::AnyUnitInObjectRangeCheck check(anchor, kGossipScanRange);
    Acore::CreatureListSearcher<Acore::AnyUnitInObjectRangeCheck> searcher(anchor, nearby, check);
    Cell::VisitObjects(anchor, searcher, kGossipScanRange);
    std::vector<std::pair<float, Creature*>> gossipers;
    for (Creature* c : nearby)
        if (c->HasNpcFlag(UNIT_NPC_FLAG_GOSSIP))
            gossipers.emplace_back(anchor->GetDistance(c), c);
    std::sort(gossipers.begin(), gossipers.end(),
              [](auto const& a, auto const& b) { return a.first < b.first; });

    out += Acore::StringFormat(": none alive on the map or within {:.0f}yd of {}; gossip NPCs within {:.0f}yd:",
                               kSummonScanRange, anchor->GetName(), kGossipScanRange);
    if (gossipers.empty())
        return out + " none";
    for (std::size_t i = 0; i < gossipers.size() && i < kMaxNamedInHold; ++i)
        out += Acore::StringFormat("{} {} {} {:.1f}yd", i ? "," : "", gossipers[i].second->GetEntry(),
                                   gossipers[i].second->GetName(), gossipers[i].first);
    return out;
}

DcTestRepull::Focus DcTestRunJob::SampleFocus(Player* anchor) const
{
    DcTestRepull::Focus f;
    f.requireAttackable = _start.attackableFocus;
    if (!anchor || !anchor->GetMap())
        return f;

    auto const consider = [&f](Creature* c)
    {
        if (!c || !c->IsInWorld())
            return;
        f.present = true;
        if (!c->IsAlive())
            return;
        f.alive = true;
        if (c->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE) || c->HasUnitFlag(UNIT_FLAG_IMMUNE_TO_PC) ||
            c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) || !c->IsVisible())
            f.attackable = false;
        if (c->IsInCombat())
            f.inCombat = true;
        // not a distance to the spawn: a patroller evades to where it was pulled
        // and walks its path from there
        MotionMaster* mm = c->GetMotionMaster();
        if (c->IsInEvadeMode() || (mm && mm->GetCurrentMovementGeneratorType() == HOME_MOTION_TYPE))
            f.returning = true;
    };
    if (!_focusSpawns.empty())
    {
        for (uint32 spawnId : _focusSpawns)
        {
            SpawnBodies const bodies = BodiesOfSpawn(anchor->GetMap(), spawnId);
            consider(bodies.living ? bodies.living : bodies.dead);
            f.packWhole = f.packWhole && bodies.living;
        }
        return f;
    }
    auto const isFocus = [this](uint32 entry)
    { return std::find(_focus.begin(), _focus.end(), entry) != _focus.end(); };

    for (auto const& kv : anchor->GetMap()->GetCreatureBySpawnIdStore())
        if (kv.second && isFocus(kv.second->GetEntry()))
            consider(kv.second);
    if (!f.present)
        for (uint32 entry : _focus)
        {
            consider(anchor->FindNearestCreature(entry, kSummonScanRange, /*alive*/ true));
            consider(anchor->FindNearestCreature(entry, kSummonScanRange, /*alive*/ false));
        }
    return f;
}

DcTestRepull::Sample DcTestRunJob::SampleRepull(Player* anchor, uint32 mask) const
{
    DcTestRepull::Sample s;
    if (InstanceScript* inst = DcTargeting::GetInstanceScript(anchor))
        s.encounterInProgress = inst->IsEncounterInProgress();
    s.focus = SampleFocus(anchor);
    // a re-pulled row's predicate is always a kill predicate (SuccessIsKill)
    s.killSeen = _pullTracker.phase == DcTestRepull::Phase::Pulling &&
                 DcTestRepull::KillCredited(_success.IsSet(), _grace.held,
                                            mask & ~_pullStartMask & (_wingMask ? _wingMask : ~0u));

    s.anyAlive = false;
    s.allReady = !_slots.empty();
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld())
        {
            s.allReady = false;
            continue;
        }
        bool const dead = !bot->IsAlive() || bot->HasPlayerFlag(PLAYER_FLAGS_GHOST);
        bool const here = bot->GetMapId() == _mapId && bot->GetInstanceId() == _destInstanceId;
        if (dead)
            s.anyDead = true;
        else if (here)
            s.anyAlive = true;
        if (dead || !here || bot->IsBeingTeleported())
            s.allReady = false;
    }

    if (_start.IsGossip())
    {
        Creature* npc = FindGossipNpc(anchor);
        s.gossipReady = npc && npc->HasNpcFlag(UNIT_NPC_FLAG_GOSSIP);
    }
    s.refreshPending = !_refreshQueue.empty();
    s.preStepPending = !_useObjects.empty() && !_objectsUsed;
    s.seatedReady = !_start.seated || AllSeated();
    if (_start.BoardsTransport())
    {
        Transport const* const transport = StartTransport(anchor);
        s.transportReady = transport && transport->GetGUID() != _foughtTransport &&
                           transport->GetGoState() == GO_STATE_READY;
        s.allAboard = AllAboard(transport);
    }
    s.itemEquipped = !_start.equipItem || AllEquipped();
    return s;
}

bool DcTestRunJob::AllSeated() const
{
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld() || !bot->GetVehicle())
            return false;
    }
    return !_slots.empty();
}

std::string DcTestRunJob::MembersNotSeated() const
{
    std::string out;
    std::size_t named = 0;
    std::size_t unnamed = 0;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (bot && bot->IsInWorld() && bot->GetVehicle())
            continue;
        if (named == kMaxNamedInHold)
        {
            ++unnamed;
            continue;
        }
        ++named;
        out += (out.empty() ? "" : ", ") +
               (bot ? bot->GetName() : (slot.rosterName.empty() ? slot.guid.ToString() : slot.rosterName));
    }
    if (unnamed)
        out += Acore::StringFormat(" and {} more", unnamed);
    return out.empty() ? std::string("none found") : out;
}

std::string DcTestRunJob::MembersRiding() const
{
    std::vector<uint32> seats;
    for (Slot const& slot : _slots)
        if (Player* bot = ObjectAccessor::FindPlayer(slot.guid); bot && bot->IsInWorld())
            if (Unit* base = bot->GetVehicleBase())
                seats.push_back(base->GetEntry());
    return DcTestRepull::CountEntries(seats);
}

uint32 DcTestRunJob::SendToBoardPoint()
{
    DcTestDungeonRegistry::StartPoint const& p = _start.boardAt;
    uint32 sent = 0;
    std::string sight;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->GetVehicle() || bot->IsBeingTeleported() ||
            bot->GetMapId() != _mapId || bot->GetInstanceId() != _destInstanceId)
            continue;
        if (sight.empty())
            sight = Acore::StringFormat("{} at ({:.1f}, {:.1f}) saw {}", bot->GetName(), bot->GetPositionX(),
                                        bot->GetPositionY(), DcTestRepull::DescribeVehiclesSeen(VehiclesSeenBy(bot)));
        bot->TeleportTo(_mapId, p.x, p.y, p.z, p.o);
        ++sent;
    }
    if (sent)
        LOG_INFO("playerbots.dungeonclear",
                 "TESTRUN {} pull {}/{}: {} member(s) on foot sent to board at ({:.1f}, {:.1f}, {:.1f}); "
                 "before the move {}",
                 _record.runId, _pullTracker.pulls + 1, _pullCap, sent, p.x, p.y, p.z, sight);
    return sent;
}

void DcTestRunJob::LogOnFootSight()
{
    std::vector<Player*> onFoot;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (bot && bot->IsInWorld() && bot->IsAlive() && !bot->GetVehicle() && bot->GetMapId() == _mapId &&
            bot->GetInstanceId() == _destInstanceId)
            onFoot.push_back(bot);
    }
    uint32 const pull = _pullTracker.pulls + 1;
    if (pull == _sightPull && onFoot.size() == _sightOnFoot)
        return;
    _sightPull = pull;
    _sightOnFoot = onFoot.size();

    for (Player* bot : onFoot)
        LOG_INFO("playerbots.dungeonclear",
                 "TESTRUN {} pull {}/{}: {} on foot at ({:.1f}, {:.1f}, {:.1f}), {}{}, sees within {:.0f}yd: {}",
                 _record.runId, pull, _pullCap, bot->GetName(), bot->GetPositionX(), bot->GetPositionY(),
                 bot->GetPositionZ(), PlayerbotAI::IsMelee(bot) ? "melee" : "ranged",
                 bot->IsInCombat() ? ", in combat" : "", kBoardSightRange,
                 DcTestRepull::DescribeVehiclesSeen(VehiclesSeenBy(bot)));
}

Transport* DcTestRunJob::StartTransport(Player* anchor) const
{
    if (!_start.BoardsTransport() || !anchor || !anchor->GetMap())
        return nullptr;
    InstanceScript* const instance = DcTargeting::GetInstanceScript(anchor);
    if (!instance)
        return nullptr;
    return anchor->GetMap()->GetTransport(instance->GetGuidData(*_start.transportData));
}

bool DcTestRunJob::OnTransport(Player* bot, Transport const* transport)
{
    if (!bot || !transport)
        return false;
    if (bot->GetTransport() == transport)
        return true;
    Unit const* const vehicle = bot->GetVehicleBase();
    return vehicle && vehicle->GetTransport() == transport;
}

bool DcTestRunJob::AllAboard(Transport const* transport) const
{
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld() || !OnTransport(bot, transport))
            return false;
    }
    return transport && !_slots.empty();
}

std::string DcTestRunJob::MembersOffTransport(Transport const* transport) const
{
    std::string out;
    std::size_t named = 0;
    std::size_t unnamed = 0;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (bot && bot->IsInWorld() && OnTransport(bot, transport))
            continue;
        if (named == kMaxNamedInHold)
        {
            ++unnamed;
            continue;
        }
        ++named;
        std::string where = "not in world";
        if (bot && bot->IsInWorld())
            where = Acore::StringFormat("({:.1f}, {:.1f}, {:.1f}) on {}", bot->GetPositionX(), bot->GetPositionY(),
                                        bot->GetPositionZ(),
                                        bot->GetTransport() ? bot->GetTransport()->GetGUID().ToString()
                                                            : std::string("no transport"));
        out += (out.empty() ? "" : ", ") +
               (bot ? bot->GetName() : (slot.rosterName.empty() ? slot.guid.ToString() : slot.rosterName)) + " " +
               where;
    }
    if (unnamed)
        out += Acore::StringFormat(" and {} more", unnamed);
    return out.empty() ? std::string("none found") : out;
}

std::string DcTestRunJob::DescribeStartTransport(Player* anchor) const
{
    std::string out = Acore::StringFormat("transport under instance data {}", *_start.transportData);
    Transport const* const transport = StartTransport(anchor);
    if (!transport)
        return out + ": none on the map";
    out += Acore::StringFormat(": {} {} {} at ({:.1f}, {:.1f}, {:.1f}), {}", transport->GetEntry(),
                               transport->GetName(), transport->GetGUID().ToString(), transport->GetPositionX(),
                               transport->GetPositionY(), transport->GetPositionZ(),
                               transport->GetGoState() == GO_STATE_READY ? "standing still" : "moving");
    if (transport->GetGUID() == _foughtTransport)
        out += ", the one the last pull fought on";
    return out;
}

uint32 DcTestRunJob::SendAboard(Transport* transport)
{
    DcTestDungeonRegistry::StartPoint const& offset = _start.transportBoardOffset;
    float x = offset.x;
    float y = offset.y;
    float z = offset.z;
    float o = offset.o;
    transport->CalculatePassengerPosition(x, y, z, &o);
    uint32 sent = 0;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->IsBeingTeleported() || bot->GetMapId() != _mapId ||
            bot->GetInstanceId() != _destInstanceId || OnTransport(bot, transport))
            continue;
        bot->TeleportTo(_mapId, x, y, z, o, TELE_TO_WITH_PET);
        ++sent;
    }
    if (sent)
        LOG_INFO("playerbots.dungeonclear",
                 "TESTRUN {} pull {}/{}: {} member(s) sent aboard {} {} at ({:.1f}, {:.1f}, {:.1f}), "
                 "({:.1f}, {:.1f}, {:.1f}) in its frame",
                 _record.runId, _pullTracker.pulls + 1, _pullCap, sent, transport->GetEntry(), transport->GetName(), x,
                 y, z, offset.x, offset.y, offset.z);
    return sent;
}

bool DcTestRunJob::HasEquipped(Player* bot) const
{
    Item const* const item = bot ? bot->GetItemByEntry(_start.equipItem) : nullptr;
    return item && item->IsEquipped();
}

bool DcTestRunJob::AllEquipped() const
{
    for (Slot const& slot : _slots)
        if (!HasEquipped(ObjectAccessor::FindPlayer(slot.guid)))
            return false;
    return !_slots.empty();
}

std::string DcTestRunJob::MembersUnequipped() const
{
    std::string out;
    std::size_t named = 0;
    std::size_t unnamed = 0;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (HasEquipped(bot))
            continue;
        if (named == kMaxNamedInHold)
        {
            ++unnamed;
            continue;
        }
        ++named;
        out += (out.empty() ? "" : ", ") +
               (bot ? bot->GetName() : (slot.rosterName.empty() ? slot.guid.ToString() : slot.rosterName));
    }
    if (unnamed)
        out += Acore::StringFormat(" and {} more", unnamed);
    return out.empty() ? std::string("none") : out;
}

void DcTestRunJob::HoldDc(Player* tank, std::string const& why)
{
    PlayerbotAI* ai = tank ? GET_PLAYERBOT_AI(tank) : nullptr;
    if (!ai)
        return;
    AiObjectContext* ctx = ai->GetAiObjectContext();
    DcRunState& run = DcRun::Of(ctx);
    if (!run.enabled)
        return;
    run.paused = true;
    run.pauseReason = why;
    run.pausedDoor.Clear();
    ctx->GetValue<DcPullContext&>(DcKey::PullContext)->Get().Reset();
    ctx->GetValue<std::string&>(DcKey::StallReason)->Get().clear();
}

Creature* DcTestRunJob::EngageFocus(Player* tank, std::string* why)
{
    if (!tank || !tank->IsAlive())
    {
        *why = "no living tank";
        return nullptr;
    }
    if (!_focusSpawns.empty())
    {
        Creature* first = nullptr;
        for (uint32 spawnId : _focusSpawns)
            if (Creature* target = BodiesOfSpawn(tank->GetMap(), spawnId).living)
            {
                target->EngageWithTarget(tank);
                first = first ? first : target;
            }
        if (!first)
            *why = "no living creature of the pack on the map";
        return first;
    }
    // the encounter may start from a creature other than the focus (Thorim's arena pack)
    std::vector<uint32> const& entries = _start.engageEntries.empty() ? _focus : _start.engageEntries;
    for (uint32 entry : entries)
        if (Creature* target = FindOnMap(tank, entry))
        {
            target->EngageWithTarget(tank);
            return target;
        }
    *why = "no living " + std::string(_start.engageEntries.empty() ? "focus" : "engage") +
           " creature on the map";
    return nullptr;
}

bool DcTestRunJob::RunTeleportStart(Player* tank, std::string* why)
{
    // all or nobody: a member left behind would stand outside the encounter's range
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld() || bot->IsBeingTeleported())
        {
            *why = "a member is not ready to be moved";
            return false;
        }
    }
    DcTestDungeonRegistry::StartPoint const& tp = _start.tankPoint;
    if (tp.IsSet() && !tank)
    {
        *why = "no tank to send to the start's tank point";
        return false;
    }
    DcTestDungeonRegistry::StartPoint const& p = _start.point;
    for (Slot const& slot : _slots)
        if (Player* bot = ObjectAccessor::FindPlayer(slot.guid))
        {
            if (tp.IsSet() && bot == tank)
                bot->TeleportTo(_mapId, tp.x, tp.y, tp.z, tp.o);
            else
                bot->TeleportTo(_mapId, p.x, p.y, p.z, p.o);
        }
    LOG_INFO("playerbots.dungeonclear", "TESTRUN {} start: {} member(s) sent to ({:.1f}, {:.1f}, {:.1f})",
             _record.runId, _slots.size(), p.x, p.y, p.z);
    if (tp.IsSet())
        LOG_INFO("playerbots.dungeonclear", "TESTRUN {} start: tank {} sent to ({:.1f}, {:.1f}, {:.1f})",
                 _record.runId, tank->GetName(), tp.x, tp.y, tp.z);
    return true;
}

bool DcTestRunJob::StageVehicles(std::string* why)
{
    DcTestDungeonRegistry::StagingLine const& line = _start.staging;
    if (!line.IsSet())
        return true;

    struct Rider
    {
        ObjectGuid guid;
        Creature* vehicle;
        float offset;
    };
    std::vector<Creature*> vehicles;
    std::vector<Rider> riders;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld() || bot->IsBeingTeleported())
        {
            *why = "a member is not ready to be moved";
            return false;
        }
        Unit* root = bot->GetVehicleBase();
        while (root && root->GetVehicleBase())
            root = root->GetVehicleBase();
        Creature* vehicle = root ? root->ToCreature() : nullptr;
        if (!vehicle)
        {
            *why = bot->GetName() + " sits in no creature's vehicle";
            return false;
        }
        if (std::find(vehicles.begin(), vehicles.end(), vehicle) == vehicles.end())
            vehicles.push_back(vehicle);
        riders.push_back({bot->GetGUID(), vehicle, bot->GetExactDist2d(vehicle)});
    }

    DcTestRepull::Spot const from{line.from.x, line.from.y, line.from.z, line.from.o};
    DcTestRepull::Spot const to{line.to.x, line.to.y, line.to.z, line.to.o};
    std::vector<DcTestRepull::Spot> at;
    for (Creature* vehicle : vehicles)
        at.push_back({vehicle->GetPositionX(), vehicle->GetPositionY(), vehicle->GetPositionZ(),
                      vehicle->GetOrientation()});
    std::vector<DcTestRepull::Spot> const slots = DcTestRepull::LineSlots(from, to, vehicles.size());
    std::vector<std::size_t> const rank = DcTestRepull::LineRanks(from, to, at);
    // move the vehicle, never the rider: a player's teleport takes him out of his seat
    for (std::size_t i = 0; i < vehicles.size(); ++i)
    {
        DcTestRepull::Spot const& s = slots[rank[i]];
        vehicles[i]->NearTeleportTo(s.x, s.y, s.z, s.o);
    }

    float worst = 0.f;
    for (Rider const& r : riders)
    {
        Player* bot = ObjectAccessor::FindPlayer(r.guid);
        float const drift = bot ? bot->GetExactDist2d(r.vehicle) - r.offset : 0.f;
        if (!bot || drift > kCarryToleranceYd)
        {
            std::string const who = bot ? bot->GetName() : r.guid.ToString();
            *why = Acore::StringFormat("{} was not carried with vehicle {} {}: {:.1f}yd off it", who,
                                       r.vehicle->GetEntry(), r.vehicle->GetName(), drift + r.offset);
            return false;
        }
        worst = std::max(worst, drift);
    }
    LOG_INFO("playerbots.dungeonclear",
             "TESTRUN {} start: {} vehicle(s) carrying {} member(s) moved onto the staging line ({:.1f}, {:.1f}) to "
             "({:.1f}, {:.1f}), riders within {:.1f}yd of their seats",
             _record.runId, vehicles.size(), riders.size(), from.x, from.y, to.x, to.y, worst);
    return true;
}

GameObject* DcTestRunJob::FindUsableObject(Player* user, std::vector<uint32> const& entries, std::string* why)
{
    Map* map = user ? user->GetMap() : nullptr;
    if (!map || !user->IsAlive())
    {
        *why = "no living member to use it";
        return nullptr;
    }

    GameObject* object = nullptr;
    for (auto const& kv : map->GetGameObjectBySpawnIdStore())
    {
        GameObject* go = kv.second;
        if (go && go->IsInWorld() && std::find(entries.begin(), entries.end(), go->GetEntry()) != entries.end())
        {
            object = go;
            break;
        }
    }
    if (!object)
    {
        *why = "none of objects " + JoinEntries(entries) + " is on the map";
        return nullptr;
    }

    // Use() returns silently on these, which would mark the use as done with nothing started
    if (object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE) || object->HasGameObjectFlag(GO_FLAG_IN_USE))
    {
        *why = "object " + std::to_string(object->GetEntry()) + " is not usable right now";
        return nullptr;
    }
    return object;
}

bool DcTestRunJob::UseObject(Player* user, GameObject* object, std::string* why, std::optional<uint32>* lent)
{
    // the key the lock asks for is lent for the use and taken back, so nobody keeps it
    std::optional<uint32> loan;
    if (LockEntry const* lock = sLockStore.LookupEntry(object->GetGOInfo()->GetLockId()))
    {
        DcDoorPolicy::LockSlot slots[DcDoorPolicy::LOCK_SLOT_COUNT];
        for (uint8 i = 0; i < MAX_LOCK_CASE; ++i)
        {
            slots[i].keyType = lock->Type[i];
            slots[i].index = lock->Index[i];
            slots[i].requiredSkill = lock->Skill[i];
        }
        loan = DcTestObjectUse::KeyToGrant(slots, DcDoorPolicy::LOCK_SLOT_COUNT,
                                           [user](uint32 item) { return user->HasItemCount(item, 1); });
    }
    if (loan && !user->AddItem(*loan, 1))
    {
        *why = user->GetName() + " has no bag space for item " + std::to_string(*loan);
        return false;
    }

    // Use() runs the object's script without the distance check the opcode makes
    object->Use(user);
    if (loan)
        user->DestroyItemCount(*loan, 1, true);
    *lent = loan;
    return true;
}

bool DcTestRunJob::UseObjects(Player* user, std::vector<uint32> const& entries, std::string* why)
{
    GameObject* const object = FindUsableObject(user, entries, why);
    std::optional<uint32> loan;
    if (!object || !UseObject(user, object, why, &loan))
        return false;
    LOG_INFO("playerbots.dungeonclear", "TESTRUN {} used object {} ({}) as {}{}", _record.runId,
             object->GetEntry(), object->GetName(), user->GetName(),
             loan ? Acore::StringFormat(", lent item {}", *loan) : std::string());
    return true;
}

std::string DcTestRunJob::DescribeStartBoss(InstanceScript* instance) const
{
    if (!instance || !DcTestDungeonRegistry::ReadsBossState(_success))
        return "no boss state read";

    uint32 const id = _success.dataId;
    std::string const state =
        Acore::StringFormat("boss {} {}", id, InstanceScript::GetBossStateName(instance->GetBossState(id)));
    Creature* const boss = instance->GetCreature(id);
    if (!boss)
        return state + " with no creature registered under it";
    Unit* const victim = boss->GetVictim();
    Unit* const vehicle = boss->GetVehicleBase();
    return state + Acore::StringFormat(
                       " ({} {}: alive {}, evading {}, in combat {}, engaged {}, attacking {}, riding {})",
                       boss->GetEntry(), boss->GetName(), YesNo(boss->IsAlive()), YesNo(boss->IsInEvadeMode()),
                       YesNo(boss->IsInCombat()), YesNo(boss->IsEngaged()),
                       victim ? victim->GetName() : std::string("nobody"),
                       vehicle ? std::to_string(vehicle->GetEntry()) : std::string("nothing"));
}

bool DcTestRunJob::RunObjectStart(Player* tank, Player* anchor, uint32 mask, std::string* why)
{
    GameObject* const object = FindUsableObject(tank, _start.objectEntries, why);
    if (!object)
        return false;

    InstanceScript* const instance = DcTargeting::GetInstanceScript(anchor);
    std::string const bossBefore = DescribeStartBoss(instance);
    std::string const objectBefore = DescribeObjectState(object);
    float const distance = tank->GetDistance(object);
    std::optional<uint32> loan;
    if (!UseObject(tank, object, why, &loan))
        return false;

    bool const fighting = DcTestRepull::BossFighting(SampleRepull(anchor, mask));
    LOG_INFO("playerbots.dungeonclear",
             "TESTRUN {} pull {}/{}: {} used object {} ({}) from {:.1f}yd{}: {} -> {}; object {} -> {}; {} in "
             "combat {}; fighting after the use {}",
             _record.runId, _pullTracker.pulls + 1, _pullCap, tank->GetName(), object->GetEntry(), object->GetName(),
             distance, loan ? Acore::StringFormat(", lent item {}", *loan) : std::string(), bossBefore,
             DescribeStartBoss(instance), objectBefore, DescribeObjectState(object), tank->GetName(),
             YesNo(tank->IsInCombat()), YesNo(fighting));
    if (fighting)
        return true;

    _pullTracker.StartRefused();
    *why = Acore::StringFormat("using object {} set nothing going; the next use comes once it is usable again, in {}s "
                               "at the earliest",
                               object->GetEntry(), DcTestRepull::kStartRetryMs / 1000);
    return false;
}

uint32 DcTestRunJob::NudgeMembersSight() const
{
    uint32 nudged = 0;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld() || !bot->IsAlive() || bot->GetMapId() != _mapId ||
            bot->GetInstanceId() != _destInstanceId)
            continue;
        bot->AddToNotify(NOTIFY_AI_RELOCATION);
        ++nudged;
    }
    return nudged;
}

void DcTestRunJob::GiveEnterAid(DcTestRepull::EnterAid aid, Player* anchor)
{
    if (aid == DcTestRepull::EnterAid::Replay)
    {
        InstanceScript* const instance = DcTargeting::GetInstanceScript(anchor);
        if (!instance)
            return;
        instance->OnPlayerEnter(anchor);
        NudgeMembersSight();
        LOG_INFO("playerbots.dungeonclear",
                 "TESTRUN {} pull {}/{}: no focus up, replayed the instance's player-enter hook for {}, focus {} "
                 "present {}",
                 _record.runId, _pullTracker.pulls + 1, _pullCap, anchor->GetName(), JoinEntries(_focus),
                 YesNo(SampleFocus(anchor).present));
        return;
    }
    uint32 const nudged = NudgeMembersSight();
    LOG_INFO("playerbots.dungeonclear",
             "TESTRUN {} pull {}/{}: focus {} up but not attackable, {} member(s) made to look again", _record.runId,
             _pullTracker.pulls + 1, _pullCap, JoinEntries(_focus), nudged);
}

bool DcTestRunJob::AllFocusSpawnsDead() const
{
    Player* const anchor = AnchorInInstance();
    Map* const map = anchor ? anchor->GetMap() : nullptr;
    if (!map || _focusSpawns.empty())
        return false;
    // a decayed corpse leaves the map, only its respawn time still tells it from a spawn that never loaded
    return std::all_of(_focusSpawns.begin(), _focusSpawns.end(),
                       [map](uint32 spawnId)
                       { return !BodiesOfSpawn(map, spawnId).living && map->GetCreatureRespawnTime(spawnId) != 0; });
}

uint32 DcTestRunJob::RespawnFocusSpawns(Map* map) const
{
    uint32 sent = 0;
    for (uint32 spawnId : _focusSpawns)
    {
        SpawnBodies const bodies = BodiesOfSpawn(map, spawnId);
        if (bodies.living || !map->GetCreatureRespawnTime(spawnId))
            continue;
        if (bodies.dead)
            bodies.dead->Respawn(true);
        else
            map->ForceCreatureRespawn(spawnId);
        ++sent;
    }
    return sent;
}

std::string DcTestRunJob::DescribeFocusSpawns(Map* map) const
{
    std::string out = "pack of spawns";
    for (uint32 spawnId : _focusSpawns)
    {
        char const* const state = BodiesOfSpawn(map, spawnId).living       ? "alive"
                                  : map->GetCreatureRespawnTime(spawnId) ? "dead"
                                                                         : "not on the map";
        out += Acore::StringFormat(" {} ({})", spawnId, state);
    }
    return out;
}

std::vector<Creature*> DcTestRunJob::FocusCreaturesOnMap(Map* map) const
{
    EntryCollector collector{_focus};
    TypeContainerVisitor<EntryCollector, MapStoredObjectTypesContainer> visitor(collector);
    visitor.Visit(map->GetObjectsStore());
    std::vector<Creature*> living;
    for (Creature* c : collector.out)
        if (c->IsInWorld() && c->IsAlive())
            living.push_back(c);
    return living;
}

Creature* DcTestRunJob::FocusStandingReady(Map* map) const
{
    for (Creature* c : FocusCreaturesOnMap(map))
        if (!c->IsInCombat() && !c->IsInEvadeMode() && !c->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE) &&
            !c->HasUnitFlag(UNIT_FLAG_IMMUNE_TO_PC) && !c->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE))
            return c;
    return nullptr;
}

uint32 DcTestRunJob::RunPreKill(Map* map)
{
    uint32 killed = 0;
    for (uint32 entry : _preKill)
    {
        std::vector<ObjectGuid> doomed;
        for (auto const& kv : map->GetCreatureBySpawnIdStore())
            if (Creature* c = kv.second; c && c->IsInWorld() && c->IsAlive() && c->GetEntry() == entry)
                doomed.push_back(c->GetGUID());
        for (ObjectGuid const& guid : doomed)
            if (Creature* c = map->GetCreature(guid); c && c->IsAlive())
            {
                c->KillSelf();
                ++killed;
            }
    }
    LOG_INFO("playerbots.dungeonclear",
             "TESTRUN {} preKill: {} creature(s) of {} killed through their death hooks, focus {} awaited alive, "
             "attackable and out of combat",
             _record.runId, killed, JoinEntries(_preKill), JoinEntries(_focus));
    return killed;
}

void DcTestRunJob::ReviveAtDropPoint(Player* tank)
{
    uint32 raised = 0;
    for (Slot const& slot : _slots)
    {
        Player* bot = ObjectAccessor::FindPlayer(slot.guid);
        if (!bot || !bot->IsInWorld())
            continue;

        // clear the target too, a bot moved with a stale one walks straight back to the boss
        bot->GetThreatMgr().ClearAllThreat();
        bot->CombatStop(true);
        bot->AttackStop();
        bot->SetTarget();
        if (PlayerbotAI* ai = GET_PLAYERBOT_AI(bot))
            ai->GetAiObjectContext()->GetValue<Unit*>(DcKey::Stock::CurrentTarget)->Set(nullptr);

        if (!bot->IsAlive() || bot->HasPlayerFlag(PLAYER_FLAGS_GHOST))
        {
            // Spirit of Redemption has to come off before the resurrect
            bot->RemoveAurasDueToSpell(kSpellSpiritOfRedemption);
            bot->ResurrectPlayer(1.0f, /*applySickness*/ false);
            bot->SpawnCorpseBones();
            ++raised;
        }
        if (!bot->IsBeingTeleported())
            bot->TeleportTo(_mapId, _x, _y, _z, _o);
    }

    // every DC cursor still points into the lost fight
    if (PlayerbotAI* tankAI = tank ? GET_PLAYERBOT_AI(tank) : nullptr)
    {
        AiObjectContext* ctx = tankAI->GetAiObjectContext();
        ctx->GetValue<DcPullContext&>(DcKey::PullContext)->Get().Reset();
        ctx->GetValue<DcApproachState&>(DcKey::ApproachState)->Get().Reset();
        ctx->GetValue<ChunkedPathfinder::Result&>(DcKey::LongPath)->Reset();
        ctx->GetValue<uint32>(DcKey::StickyBoss)->Set(0u);
        ctx->GetValue<std::string&>(DcKey::StallReason)->Get().clear();

        DcRunState& run = DcRun::Of(tankAI);
        run.rezPendingSinceMs = 0;
        run.rezAnnounceMs = 0;
        run.noRezzerSinceMs = 0;
        run.noRezzerQuietSinceMs = 0;
        run.rezBlockedSinceMs = 0;
        run.progress.stampMs = 0;
    }

    LOG_INFO("playerbots.dungeonclear", "TESTRUN {} reset: {} member(s) resurrected, raid sent to the drop point",
             _record.runId, raised);
}

void DcTestRunJob::QueueRefresh()
{
    _refreshQueue.clear();
    for (Slot const& slot : _slots)
        _refreshQueue.push_back(slot.guid);
    _refreshTally = DcTestRepull::RefreshTally{};
    _refreshTally.queued = static_cast<uint32>(_refreshQueue.size());
    _refreshStartMs = SteadyMs();
}

void DcTestRunJob::TickRefresh()
{
    if (_refreshQueue.empty() || !g_refreshPacer.Ready(SteadyMs()))
        return;

    // nobody waits on a member who is gone
    Player* bot = nullptr;
    while (!_refreshQueue.empty())
    {
        bot = ObjectAccessor::FindPlayer(_refreshQueue.front());
        if (bot && bot->IsInWorld())
            break;
        _refreshQueue.pop_front();
        ++_refreshTally.skipped;
    }
    if (_refreshQueue.empty())
    {
        LogRefreshDone();
        return;
    }

    // a dead one holds the queue till the tracker's revive requeues the raid,
    // skipping him lets a healer's rez send him into the pull unrefreshed
    if (!bot->IsAlive())
        return;

    // never in the same tick as a provisioning roll
    if (!DcProvisionBudget::Take())
        return;

    _refreshQueue.pop_front();
    uint64 const startMs = SteadyMs();
    RefreshMember(bot, FindGm());
    uint64 const endMs = SteadyMs();
    uint32 const costMs = static_cast<uint32>(endMs - startMs);
    g_refreshPacer.Spent(endMs, costMs, DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.RefreshShare"));
    _refreshTally.Add(bot->GetName(), costMs);
    if (_refreshQueue.empty())
        LogRefreshDone();
}

void DcTestRunJob::ClearCarriedAuras(Player* bot)
{
    bot->RemoveAurasByType(SPELL_AURA_PERIODIC_TRIGGER_SPELL, bot->GetGUID());
    bot->RemoveAppliedAuras([](AuraApplication const* aurApp)
    {
        Aura const* aura = aurApp->GetBase();
        return !aurApp->IsPositive() && !aura->IsPassive() && !aura->IsDeathPersistent();
    });
}

void DcTestRunJob::ClearCarriedCooldowns(Player* bot)
{
    bot->RemoveAurasDueToSpell(kSpellSated);
    bot->RemoveAurasDueToSpell(kSpellExhaustion);
    bot->RemoveAurasDueToSpell(kSpellMisdirection);
    bot->RemoveAurasDueToSpell(kSpellTricksOfTheTrade);
    bot->RemoveArenaSpellCooldowns(/*removeActivePetCooldowns*/ true);
    bot->GetSpellHistory()->ResetAllCooldowns();
}

void DcTestRunJob::RefreshMember(Player* bot, Player* gm)
{
    // maintenance first: its talent re-init changes max health and mana, and
    // it may bring a pet back
    if (PlayerbotAI* ai = GET_PLAYERBOT_AI(bot))
        ai->DoSpecificAction("maintenance", Event("dc test", "", gm), true);

    if (!_pool.empty())
    {
        std::string const petChange = SetPoolHunterPet(bot);
        if (!petChange.empty())
            LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pool hunter {}: {}", _record.runId, bot->GetName(),
                     petChange);
    }

    ClearCarriedAuras(bot);
    ClearCarriedCooldowns(bot);

    Pet* pet = bot->GetPet();
    if (!pet)
    {
        bot->ResummonPetTemporaryUnSummonedIfAny();
        pet = bot->GetPet();
    }
    if (!pet)
    {
        // dying leaves the pet unslotted in the stable, this is Call Pet's
        // load at full health (lands async). Hunters only: other classes' saved
        // pets (a Master of Ghouls ghoul, a demon) come back through their own
        // spells, and a load that fails here builds a pet of entry 0, which
        // crashes the core naming it. Never while seated: boarding put the pet
        // away until the hunter leaves the vehicle, and one loaded now stands on
        // foot beside it.
        PetStable const* stable = bot->GetPetStable();
        if (bot->getClass() == CLASS_HUNTER && !bot->GetVehicle() && stable &&
            (stable->CurrentPet || !stable->UnslottedPets.empty()))
            bot->SummonPet(0, bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(),
                           bot->GetOrientation(), SUMMON_PET, 0ms, 100);
    }
    else
    {
        if (!pet->IsAlive())
            RevivePet(bot, pet);
        pet->SetFullHealth();
        if (pet->GetMaxPower(POWER_MANA) > 0)
            pet->SetPower(POWER_MANA, pet->GetMaxPower(POWER_MANA));
    }

    bot->SetFullHealth();
    if (bot->GetMaxPower(POWER_MANA) > 0)
        bot->SetPower(POWER_MANA, bot->GetMaxPower(POWER_MANA));
}

void DcTestRunJob::DropRefresh(char const* why)
{
    if (_refreshQueue.empty())
        return;
    LOG_INFO("playerbots.dungeonclear",
             "TESTRUN {} refresh dropped after {}/{} member(s), {} ms on the world thread: {}", _record.runId,
             _refreshTally.refreshed, _refreshTally.queued, _refreshTally.totalMs, why);
    _refreshQueue.clear();
}

void DcTestRunJob::LogRefreshDone() const
{
    DcTestRepull::RefreshTally const& t = _refreshTally;
    LOG_INFO("playerbots.dungeonclear",
             "TESTRUN {} pull {}/{}: raid refreshed (maintenance, cooldowns, health and mana, pets): "
             "{}/{} member(s) over {:.1f}s, {} skipped; {} ms on the world thread, slowest {} at {} ms; "
             "{}s to settle; refresh share {}%",
             _record.runId, _pullTracker.pulls + 1, _pullCap, t.refreshed, t.queued,
             static_cast<double>(SteadyMs() - _refreshStartMs) / 1000.0, t.skipped, t.totalMs,
             t.slowest.empty() ? std::string("-") : t.slowest, t.slowestMs, DcTestRepull::kSettleMs / 1000,
             DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.RefreshShare"));
}

bool DcTestRunJob::RunGossipStart(Player* leader, std::string* why)
{
    Creature* npc = FindGossipNpc(leader);
    if (!npc)
    {
        *why = "NPC " + GossipNpcList() + " is not up";
        return false;
    }
    if (!npc->HasNpcFlag(UNIT_NPC_FLAG_GOSSIP))
    {
        *why = npc->GetName() + " offers no gossip";
        return false;
    }
    if (!leader->GetNPCIfCanInteractWith(npc->GetGUID(), UNIT_NPC_FLAG_GOSSIP))
    {
        if (!leader->IsBeingTeleported())
        {
            float x, y, z;
            float o = Position::NormalizeOrientation(npc->GetOrientation() + DC_PI);
            // GetClosePoint takes the map's height, which has no ship decks, so it'd drop the leader below the ship
            if (Transport const* const deck = npc->GetTransport())
            {
                float const facing = npc->GetTransOffsetO();
                x = npc->GetTransOffsetX() + 2.0f * std::cos(facing);
                y = npc->GetTransOffsetY() + 2.0f * std::sin(facing);
                z = npc->GetTransOffsetZ();
                o = Position::NormalizeOrientation(facing + DC_PI);
                deck->CalculatePassengerPosition(x, y, z, &o);
            }
            else
                npc->GetClosePoint(x, y, z, leader->GetCombatReach(), 2.0f, 0.0f, leader);
            leader->NearTeleportTo(x, y, z, o);
        }
        *why = "bringing " + leader->GetName() + " into reach of " + npc->GetName();
        return false;
    }

    // the gossip conditions read the clicker's achievements live, so this lands before the hello
    std::string unheld;
    for (uint32 id : _start.clickerAchievements)
    {
        if (leader->HasAchieved(id))
            continue;
        if (AchievementEntry const* entry = sAchievementStore.LookupEntry(id))
            leader->CompletedAchievement(entry);
        if (leader->HasAchieved(id))
            LOG_INFO("playerbots.dungeonclear", "TESTRUN {} granted {} achievement {} for {}'s gossip",
                     _record.runId, leader->GetName(), id, npc->GetName());
        else
            unheld += " " + std::to_string(id);
    }

    // the core drops a select whose guid isn't the open menu's sender, so each
    // one carries the NPC's own
    leader->SetFacingToObject(npc);
    WorldPacket hello;
    hello << npc->GetGUID();
    leader->GetSession()->HandleGossipHelloOpcode(hello);

    auto const offers = [&](GossipPick const& pick)
    {
        GossipMenu const& menu = leader->PlayerTalkClass->GetGossipMenu();
        return menu.GetSenderGUID() == npc->GetGUID() && (pick.scripted || menu.GetMenuId() == pick.menuId) &&
               menu.GetItem(pick.optionId) != nullptr;
    };
    auto const describe = [](GossipPick const& pick)
    {
        return pick.scripted ? "scripted option " + std::to_string(pick.optionId)
                             : "menu " + std::to_string(pick.menuId) + " option " + std::to_string(pick.optionId);
    };

    std::vector<GossipPick> const* chain = nullptr;
    for (std::vector<GossipPick> const& c : _start.chains)
        if (!c.empty() && offers(c.front()))
        {
            chain = &c;
            break;
        }
    if (!chain)
    {
        *why = npc->GetName() + "'s menu " +
               std::to_string(leader->PlayerTalkClass->GetGossipMenu().GetMenuId()) +
               " offers none of the row's opening options" +
               (unheld.empty() ? std::string() : " (" + leader->GetName() + " lacks achievement" + unheld + ")");
        leader->PlayerTalkClass->SendCloseGossip();
        return false;
    }

    for (GossipPick const& pick : *chain)
    {
        if (!offers(pick))
        {
            *why = describe(pick) + " was not on offer mid-chain";
            leader->PlayerTalkClass->SendCloseGossip();
            return false;
        }
        uint32 const menuId = pick.scripted ? leader->PlayerTalkClass->GetGossipMenu().GetMenuId() : pick.menuId;
        WorldPacket select;
        select << npc->GetGUID() << menuId << pick.optionId;
        select << std::string();  // no coded box
        leader->GetSession()->HandleGossipSelectOptionOpcode(select);
    }
    return true;
}

void DcTestRunJob::OpenBossPull(uint32 mask, bool engagedFirst)
{
    DcTestRunRecord::BossPull pull;
    pull.n = _pullTracker.pulls;
    pull.startMs = NowEpochMs();
    pull.start = engagedFirst ? "engaged" : "step";
    _record.bossPulls.push_back(pull);
    _pullStartMask = mask;
    _pullKillMs = 0;
    _lastEngageWhy.clear();
    _pullBlessHeldMs = 0;
    // the walk in from the drop point counts as progress again
    _bestDistEntry = 0;
    _bestDist = -1.f;
    LogZoneBuffCensus();
}

void DcTestRunJob::CloseBossPull(std::string const& outcome, uint64 endMs)
{
    if (_record.bossPulls.empty() || _record.bossPulls.back().endMs)
        return;
    DcTestRunRecord::BossPull& pull = _record.bossPulls.back();
    pull.endMs = endMs ? endMs : NowEpochMs();
    pull.outcome = outcome;
    LogZoneBuffTally(pull.n);
}

void DcTestRunJob::TickRepull(Player* tank, uint32 dt, uint32 mask, DcTestRun::Observation& obs)
{
    _startHold = DcTestRepull::StartHold{};
    _blessingLacks.clear();
    Player* const anchor = AnchorInInstance();
    if (!anchor)
    {
        _startHold.members = _pullTracker.Settled();
        if (_startHeldGate.Pass(_pullTracker.Settled(), dt, DcTestRepull::kStartHeldLogMs))
            LOG_INFO("playerbots.dungeonclear",
                     "TESTRUN {} pull {}/{}: start held: no member stands in instance {} of map {}; members: {}",
                     _record.runId, _pullTracker.pulls + 1, _pullCap, _destInstanceId, _mapId, MembersNotReady());
        return;
    }

    DcTestRepull::Sample s = SampleRepull(anchor, mask);
    // the once-per-run object use goes out as soon as the first pull's raid stands ready
    if (s.preStepPending && s.allReady && _pullTracker.phase == DcTestRepull::Phase::Prepare)
    {
        std::string why;
        if (UseObjects(tank, _useObjects, &why))
        {
            _objectsUsed = true;
            s.preStepPending = false;
        }
        else if (why != _lastPreStepWhy)
        {
            LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull 1: object use waits: {}", _record.runId, why);
            _lastPreStepWhy = why;
        }
    }
    if (_pullTracker.AsksBlessings(s))
    {
        _blessingLacks = SampleBlessings();
        s.blessed = _blessingLacks.empty();
    }
    if (s.killSeen && !_pullKillMs)
    {
        _pullKillMs = NowEpochMs();
        LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}: encounter credited", _record.runId,
                 _pullTracker.pulls);
    }

    DcTestRepull::Action const action =
        _pullTracker.Step(s, dt, _pullCap, _start.IsGossip(), _limits.wipeGraceMs);
    switch (action)
    {
        case DcTestRepull::Action::None:
            break;
        case DcTestRepull::Action::Revive:
            DropRefresh("a member died");
            ReviveAtDropPoint(tank);
            break;
        case DcTestRepull::Action::Refresh:
            QueueRefresh();
            break;
        case DcTestRepull::Action::Start:
        {
            // DC stays held through every pull: its pull logic and multipliers would stand in for the
            // encounter strategies under test, so an aggro start sets the boss on the tank instead
            std::string why;
            bool const started = _start.IsGossip()     ? RunGossipStart(tank, &why)
                                 : _start.IsTeleport() ? RunTeleportStart(tank, &why)
                                 : _start.IsObject()   ? RunObjectStart(tank, anchor, mask, &why)
                                                       : StageVehicles(&why) && EngageFocus(tank, &why) != nullptr;
            if (!started)
            {
                if (why != _lastStartWhy)
                    LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}: start waits: {}", _record.runId,
                             _pullTracker.pulls + 1, why);
                _lastStartWhy = why;
                break;
            }
            _lastStartWhy.clear();
            // a pet the refresh resummoned loads async, with the cooldowns it was saved with
            for (Slot const& slot : _slots)
                if (Player* bot = ObjectAccessor::FindPlayer(slot.guid))
                    if (Pet* pet = bot->GetPet())
                        pet->GetSpellHistory()->ResetAllCooldowns();
            if (!s.blessed)
                LOG_INFO("playerbots.dungeonclear",
                         "TESTRUN {} pull {}/{} started without every blessing, {}s waited: {}", _record.runId,
                         _pullTracker.pulls + 1, _pullCap, _pullTracker.BlessWaitMs() / 1000,
                         DcTestRepull::DescribeLacks(_blessingLacks));
            if (!s.itemEquipped)
                LOG_INFO("playerbots.dungeonclear",
                         "TESTRUN {} pull {}/{} started without item {} on every member, {}s waited aboard: {}",
                         _record.runId, _pullTracker.pulls + 1, _pullCap, _start.equipItem,
                         _pullTracker.AboardForMs() / 1000, MembersUnequipped());
            uint32 const blessHeldMs = _pullBlessHeldMs;
            bool const fightingAtStart = _start.IsObject();
            if (Transport const* const transport = StartTransport(anchor))
                _foughtTransport = transport->GetGUID();
            _pullTracker.PullStarted(fightingAtStart);
            OpenBossPull(mask, false);
            LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}/{} started ({}), held {}s for blessings",
                     _record.runId, _pullTracker.pulls, _pullCap, DcTestDungeonRegistry::StartStepName(_start),
                     blessHeldMs / 1000);
            break;
        }
        case DcTestRepull::Action::Engaged:
            DropRefresh("the boss engaged first");
            if (Transport const* const transport = StartTransport(anchor))
                _foughtTransport = transport->GetGUID();
            OpenBossPull(mask, true);
            LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}/{}: the boss engaged before the start step",
                     _record.runId, _pullTracker.pulls, _pullCap);
            break;
        case DcTestRepull::Action::Engage:
        {
            // the intro left the focus waiting for a player's pull; DC stays held through it
            std::string why;
            Creature* const target = EngageFocus(tank, &why);
            if (!target)
            {
                if (why != _lastEngageWhy)
                    LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}: engage after the gossip waits: {}",
                             _record.runId, _pullTracker.pulls, why);
                _lastEngageWhy = why;
                break;
            }
            _pullTracker.FocusEngaged();
            LOG_INFO("playerbots.dungeonclear",
                     "TESTRUN {} pull {}/{}: engaged {} {} on {} {:.1f}s after the start, {:.1f}yd off, in combat {}",
                     _record.runId, _pullTracker.pulls, _pullCap, target->GetEntry(), target->GetName(),
                     tank->GetName(), _pullTracker.phaseMs / 1000.0, tank->GetDistance(target),
                     YesNo(target->IsInCombat()));
            break;
        }
        case DcTestRepull::Action::Wipe:
            CloseBossPull(DcTestRepull::kOutcomeWipe, 0);
            HoldDc(tank, "test run: pull " + std::to_string(_pullTracker.pulls) + " wiped, resetting");
            LOG_INFO("playerbots.dungeonclear",
                     "TESTRUN {} pull {}/{} wiped, waiting for the encounter to reset", _record.runId,
                     _pullTracker.pulls, _pullCap);
            break;
        case DcTestRepull::Action::CapSpent:
            CloseBossPull(DcTestRepull::kOutcomeWipe, 0);
            obs.pullCapSpent = true;
            LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}/{} wiped, no pulls left", _record.runId,
                     _pullTracker.pulls, _pullCap);
            break;
    }

    if (_start.boardAt.IsSet() && _pullTracker.BoardDue(s) && SendToBoardPoint() > 0)
        _pullTracker.MarkBoardSent();

    if (_pullTracker.TransportBoardDue(s))
        if (Transport* const transport = StartTransport(anchor); transport && SendAboard(transport) > 0)
            _pullTracker.MarkTransportBoardSent();

    if (DcTestRepull::EnterAid const aid = _pullTracker.EnterAidDue(s); aid != DcTestRepull::EnterAid::None)
    {
        GiveEnterAid(aid, anchor);
        _pullTracker.EnterAidGiven();
    }

    if (_pullTracker.PackRespawnDue(s))
    {
        _pullTracker.MarkPackRespawned();
        if (uint32 const sent = RespawnFocusSpawns(anchor->GetMap()))
            LOG_INFO("playerbots.dungeonclear", "TESTRUN {} pull {}/{}: {} dead pack member(s) respawned",
                     _record.runId, _pullTracker.pulls + 1, _pullCap, sent);
    }

    // a start step that runs but fails has its own "start waits" line
    _startHold = _pullTracker.Holds(s, _start.IsGossip());
    _onlyBlessingsHeld = _startHold.OnlyBlessings();
    if (_startHeldGate.Pass(_startHold.Any(), dt, DcTestRepull::kStartHeldLogMs))
    {
        LogStartHeld(anchor, s.focus, _startHold);
        if (_startHold.seated)
            LogOnFootSight();
    }
}
