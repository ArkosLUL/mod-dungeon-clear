/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#include "DcTestDungeonRegistry.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>

#include "DBCStores.h"
#include "Log.h"
#include "PlayerbotAIConfig.h"
#include "SharedDefines.h"

#include "Ai/Dungeon/DungeonClear/Data/Events/DungeonEventTables.h"
#include "Ai/Dungeon/DungeonClear/Overrides/BossRosterRegistry.h"
#include "Ai/Dungeon/DungeonClear/Settings/DcSettings.h"

#include "TestRun/DcTestComp.h"
#include "TestRun/DcTestDifficulty.h"
#include "TestRun/DcTestGearTiers.h"
#include "TestRun/DcTestRepull.h"
#include "TestRun/DcTestRunRecord.h"
#include "Util/DcPlayerbotsConfig.h"

namespace DcTestDungeonRegistry
{
    namespace
    {
        // 25-man spawns keep this entry, difficulty_entry_1 (33885) only swaps the template
        constexpr std::uint32_t kXt002 = 33293;
        constexpr std::uint32_t kXt002BossId = 3;  // BOSS_XT002 in the core's ulduar.h
        constexpr std::uint32_t kIgnis = 33118;
        constexpr std::uint32_t kIgnisBossId = 1;  // BOSS_IGNIS
        constexpr std::uint32_t kKologarn = 32930;
        constexpr std::uint32_t kKologarnBossId = 5;  // BOSS_KOLOGARN
        // the Colossal Forge's trash, pairs patrolling through Ignis' fight
        constexpr std::uint32_t kForgeConstruct = 34085;
        constexpr std::uint32_t kMagmaRager = 34086;
        // the Scrapyard packs around XT's west scrap piles
        constexpr std::uint32_t kPartsRecoveryTechnician = 34267;
        constexpr std::uint32_t kSalvagebot = 34269;
        constexpr std::uint32_t kCompactobot = 34271;
        constexpr std::uint32_t kDisposalbot = 34273;
        // the antechamber below Kologarn's walkway
        constexpr std::uint32_t kHardenedIronGolem = 34190;
        constexpr std::uint32_t kRuneEtchedSentry = 34196;
        constexpr std::uint32_t kChamberOverseer = 34197;
        constexpr std::uint32_t kIronMender = 34198;
        constexpr std::uint32_t kLightningChargedIronDwarf = 34199;
        constexpr std::uint32_t kDisplacementDevice = 34203;
        // Freya's conservatory: the Guardian Lasher patrols through her fight area
        constexpr std::uint32_t kGuardianLasher = 33430;
        constexpr std::uint32_t kForestSwarmer = 33431;
        // the four Elder trash packs, one of each per pack; the Guardian of Life wanders into the fight
        constexpr std::uint32_t kMangroveEnt = 33525;
        constexpr std::uint32_t kIronrootLasher = 33526;
        constexpr std::uint32_t kNaturesBlade = 33527;
        constexpr std::uint32_t kGuardianOfLife = 33528;
        // Vezax's hall: Faceless Horrors patrol it, the Twilight packs stand where his camp forms
        constexpr std::uint32_t kFacelessHorror = 33772;
        constexpr std::uint32_t kTwilightAdherent = 33818;
        constexpr std::uint32_t kTwilightFrostMage = 33819;
        constexpr std::uint32_t kTwilightPyromancer = 33820;
        constexpr std::uint32_t kTwilightGuardian = 33822;
        constexpr std::uint32_t kTwilightSlayer = 33823;
        constexpr std::uint32_t kTwilightShadowblade = 33824;
        constexpr std::uint32_t kEnslavedFireElemental = 33838;

        DcRosterPick::SizedComp Sized(std::uint32_t size, std::uint32_t tanks, std::uint32_t healers,
                                      std::vector<DcRosterPick::Need> needs = {})
        {
            DcRosterPick::SizedComp c;
            c.size = size;
            c.comp.tanks = tanks;
            c.comp.healers = healers;
            c.comp.needs = std::move(needs);
            return c;
        }

        DcRosterPick::SizedComp SizedHeroic(std::uint32_t size, std::uint32_t tanks, std::uint32_t healers,
                                            std::vector<DcRosterPick::Need> needs = {})
        {
            DcRosterPick::SizedComp c = Sized(size, tanks, healers, std::move(needs));
            c.heroic = true;
            return c;
        }

        DcRosterPick::SizedComp SizedMainTank(std::uint32_t size, std::uint32_t tanks, std::uint32_t healers,
                                              std::vector<DcRosterPick::Need> mainTank,
                                              std::vector<DcRosterPick::Need> needs = {})
        {
            DcRosterPick::SizedComp c = Sized(size, tanks, healers, std::move(needs));
            c.comp.mainTank = std::move(mainTank);
            return c;
        }

        std::vector<DcRosterPick::Need> VezaxMainTank()
        {
            return { DcRosterPick::NeedClass(CLASS_DEATH_KNIGHT, 1), DcRosterPick::NeedClass(CLASS_WARRIOR, 1),
                     DcRosterPick::NeedClass(CLASS_DRUID, 1) };
        }

        // Barrett Ramsey, one entry per difficulty, each with a first pull and a
        // retry chain (the retry shows once the Beasts read FAIL). The heroic
        // first pull is offered only to a holder of Call of the Crusade.
        StartStep NorthrendBeastsStart()
        {
            namespace T = DcTrialOfTheCrusader;
            StartStep s = GossipStart(
                {T::NPC_BARRETT_BEASTS, T::NPC_BARRETT_BEASTS_HC},
                {{{T::MENU_BEASTS, 0}, {T::MENU_BEASTS_START, 0}},
                 {{T::MENU_BEASTS, 1}, {T::MENU_BEASTS_START, 1}},
                 {{T::MENU_BEASTS_HC, 0}, {T::MENU_BEASTS_HC_FIRST, 0}, {T::MENU_BEASTS_START, 0}},
                 {{T::MENU_BEASTS_HC, 2}, {T::MENU_BEASTS_START, 1}}});
            s.clickerAchievements = {T::ACHIEVEMENT_CALL_OF_THE_CRUSADE_25};
            s.summonsFocus = true;
            return s;
        }

        // A later stage's Barrett: one entry on every difficulty, option 0 of both
        // menus on a first pull and option 1 once the stage's boss reads FAIL.
        StartStep BarrettStageStart(std::uint32_t npc, std::uint32_t menu, std::uint32_t startMenu)
        {
            StartStep s = GossipStart(npc, {{{menu, 0}, {startMenu, 0}}, {{menu, 1}, {startMenu, 1}}});
            s.summonsFocus = true;
            return s;
        }

        // Kill order: healers, then casters, melee last. Both factions, only the other one's shows up.
        std::vector<std::uint32_t> FactionChampionsInKillOrder()
        {
            namespace T = DcTrialOfTheCrusader;
            return { T::NPC_HORDE_PALADIN_HOLY,          T::NPC_ALLIANCE_PALADIN_HOLY,
                     T::NPC_HORDE_PRIEST_DISCIPLINE,     T::NPC_ALLIANCE_PRIEST_DISCIPLINE,
                     T::NPC_HORDE_SHAMAN_RESTORATION,    T::NPC_ALLIANCE_SHAMAN_RESTORATION,
                     T::NPC_HORDE_DRUID_RESTORATION,     T::NPC_ALLIANCE_DRUID_RESTORATION,
                     T::NPC_HORDE_HUNTER,                T::NPC_ALLIANCE_HUNTER,
                     T::NPC_HORDE_MAGE,                  T::NPC_ALLIANCE_MAGE,
                     T::NPC_HORDE_WARLOCK,               T::NPC_ALLIANCE_WARLOCK,
                     T::NPC_HORDE_PRIEST_SHADOW,         T::NPC_ALLIANCE_PRIEST_SHADOW,
                     T::NPC_HORDE_DRUID_BALANCE,         T::NPC_ALLIANCE_DRUID_BALANCE,
                     T::NPC_HORDE_ROGUE,                 T::NPC_ALLIANCE_ROGUE,
                     T::NPC_HORDE_DEATH_KNIGHT,          T::NPC_ALLIANCE_DEATH_KNIGHT,
                     T::NPC_HORDE_WARRIOR,               T::NPC_ALLIANCE_WARRIOR,
                     T::NPC_HORDE_PALADIN_RETRIBUTION,   T::NPC_ALLIANCE_PALADIN_RETRIBUTION,
                     T::NPC_HORDE_SHAMAN_ENHANCEMENT,    T::NPC_ALLIANCE_SHAMAN_ENHANCEMENT };
        }

        // Ulduar: Flame Leviathan, hard mode with all four towers up, their default. Every pull is a
        // repeat pull: SPECIAL and one evade make him attackable with no intro and lay out a usable
        // vehicle set at x 119.8, and he's moved to the home his first engage gives him. The Shield
        // Wall at x 148.2 shuts on the engage, so once everyone is seated their vehicles are moved,
        // riders and all, onto a line inside it over the core's vehicle slots' y span. The drop is
        // inside the wall too: until the despawn of the gauntlet and the arena trash lands, the
        // nearest trash stands 32yd off and the nearest Defender generator 105yd.
        Row FlameLeviathanRow()
        {
            Row row{ "uld-leviathan", "Ulduar: Flame Leviathan", DcUlduar::MAP, 175.0f, -37.0f, 409.8f, 3.142f, 80,
                     "", 0,
                     "uld", { DcUlduar::NPC_FLAME_LEVIATHAN },
                     BossStateEquals(DcUlduar::BOSS_LEVIATHAN, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
                     {}, StagedVehicleStart({175.0f, 38.37f, 409.8f, 0.0f}, {175.0f, -112.37f, 409.8f, 0.0f}),
                     RoomClear::Off,
                     // every member rides: melee drive siege engines, ranged demolishers, tanks and healers too
                     { Sized(25, 2, 4), Sized(10, 2, 2) },
                     { DcUlduar::NPC_STEELFORGED_DEFENDER, DcUlduar::NPC_ULDUAR_COLOSSUS,
                       DcUlduar::NPC_RUNEFORGED_SENTRY, DcUlduar::NPC_ULDUAR_GAUNTLET_GENERATOR } };
            row.preState = { BossStateTo(DcUlduar::BOSS_LEVIATHAN, kEncounterSpecial) };
            row.focusHome = StartPoint{322.39f, -14.5f, 409.8f, 3.14f};
            row.start.boardAt = StartPoint{108.0f, -37.0f, 409.8f, 0.0f};
            return row;
        }

        std::vector<DcRosterPick::Need> MimironNeeds()
        {
            return { DcRosterPick::NeedClass(CLASS_PALADIN, 1, DcRosterPick::Role::Dps),
                     DcRosterPick::NeedClass(CLASS_HUNTER, 1) };
        }

        std::vector<DcRosterPick::Need> MimironNeeds10()
        {
            std::vector<DcRosterPick::Need> needs = MimironNeeds();
            needs.push_back(DcRosterPick::NeedClass(CLASS_WARLOCK, 1));
            return needs;
        }

        std::vector<DcRosterPick::Need> AnubarakNeeds()
        {
            return { DcRosterPick::NeedClass(CLASS_HUNTER, 1), DcRosterPick::NeedClass(CLASS_MAGE, 1) };
        }

        // Sartharion's engage calls in every living creature within 500yd, so none of these may stay
        std::vector<std::uint32_t> ObsidianSanctumTrash()
        {
            namespace O = DcObsidianSanctum;
            return { O::NPC_ONYX_SANCTUM_GUARDIAN, O::NPC_ONYX_BROOD_GENERAL, O::NPC_ONYX_BLAZE_MISTRESS,
                     O::NPC_ONYX_FLIGHT_CAPTAIN };
        }

        Row SoloDrakeRow(char const* token, char const* name, std::uint32_t npc, std::uint32_t bossId,
                         StartPoint drop)
        {
            return { token, name, DcObsidianSanctum::MAP, drop.x, drop.y, drop.z, drop.o, 80, "", 0,
                     "os", { npc }, BossStateEquals(bossId, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
                     {}, {}, RoomClear::Off,
                     { Sized(25, 2, 4), Sized(10, 2, 2) },
                     ObsidianSanctumTrash() };
        }

        std::vector<std::uint32_t> IccLowerSpireDone()
        {
            namespace I = DcIcecrownCitadel;
            // keep Deathwhisper before the gunship, her DONE spawns the ship and resets its state
            return { I::BOSS_LORD_MARROWGAR, I::BOSS_LADY_DEATHWHISPER, I::BOSS_GUNSHIP_BATTLE,
                     I::BOSS_DEATHBRINGER_SAURFANG };
        }

        std::vector<std::uint32_t> IccLowerSpireDoneAnd(std::vector<std::uint32_t> const& more)
        {
            std::vector<std::uint32_t> ids = IccLowerSpireDone();
            ids.insert(ids.end(), more.begin(), more.end());
            return ids;
        }

        Row IccRow(char const* token, char const* name, StartPoint drop, std::vector<std::uint32_t> focus,
                   std::uint32_t bossId, std::vector<std::uint32_t> preDone, StartStep start,
                   std::vector<std::uint32_t> preDespawn)
        {
            Row row{ token, name, DcIcecrownCitadel::MAP, drop.x, drop.y, drop.z, drop.o, 80, "", 0,
                     "icc", std::move(focus), BossStateEquals(bossId, kEncounterDone), 0,
                     kRaidScenarioOverallTimeoutS, 0,
                     std::move(preDone), std::move(start), RoomClear::Off,
                     { Sized(25, 2, 5), Sized(10, 2, 2) },
                     std::move(preDespawn) };
            row.preData = { SetInstanceData(DcIcecrownCitadel::DATA_BUFF_AVAILABLE, 0) };
            row.heroicZoneBuff = { DcIcecrownCitadel::SPELL_STRENGTH_OF_WRYNN_30,
                                   DcIcecrownCitadel::SPELL_HELLSCREAMS_WARSONG_30 };
            return row;
        }

        std::vector<std::uint32_t> RubySanctumTrashAnd(std::vector<std::uint32_t> const& earlierBosses)
        {
            namespace R = DcRubySanctum;
            std::vector<std::uint32_t> entries = { R::NPC_CHARSCALE_INVOKER, R::NPC_CHARSCALE_ASSAULTER,
                                                   R::NPC_CHARSCALE_ELITE, R::NPC_CHARSCALE_COMMANDER };
            entries.insert(entries.end(), earlierBosses.begin(), earlierBosses.end());
            return entries;
        }

        Row RsRow(char const* token, char const* name, StartPoint drop, std::uint32_t focus, std::uint32_t bossId,
                  std::vector<std::uint32_t> preDone, StartStep start, std::vector<DcRosterPick::SizedComp> comps,
                  std::vector<std::uint32_t> const& earlierBosses = {})
        {
            return { token, name, DcRubySanctum::MAP, drop.x, drop.y, drop.z, drop.o, 80, "", 0,
                     "rs", { focus }, BossStateEquals(bossId, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
                     std::move(preDone), std::move(start), RoomClear::Off,
                     std::move(comps), RubySanctumTrashAnd(earlierBosses) };
        }

        Row RsHalionRow()
        {
            namespace R = DcRubySanctum;
            std::vector<DcRosterPick::Need> const needs25 = { DcRosterPick::NeedClass(CLASS_SHAMAN, 2),
                                                              DcRosterPick::NeedClass(CLASS_HUNTER, 2) };
            Row row = RsRow("rs-halion", "Ruby Sanctum: Halion", {3156.0f, 498.3f, 72.7f, 1.571f}, R::NPC_HALION,
                            R::BOSS_HALION, { R::BOSS_BALTHARUS, R::BOSS_SAVIANA, R::BOSS_ZARITHRIAN },
                            AggroStart({}, true),
                            { Sized(25, 2, 5, needs25), Sized(10, 2, 2), SizedHeroic(25, 3, 5, needs25),
                              SizedHeroic(10, 2, 3, { DcRosterPick::NeedClass(CLASS_SHAMAN, 2) }) },
                            { R::NPC_BALTHARUS, R::NPC_SAVIANA, R::NPC_ZARITHRIAN });
            row.firstPullAfterS = 45;
            return row;
        }

        Row RsTrashRow(char const* token, char const* name, StartPoint drop, std::vector<std::uint32_t> pack)
        {
            Row row{ token, name, DcRubySanctum::MAP, drop.x, drop.y, drop.z, drop.o, 80, "", 0,
                     "rs", {}, FocusSpawnsDead(), 5, kRaidScenarioOverallTimeoutS, 0,
                     {}, {}, RoomClear::Off,
                     { Sized(25, 2, 5), Sized(10, 2, 2) }, RubySanctumTrashAnd({}) };
            row.focusSpawns = std::move(pack);
            return row;
        }

        Row IccDeathwhisperRow()
        {
            namespace I = DcIcecrownCitadel;
            Row row = IccRow("icc-deathwhisper", "Icecrown Citadel: Lady Deathwhisper",
                             {-540.0f, 2211.0f, 57.05f, 3.142f}, { I::NPC_LADY_DEATHWHISPER },
                             I::BOSS_LADY_DEATHWHISPER, { I::BOSS_LORD_MARROWGAR }, {},
                             { I::NPC_DEATHSPEAKER_SERVANT, I::NPC_DEATHSPEAKER_DISCIPLE, I::NPC_DEATHSPEAKER_ZEALOT,
                               I::NPC_DEATHSPEAKER_ATTENDANT, I::NPC_DEATHSPEAKER_HIGH_PRIEST });
            row.comps = { Sized(25, 3, 5), Sized(10, 2, 2) };
            return row;
        }

        Row IccGunshipRow()
        {
            namespace I = DcIcecrownCitadel;
            StartStep const start = EquipBeforeStart(
                BoardTransport(GossipStart(I::NPC_IGB_MURADIN_BRONZEBEARD, {{{I::MENU_MURADIN_GUNSHIP, 0}}}),
                               I::GUID_RAID_GUNSHIP, {0.0f, 0.0f, 21.0f, 0.0f}),
                I::ITEM_GOBLIN_ROCKET_PACK, 90);
            return IccRow("icc-gunship", "Icecrown Citadel: Gunship Battle", {-437.078f, 2390.1f, 191.233f, 1.5708f},
                          {}, I::BOSS_GUNSHIP_BATTLE, { I::BOSS_LORD_MARROWGAR, I::BOSS_LADY_DEATHWHISPER }, start,
                          {});
        }

        Row IccPutricideRow()
        {
            namespace I = DcIcecrownCitadel;
            Row row = IccRow("icc-putricide", "Icecrown Citadel: Professor Putricide",
                             {4356.6f, 3185.0f, 389.4f, 1.571f}, { I::NPC_PROFESSOR_PUTRICIDE },
                             I::BOSS_PROFESSOR_PUTRICIDE, IccLowerSpireDoneAnd({ I::BOSS_FESTERGUT, I::BOSS_ROTFACE }),
                             AggroStart({}, true), { I::NPC_FESTERGUT, I::NPC_ROTFACE });
            row.preState = { BossStateTo(I::BOSS_PROFESSOR_PUTRICIDE, kEncounterNotStarted) };
            return row;
        }

        Row IccBloodPrinceCouncilRow()
        {
            namespace I = DcIcecrownCitadel;
            Row row = IccRow("icc-blood-prince-council", "Icecrown Citadel: Blood Prince Council",
                             {4640.0f, 2769.0f, 361.18f, 0.0f},
                             { I::NPC_PRINCE_VALANAR, I::NPC_PRINCE_KELESETH, I::NPC_PRINCE_TALDARAM },
                             I::BOSS_BLOOD_PRINCE_COUNCIL, IccLowerSpireDone(), AggroStart({}, true),
                             { I::NPC_DARKFALLEN_ADVISOR, I::NPC_DARKFALLEN_COMMANDER, I::NPC_DARKFALLEN_LIEUTENANT,
                               I::NPC_DARKFALLEN_TACTICIAN });
            // enter out of the intro Blood-Queen's sight, her first update cancels an intro that already started
            row.enterAt = StartPoint{76.86f, 2211.37f, 30.12f, 3.15f};
            return row;
        }

        Row IccDeathbringerSaurfangRow()
        {
            namespace I = DcIcecrownCitadel;
            Row row = IccRow("icc-deathbringer-saurfang", "Icecrown Citadel: Deathbringer Saurfang",
                             {-549.07f, 2211.29f, 539.22f, 0.0f}, { I::NPC_DEATHBRINGER_SAURFANG },
                             I::BOSS_DEATHBRINGER_SAURFANG,
                             { I::BOSS_LORD_MARROWGAR, I::BOSS_LADY_DEATHWHISPER, I::BOSS_GUNSHIP_BATTLE },
                             GossipStart({ I::NPC_SE_MURADIN_BRONZEBEARD, I::NPC_SE_HIGH_OVERLORD_SAURFANG },
                                         {{ ScriptedPick(0) }}),
                             {});
            row.replayEnter = true;
            return row;
        }

        Row IccSindragosaRow()
        {
            namespace I = DcIcecrownCitadel;
            StartStep start = TeleportStart(4449.19f, 2484.57f, 203.38f, 3.142f);
            // inside lair trigger 5604 and over 23 yd from her, so the trigger's landing starts the pull, not her sight
            start.tankPoint = StartPoint{4424.50f, 2461.00f, 203.38f, 1.792f};
            start.attackableFocus = true;
            // keep out of 5604, anyone standing in it makes her take off and land, and the landing pulls the raid
            StartPoint const drop{4459.19f, 2484.57f, 203.38f, 3.142f};
            Row row = IccRow("icc-sindragosa", "Icecrown Citadel: Sindragosa", drop, { I::NPC_SINDRAGOSA },
                             I::BOSS_SINDRAGOSA,
                             IccLowerSpireDoneAnd({ I::BOSS_VALITHRIA_DREAMWALKER, I::BOSS_SINDRAGOSA_GAUNTLET }),
                             start, {});
            row.preKill = { I::NPC_FROSTWING_WHELP, I::NPC_FROSTWARDEN_HANDLER, I::NPC_RIMEFANG, I::NPC_SPINESTALKER };
            row.preState = { BossStateTo(I::BOSS_SINDRAGOSA, kEncounterNotStarted) };
            row.enterAt = StartPoint{76.86f, 2211.37f, 30.12f, 3.15f};
            return row;
        }

        static_assert(DcTestRepull::kMaxPullCap <= DcTrialOfTheCrusader::HEROIC_ATTEMPTS,
                      "a heroic Anub'arak run spends one attempt per wipe, and with none left he never comes back");
    }

    std::vector<Row> const& All()
    {
        namespace I = DcIcecrownCitadel;
        namespace R = DcRubySanctum;
        // Entrances = areatrigger_teleport targets (acore_world). Stratholme
        // uses the main (Crusaders' Square) gate, not the service entrance.
        // Dire Maul East uses the courtyard portal by Pusillin's start.
        // Every 3.3.5a 5-man dungeon, curated or not — uncurated maps ride the
        // auto-derived roster alone, and a failing run there is exactly the
        // signal the harness exists to produce. Sorted by recommended level.
        static std::vector<Row> const rows = {
            // --- Classic ---------------------------------------------------
            { "rfc",             "Ragefire Chasm",                389,     3.81f,   -14.82f,  -17.84f, 4.390f, 17, "" },
            { "wc",              "Wailing Caverns",                43,  -163.49f,   132.90f,  -73.66f, 5.830f, 22, "" },
            // Deadmines runs at 24, well above the 18 the instance nominally opens at.
            // Its back half is a level-18 party's problem: Gilnid is a level-20
            // elite and his foundry holds 19 level-18 ELITES, so at 18 the party
            // fights same-level elites the whole way in with no level margin at
            // all. See the RoomAggroRegistry row for map 36.
            { "deadmines",       "The Deadmines",                  36,   -16.40f,  -383.07f,   61.78f, 1.860f, 24, "" },
            { "sfk",             "Shadowfang Keep",                33,  -229.13f,  2109.18f,   76.89f, 1.267f, 24, "" },
            { "stockade",        "The Stockade",                   34,    54.23f,     0.28f,  -18.34f, 6.260f, 24, "" },
            { "bfd",             "Blackfathom Deeps",              48,  -151.89f,   106.96f,  -39.87f, 4.530f, 24, "" },
            { "rfk",             "Razorfen Kraul",                 47,  1943.00f,  1544.63f,   82.00f, 1.380f, 30, "" },
            { "sm-gy",           "Scarlet Monastery: Graveyard",  189,  1688.99f,  1053.48f,   18.68f, 0.001f, 30, "Graveyard" },
            { "gnomer",          "Gnomeregan",                     90,  -332.22f,    -2.28f, -150.86f, 2.770f, 32, "" },
            { "sm-lib",          "Scarlet Monastery: Library",    189,   255.35f,  -209.09f,   18.68f, 6.267f, 35, "Library" },
            { "sm-arm",          "Scarlet Monastery: Armory",     189,  1610.83f,  -323.43f,   18.67f, 6.280f, 38, "Armory" },
            { "sm-cath",         "Scarlet Monastery: Cathedral",  189,   855.68f,  1321.50f,   18.67f, 0.002f, 40, "Cathedral" },
            { "rfd",             "Razorfen Downs",                129,  2592.55f,  1107.50f,   51.29f, 4.740f, 40, "" },
            { "uldaman",         "Uldaman",                        70,  -226.80f,    49.09f,  -46.03f, 1.390f, 44, "" },
            { "zf",              "Zul'Farrak",                    209,  1213.52f,   841.59f,    8.93f, 6.090f, 46, "" },
            // Maraudon: the whole dungeon, then its three dungeon-finder wings at
            // their lfg_dungeon_template entrances (see MaraudonEvents). The row's
            // token IS the run wing; `maraudon` clears all of it.
            { "maraudon",        "Maraudon",                      349,  1019.69f,  -458.31f,  -43.43f, 0.310f, 48, "" },
            { "mara-orange",     "Maraudon: Orange Crystals",     349,  1019.69f,  -458.31f,  -43.43f, 0.310f, 46, "Orange" },
            { "mara-purple",     "Maraudon: Purple Crystals",     349,   752.91f,  -616.53f,  -33.11f, 1.370f, 46, "Purple" },
            { "mara-pw",         "Maraudon: Pristine Waters",     349,   495.70f,    17.34f,  -96.31f, 3.119f, 48, "Pristine Waters" },
            { "st",              "The Temple of Atal'Hakkar",     109,  -319.24f,    99.90f, -131.85f, 3.190f, 52, "" },
            // Blackrock Depths is two dungeons on one map (see BlackrockDepthsEvents):
            // the Detention Block (Gerstahn -> Bael'Gar) and the Upper City
            // (Shadowforge Lock, Angerforge -> Thaurissan). Both enter at the one
            // portal, as the dungeon finder does. The retired `brd` token aliases
            // to `brd-db`.
            { "brd-db",          "Blackrock Depths: Detention Block", 230, 456.93f,  34.09f,  -68.09f, 4.712f, 54, "Detention Block" },
            // The Upper City's no-progress net is wider than the global 600s: in
            // the Lyceum a lost torch costs a 300s Flame Keeper respawn (plus the
            // 330s torch-wait stall it is allowed) between two objective latches.
            { "brd-uc",          "Blackrock Depths: Upper City",  230,   456.93f,    34.09f,  -68.09f, 4.712f, 58, "Upper City",
              0, nullptr, {}, {}, 0, 0, /*noProgressS*/ 900 },
            // Blackrock Spire is two dungeons on one map (see BlackrockSpireEvents).
            // LBRS enters at the shared portal; UBRS drops the party inside the
            // shared hall facing the Dragonspine Door (GO 164725), where a UBRS
            // run starts in practice. The retired `brs` token aliases to `lbrs`.
            // UBRS gets the Upper City's 900s no-progress budget: Emberseer's
            // ~69s release after the altar and the stadium's five waves are
            // legitimate quiet stretches between objective latches.
            { "lbrs",            "Lower Blackrock Spire",         229,    78.51f,  -225.04f,   49.84f, 5.100f, 58, "LBRS" },
            { "ubrs",            "Upper Blackrock Spire",         229,   105.00f,  -320.00f,   65.50f, 0.041f, 60, "UBRS",
              0, nullptr, {}, {}, 0, 0, /*noProgressS*/ 900 },
            { "dm-east",         "Dire Maul: East",               429,    44.45f,  -154.82f,   -2.71f, 0.000f, 58, "East" },
            { "dm-west",         "Dire Maul: West",               429,   -62.97f,   159.87f,   -3.46f, 3.148f, 60, "West" },
            { "dm-north",        "Dire Maul: North",              429,   255.25f,   -16.06f,   -2.59f, 4.700f, 60, "North" },
            { "scholo",          "Scholomance",                   289,   196.37f,   127.05f,  134.91f, 6.090f, 60, "" },
            { "strat",           "Stratholme",                    329,  3593.15f, -3646.56f,  138.50f, 5.330f, 60, "" },
            // --- The Burning Crusade --------------------------------------
            { "ramparts",        "Hellfire Ramparts",             543, -1355.24f,  1641.12f,   68.25f, 0.669f, 62, "", 70 },
            { "blood-furnace",   "The Blood Furnace",             542,    -4.00f,    14.64f,  -44.80f, 4.887f, 63, "", 70 },
            { "slave-pens",      "The Slave Pens",                547,   120.10f,  -131.96f,   -0.80f, 1.476f, 64, "", 70 },
            { "underbog",        "The Underbog",                  546,     9.71f,   -16.20f,   -2.75f, 5.571f, 64, "", 70 },
            { "mana-tombs",      "Mana-Tombs",                    557,     0.02f,     0.95f,   -0.95f, 3.032f, 66, "", 70 },
            { "auchenai",        "Auchenai Crypts",               558,   -21.90f,     0.16f,   -0.12f, 0.035f, 67, "", 70 },
            { "sethekk",         "Sethekk Halls",                 556,    -4.68f,    -0.09f,    0.01f, 0.035f, 68, "", 70 },
            { "old-hillsbrad",   "Old Hillsbrad Foothills",       560,  2741.87f,  1315.25f,   14.04f, 2.960f, 68, "", 70 },
            { "shadow-labs",     "Shadow Labyrinth",              555,     0.49f,    -0.22f,   -1.13f, 3.159f, 70, "", 70 },
            { "steamvault",      "The Steamvault",                545,   -13.84f,     6.75f,   -4.26f, 0.000f, 70, "", 70 },
            { "shattered-halls", "The Shattered Halls",           540,   -40.87f,   -19.75f,  -13.81f, 1.111f, 70, "", 70 },
            { "black-morass",    "The Black Morass",              269, -1496.24f,  7034.70f,   32.56f, 1.757f, 70, "", 70 },
            { "botanica",        "The Botanica",                  553,    40.04f,   -28.61f,   -1.12f, 2.359f, 70, "", 70 },
            { "mechanar",        "The Mechanar",                  554,   -28.91f,     0.68f,   -1.81f, 0.035f, 70, "", 70 },
            { "arcatraz",        "The Arcatraz",                  552,    -1.23f,     0.01f,   -0.20f, 0.016f, 70, "", 70 },
            { "mgt",             "Magisters' Terrace",            585,     7.09f,    -0.45f,   -2.80f, 0.050f, 70, "", 70 },
            // --- Wrath of the Lich King -----------------------------------
            { "uk",              "Utgarde Keep",                  574,   153.79f,   -86.55f,   12.55f, 0.304f, 70, "", 80 },
            { "nexus",           "The Nexus",                     576,   145.87f,   -10.55f,  -16.64f, 1.528f, 71, "", 80 },
            { "an",              "Azjol-Nerub",                   601,   413.31f,   795.97f,  831.35f, 5.500f, 74, "", 80 },
            { "ok",              "Ahn'kahet: The Old Kingdom",    619,   333.35f, -1109.94f,   69.77f, 0.553f, 74, "", 80 },
            { "dtk",             "Drak'Tharon Keep",              600,  -517.34f,  -487.98f,   11.01f, 4.831f, 75, "", 80 },
            { "vh",              "The Violet Hold",               608,  1808.82f,   803.93f,   44.36f, 6.282f, 75, "", 80 },
            { "gundrak",         "Gundrak",                       604,  1891.84f,   832.17f,  176.67f, 2.109f, 77, "", 80 },
            { "hos",             "Halls of Stone",                599,  1153.24f,   806.16f,  195.94f, 4.715f, 78, "", 80 },
            { "hol",             "Halls of Lightning",            602,  1331.47f,   259.62f,   53.40f, 4.772f, 80, "", 80 },
            { "cos",             "The Culling of Stratholme",     595,  1431.10f,   556.92f,   36.69f, 5.160f, 80, "", 80 },
            { "oculus",          "The Oculus",                    578,  1055.93f,   986.85f,  361.07f, 5.745f, 80, "", 80 },
            { "up",              "Utgarde Pinnacle",              575,   584.12f,  -327.97f,  110.14f, 3.122f, 80, "", 80 },
            { "toc",             "Trial of the Champion",         650,   805.23f,   618.04f,  412.39f, 3.146f, 80, "", 80 },
            { "fos",             "The Forge of Souls",            632,  4922.86f,  2175.63f,  638.73f, 2.004f, 80, "", 80 },
            { "pos",             "Pit of Saron",                  658,   435.74f,   212.41f,  528.71f, 6.256f, 80, "", 80 },
            { "hor",             "Halls of Reflection",           668,  5239.01f,  1932.64f,  707.70f, 0.801f, 80, "", 80 },

            // --- RAIDS (raid-support Plan D/E). Entrances are the world-DB
            // areatrigger targets (MC 2886, BWL 3726, Gruul 4535, Kara 4131);
            // heroicLevel stays 0 on every raid row: a raid's difficulty and size
            // come from `diff=` (DcTestDifficulty), checked against the map's own
            // MapDifficulty rows. Without diff= a raid run is difficulty 0 and
            // picks its size via `size=` (default 10 for iteration speed — see the
            // raid-support plan). Classic rows run at 60.
            { "mc",              "Molten Core",                   409,  1091.89f,  -466.99f, -105.08f, 3.142f, 60, "" },
            { "bwl",             "Blackwing Lair",                469, -7673.03f, -1106.08f,  396.65f, 0.178f, 60, "" },
            // The other classic raids, from the same table (ZG 3928, AQ20 4008,
            // AQ40 4010, Onyxia 2848). Onyxia runs at 80: the 3.3.5 core ships her
            // level-80 revamp, so a realm that de-levels her passes `level=60`.
            { "zg",              "Zul'Gurub",                     309, -11916.10f, -1230.53f,  92.53f, 4.719f, 60, "" },
            { "aq20",            "Ruins of Ahn'Qiraj",            509, -8429.74f,  1512.14f,   31.91f, 2.580f, 60, "" },
            { "aq40",            "Temple of Ahn'Qiraj",           531, -8231.33f,  2010.60f,  129.33f, 0.930f, 60, "" },
            { "ony",             "Onyxia's Lair",                 249,    29.16f,   -71.34f,   -8.18f, 4.580f, 80, "" },
            // Gruul's Lair (TBC, level 70, 25-man): two kill-credit encounters
            // — High King Maulgar with his four-ogre council (instance
            // MINIONS of his encounter, despawned on his death), then Gruul —
            // down one linear corridor with 13 trash spawns. Both bosses
            // auto-derive from BossSpawnIndex, so the map has no roster patch
            // and no event file; the Maulgar portcullis (184468) is
            // DOOR_TYPE_PASSAGE on his encounter and opens itself. The
            // playerbots `gruulslair` strategy tanks Krosh with a MAGE and
            // Kiggler with a BALANCE DRUID and expects three tanks; a drawn
            // comp missing any of those leaves that ogre loose (pick the comp
            // on the roster page when it matters).
            { "gruul",           "Gruul's Lair",                  565,    62.78f,    35.46f,   -3.98f, 1.418f, 70, "" },
            // Karazhan (TBC, level 70, 10-man only — MapDifficulty caps it
            // at 10, so the launch form offers no 25 preset and a bigger run
            // is refused before it spawns). Main entrance, areatrigger 4131;
            // no key requirement in dungeon_access_template, min level 68.
            // Kill-credit encounters with a static spawn auto-derive (Moroes,
            // Maiden, Curator, Terestian, Aran, Netherspite, Malchezaar); the
            // other four run on event data (KarazhanEvents.cpp): Attumen has no
            // spawn (engaged through Midnight), Opera credits Barnes (a friendly
            // gossip NPC who starts the play), Chess credits the Status Bar
            // trigger (the chess objective plays the game instead), and
            // Nightbane lands only after the urn.
            { "kara",            "Karazhan",                      532, -11100.00f, -2003.98f,   49.89f, 0.577f, 70, "" },
            // WotLK raids at 80, areatriggers 5379 (Ulduar), 5503 (Trial of the Crusader), 5243
            // (Obsidian Sanctum), 5290 (Eye of Eternity), 5670 (Icecrown Citadel) and 5869 (Ruby Sanctum). `toc` is
            // already Trial of the Champion, hence `totc`.
            { "uld",             "Ulduar",                        603,  -914.04f,  -148.98f,  463.14f, 6.280f, 80, "" },
            { "totc",            "Trial of the Crusader",         649,   563.61f,    80.68f,  395.20f, 1.590f, 80, "" },
            { "os",              "The Obsidian Sanctum",          615,  3228.58f,   385.86f,   65.55f, 1.578f, 80, "" },
            { "eoe",             "The Eye of Eternity",           616,   728.06f,  1329.03f,  275.00f, 5.515f, 80, "" },
            { "icc",             "Icecrown Citadel",              631,    76.86f,  2211.37f,   30.00f, 3.150f, 80, "" },
            { "rs",              "The Ruby Sanctum",              724,  3274.00f,   533.53f,   87.67f, 3.160f, 80, "" },

            // --- SCENARIOS (Karazhan chess plan, T1). A scenario is a slice of
            // a parent row: an in-map drop point, a focus roster and (usually)
            // its own success predicate — see the Row's scenario fields. Kept
            // at the END of the table so every by-map scan (DcRezRecovery's
            // entrance lookup) meets the parent first. Spelled positionally:
            //   { token, name, map, x, y, z, o, level, "", 0 (no heroic),
            //     "<parent>", { focus entries }, InstanceDataEquals(id, v),
            //     graceS, overallTimeoutS, noProgressS,
            //     { preDone boss ids }, GossipStart(...) or {} for aggro,
            //     RoomClear::Off|On, { comps }, { preDespawn entries },
            //     firstPullAfterS, { preData writes }, { useObjects entries } },
            // A raid boss row (a boss state reaching DONE) re-pulls in place
            // until the kill (DcTestRepull); it takes kRaidScenarioOverallTimeoutS
            // and RoomClear::Off, then its comps.
            // ValidateScenario (gtest-pinned over this table) rejects a row
            // whose parent, map or focus does not line up.

            // Karazhan: Chess (T2). The raid lands on the Gamesman's Hall floor
            // off the board's col-0 edge (the chess objective's own anchor,
            // facing the board), everything but the chess objective is skipped,
            // and the run passes once GetData(DATA_CHESS_EVENT) reads DONE — with
            // 60s of grace for the conductor to loot the Dust Covered Chest. The
            // event's first step (walk into the hall) is satisfied on landing.
            // Up to three games of fifteen minutes plus the retries fit in the
            // half hour; the game bumps the event progress sequence on every
            // accepted move, piece death and phase change, so five minutes with
            // none of those is a real stall. No pre-loot: the harness revives and
            // unbinds at teardown, which also clears the win's perm-bind.
            { "kara-chess",      "Karazhan: Chess",               532,
              DcKarazhan::HALL_X, DcKarazhan::HALL_Y, DcKarazhan::HALL_Z, 5.608f, 70, "", 0,
              "kara", { BossRosterRegistry::ObjectiveEntry(DcKarazhan::OBJ_CHESS) },
              InstanceDataEquals(DcKarazhan::DATA_CHESS_EVENT, DcKarazhan::CHESS_EVENT_DONE),
              60, 1800, 300 },

            // Ulduar: XT-002 Deconstructor. Navprobe-clean drop ~37yd off his
            // patrol (path 1360540). The Scrapyard trash goes: tanked at his spot,
            // his adds spawn at the west piles inside those packs, and a Pummeller
            // within 10yd of one calls the whole pack in.
            { "uld-xt002",       "Ulduar: XT-002 Deconstructor",  603,   815.0f,   -10.0f,  409.803f, 0.0f, 80, "", 0,
              "uld", { kXt002 }, BossStateEquals(kXt002BossId, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              { Sized(25, 2, 4), Sized(10, 2, 2) },
              { kPartsRecoveryTechnician, kSalvagebot, kCompactobot, kDisposalbot } },

            // Trial of the Crusader: Northrend Beasts, summoned by Barrett's
            // gossip, passed once boss 0 reads DONE. The drop is Barrett's own
            // spot: navprobe can't check it (the arena floor is a GameObject),
            // and nothing may stand south of the portcullis at y 78. A wipe
            // resolves through the instance's cleanup, which resummons Barrett.
            { "totc-beasts",     "Trial of the Crusader: Northrend Beasts", DcTrialOfTheCrusader::MAP,
              DcTrialOfTheCrusader::BARRETT_X, DcTrialOfTheCrusader::BARRETT_Y, DcTrialOfTheCrusader::BARRETT_Z,
              1.571f, 80, "", 0,
              "totc",
              { DcTrialOfTheCrusader::NPC_GORMOK, DcTrialOfTheCrusader::NPC_DREADSCALE,
                DcTrialOfTheCrusader::NPC_ACIDMAW, DcTrialOfTheCrusader::NPC_ICEHOWL },
              BossStateEquals(DcTrialOfTheCrusader::BOSS_NORTHREND_BEASTS, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, NorthrendBeastsStart(), RoomClear::Off,
              // a paladin's Hand of Protection resets Gormok's Impale stacks
              { Sized(25, 3, 4, {DcRosterPick::NeedClass(CLASS_PALADIN, 1)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_PALADIN, 1)}) } },

            // Trial of the Crusader: Lord Jaraxxus, same drop. A first pull plays
            // Fizzlebang's ~70s summoning before he attacks, a retry frees the
            // Jaraxxus left chained at the centre right away.
            { "totc-jaraxxus",   "Trial of the Crusader: Lord Jaraxxus", DcTrialOfTheCrusader::MAP,
              DcTrialOfTheCrusader::BARRETT_X, DcTrialOfTheCrusader::BARRETT_Y, DcTrialOfTheCrusader::BARRETT_Z,
              1.571f, 80, "", 0,
              "totc", { DcTrialOfTheCrusader::NPC_JARAXXUS },
              BossStateEquals(DcTrialOfTheCrusader::BOSS_JARAXXUS, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              { DcTrialOfTheCrusader::BOSS_NORTHREND_BEASTS },
              BarrettStageStart(DcTrialOfTheCrusader::NPC_BARRETT_JARAXXUS, DcTrialOfTheCrusader::MENU_JARAXXUS,
                                DcTrialOfTheCrusader::MENU_JARAXXUS_START),
              RoomClear::Off,
              // Spellsteal takes his Nether Power stacks
              { Sized(25, 3, 4, {DcRosterPick::NeedClass(CLASS_MAGE, 1)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_MAGE, 1)}) } },

            // Trial of the Crusader: Faction Champions, same drop, and the same wait as the twins past
            // the Barrett summon Jaraxxus' DONE schedules. The champions jump down by their stands and
            // idle, released 4s later, until a player comes within 23yd, so the start sets one on the
            // main tank and the first to engage sends the rest at their nearest player. Focus is in kill
            // order, so that one is the healer the raid kills first. A wipe despawns the lineup, sets
            // the encounter FAIL and brings Barrett back; the next pull rolls a new lineup.
            { "totc-champions",  "Trial of the Crusader: Faction Champions", DcTrialOfTheCrusader::MAP,
              DcTrialOfTheCrusader::BARRETT_X, DcTrialOfTheCrusader::BARRETT_Y, DcTrialOfTheCrusader::BARRETT_Z,
              1.571f, 80, "", 0,
              "totc", FactionChampionsInKillOrder(),
              BossStateEquals(DcTrialOfTheCrusader::BOSS_FACTION_CHAMPIONS, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              { DcTrialOfTheCrusader::BOSS_NORTHREND_BEASTS, DcTrialOfTheCrusader::BOSS_JARAXXUS },
              EngageAfterGossip(BarrettStageStart(DcTrialOfTheCrusader::NPC_BARRETT_CHAMPIONS,
                                                  DcTrialOfTheCrusader::MENU_CHAMPIONS,
                                                  DcTrialOfTheCrusader::MENU_CHAMPIONS_START)),
              RoomClear::Off,
              // a dps death knight for Death Grip and Chains of Ice, a mage to counterspell heals. The
              // paladin and priest the strategy also wants come with every roster's tanks or healers.
              { Sized(25, 2, 4, {DcRosterPick::NeedClass(CLASS_DEATH_KNIGHT, 1, DcRosterPick::Role::Dps),
                                 DcRosterPick::NeedClass(CLASS_MAGE, 1)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_DEATH_KNIGHT, 1, DcRosterPick::Role::Dps),
                                 DcRosterPick::NeedClass(CLASS_MAGE, 1)}) },
              {}, 60 },

            // Trial of the Crusader: Twin Val'kyr, same drop. preDone order matters,
            // each DONE moves the stage on. Jaraxxus' DONE ends ~50s later in a
            // Barrett summon: a pick before that gets a second Barrett with his
            // gossip up mid-intro, which ends the bots' staging early.
            // The intro frees the twins ~25s after the gossip, 85yd off and out of their
            // aggro range, and the bots wait on their door stands for a player's pull, so
            // the start sets Fjola on the main tank.
            { "totc-twins",      "Trial of the Crusader: Twin Val'kyr", DcTrialOfTheCrusader::MAP,
              DcTrialOfTheCrusader::BARRETT_X, DcTrialOfTheCrusader::BARRETT_Y, DcTrialOfTheCrusader::BARRETT_Z,
              1.571f, 80, "", 0,
              "totc", { DcTrialOfTheCrusader::NPC_FJOLA, DcTrialOfTheCrusader::NPC_EYDIS },
              BossStateEquals(DcTrialOfTheCrusader::BOSS_TWIN_VALKYR, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              { DcTrialOfTheCrusader::BOSS_NORTHREND_BEASTS, DcTrialOfTheCrusader::BOSS_JARAXXUS,
                DcTrialOfTheCrusader::BOSS_FACTION_CHAMPIONS },
              EngageAfterGossip(BarrettStageStart(DcTrialOfTheCrusader::NPC_BARRETT_VALKYR,
                                                  DcTrialOfTheCrusader::MENU_VALKYR,
                                                  DcTrialOfTheCrusader::MENU_VALKYR_START)),
              RoomClear::Off,
              // a shaman's lust for heroic Eydis's Pact, a dps one so the healers stay the default
              { Sized(25, 2, 4, {DcRosterPick::NeedClass(CLASS_SHAMAN, 1, DcRosterPick::Role::Dps)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_SHAMAN, 1, DcRosterPick::Role::Dps)}) },
              {}, 60 },

            // keep the drop within 60yd of his spawn, once he's up only a member that close can make him attackable
            { "totc-anubarak",   "Trial of the Crusader: Anub'arak", DcTrialOfTheCrusader::MAP,
              745.0f, 135.0f, 142.6f, 0.0f, 80, "", 0,
              "totc", { DcTrialOfTheCrusader::NPC_ANUBARAK },
              BossStateEquals(DcTrialOfTheCrusader::BOSS_ANUBARAK, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              { DcTrialOfTheCrusader::BOSS_NORTHREND_BEASTS, DcTrialOfTheCrusader::BOSS_JARAXXUS,
                DcTrialOfTheCrusader::BOSS_FACTION_CHAMPIONS, DcTrialOfTheCrusader::BOSS_TWIN_VALKYR },
              FocusOnEnter(AggroStart({}, true)), RoomClear::Off,
              { Sized(25, 3, 5, AnubarakNeeds()), Sized(10, 3, 2, AnubarakNeeds()) },
              {}, 140 },

            // Ulduar: Algalon. The antechamber console, used once with the key its lock asks for,
            // brings Brann and then him. He's immune through the intro and engaging him early
            // breaks it, so the start waits until he's attackable. Drop is 21yd north of his
            // landing spot, inside the room door and his 120yd wipe check. Only Dark Matter in
            // another phase is near; the Chamber Overseer by the console goes.
            { "uld-algalon",     "Ulduar: Algalon the Observer",  DcUlduar::MAP, 1632.0f, -282.0f, 417.3f, 4.712f, 80, "", 0,
              "uld", { DcUlduar::NPC_ALGALON }, BossStateEquals(DcUlduar::BOSS_ALGALON, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, AggroStart({}, true), RoomClear::Off,
              // shadow priest soaks Big Bang, the third tank at 25 is the swap handler
              { Sized(25, 3, 4, {DcRosterPick::NeedSpec(CLASS_PRIEST, "shadow pve")}),
                Sized(10, 2, 2, {DcRosterPick::NeedSpec(CLASS_PRIEST, "shadow pve")}) },
              { kChamberOverseer }, 0,
              {}, { DcUlduar::GO_PLANETARIUM_ACCESS_10, DcUlduar::GO_PLANETARIUM_ACCESS_25 } },

            // Ulduar: Yogg-Saron. Sara starts by herself once a player is within 90yd (3D), so a
            // drop in range would pull mid refresh. Drop is 12yd west of the chamber doors, 114yd
            // out, and the start moves the raid inside them. Keepers: Freya only, written as
            // instance data before the first pull.
            { "uld-yogg",        "Ulduar: Yogg-Saron",            DcUlduar::MAP, 1866.0f, -24.0f, 334.2f, 0.0f, 80, "", 0,
              "uld", { DcUlduar::NPC_SARA }, BossStateEquals(DcUlduar::BOSS_YOGGSARON, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              // navprobe floor 332.31; still 84.3yd from Sara in 3D
              {}, TeleportStart(1896.0f, -25.0f, 332.3f, 0.0f), RoomClear::Off,
              // every roster draft has the priest or shaman the strategy wants against fear
              { Sized(25, 2, 4), Sized(10, 2, 2) },
              { kFacelessHorror }, 0,
              { StorePersistent(DcUlduar::PERSISTENT_KEEPERS_MASK, DcUlduar::KEEPER_FREYA_BIT),
                SetInstanceData(DcUlduar::DATA_KEEPER_TELEPORTED, 0) } },
            { "uld-yogg-alone",  "Ulduar: Yogg-Saron, no Keeper", DcUlduar::MAP, 1866.0f, -24.0f, 334.2f, 0.0f, 80, "", 0,
              "uld", { DcUlduar::NPC_SARA }, BossStateEquals(DcUlduar::BOSS_YOGGSARON, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, TeleportStart(1896.0f, -25.0f, 332.3f, 0.0f), RoomClear::Off,
              { Sized(25, 2, 4), Sized(10, 2, 2) },
              { kFacelessHorror }, 0,
              { StorePersistent(DcUlduar::PERSISTENT_KEEPERS_MASK, 0),
                SetInstanceData(DcUlduar::DATA_KEEPER_TELEPORTED, 0) } },

            // Ulduar: Thorim. Damage to any of the arena's start pack starts him, so the start
            // engages the Behemoth. Drop is inside the arena's north-east edge, so the fence closes
            // behind the raid, and 31yd or more from the pack: at 18yd the pack aggroed on the raid
            // before the pre-pull refresh. The stands' Dark Runes are immune. Two patrols outside
            // the fence pass 40yd off, a floor down, and are removed as a precaution.
            { "uld-thorim",      "Ulduar: Thorim",                DcUlduar::MAP, 2152.0f, -232.0f, 420.15f, 4.712f, 80, "", 0,
              "uld", { DcUlduar::NPC_THORIM }, BossStateEquals(DcUlduar::BOSS_THORIM, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, AggroStart({ DcUlduar::NPC_JORMUNGAR_BEHEMOTH }), RoomClear::Off,
              // Frost Resistance Aura once Sif joins, Aspect of the Wild against his nature damage
              { Sized(25, 2, 4, {DcRosterPick::NeedClass(CLASS_PALADIN, 1), DcRosterPick::NeedClass(CLASS_HUNTER, 1)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_PALADIN, 1), DcRosterPick::NeedClass(CLASS_HUNTER, 1)}) },
              { DcUlduar::NPC_DARK_RUNE_THUNDERER, DcUlduar::NPC_DARK_RUNE_RAVAGER } },

            // Ulduar: Ignis. Four trash pairs patrol the room he's fought in, so
            // they're despawned. He and his constructs never aggro on sight, so the
            // drop sits at his feet, out of the patrols' reach until the despawn lands.
            { "uld-ignis",       "Ulduar: Ignis the Furnace Master", 603,   586.5f,   365.0f,  360.9f, 1.571f, 80, "", 0,
              "uld", { kIgnis }, BossStateEquals(kIgnisBossId, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              { Sized(25, 2, 4), Sized(10, 2, 2) },
              { kForgeConstruct, kMagmaRager } },

            // Ulduar: Kologarn. On the walkway 39yd short of him: he aggroes only
            // inside 30yd. The antechamber trash 20yd below goes: a bot dodging his
            // eyebeam can walk out the door and down the stairs into it.
            { "uld-kologarn",    "Ulduar: Kologarn",              603,  1758.0f,   -24.0f,  448.8f, 0.0f, 80, "", 0,
              "uld", { kKologarn }, BossStateEquals(kKologarnBossId, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              // Aspect of the Wild against his nature damage
              { Sized(25, 2, 4, {DcRosterPick::NeedClass(CLASS_HUNTER, 1)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_HUNTER, 1)}) },
              { kHardenedIronGolem, kRuneEtchedSentry, kChamberOverseer, kIronMender,
                kLightningChargedIronDwarf, kDisplacementDevice } },

            // Ulduar: Razorscale, started from her Expedition Commander's gossip. Dropped at
            // the camp beside him, nothing hostile on the ground within 140yd. A wipe despawns
            // her and the whole expedition, harpoons included, for 20s; his gossip coming back
            // is the reset.
            { "uld-razorscale",  "Ulduar: Razorscale",            DcUlduar::MAP, 585.67f, -100.0f, 391.6f, 4.712f, 80, "", 0,
              "uld", { DcUlduar::NPC_RAZORSCALE }, BossStateEquals(DcUlduar::BOSS_RAZORSCALE, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, GossipStart(DcUlduar::NPC_EXPEDITION_COMMANDER, {{{DcUlduar::MENU_EXPEDITION_COMMANDER, 0}}}),
              RoomClear::Off,
              // the harpoon crews are ranged dps, which every pool's picks have plenty of
              { Sized(25, 2, 4), Sized(10, 2, 2) } },

            // Ulduar: the Assembly of Iron. Engaging Steelbreaker pulls the other two. Dropped
            // 40yd east of him on the hall's axis, inside the door that shuts during the fight.
            // On a wipe the last member to reset brings the other two back at once, one killed
            // in the pull too, and stays gone 20s himself, under the 30s settle.
            { "uld-assembly",    "Ulduar: Assembly of Iron",      DcUlduar::MAP, 1627.18f, 121.03f, 427.27f, 3.142f, 80, "", 0,
              "uld", { DcUlduar::NPC_STEELBREAKER, DcUlduar::NPC_MOLGEIM, DcUlduar::NPC_BRUNDIR },
              BossStateEquals(DcUlduar::BOSS_ASSEMBLY, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              // a tank per member at 25; Aspect of the Wild against the nature damage. A fifth healer
              // at 25: with four, healer mana ran out before Steelbreaker was alone in every pool
              { Sized(25, 3, 5, {DcRosterPick::NeedClass(CLASS_HUNTER, 1)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_HUNTER, 1)}) } },

            // Ulduar: Auriaya. She patrols the ring's north, east and south arcs with her
            // sentries, so the drop is up the corridor off its north-west corner, 41yd from her
            // path and 45yd short of the Twilight pack. A keeper pair stands on her tank spots,
            // and all four pairs share its two entries.
            { "uld-auriaya",     "Ulduar: Auriaya",               DcUlduar::MAP, 1922.0f, 80.0f, 412.4f, 5.502f, 80, "", 0,
              "uld", { DcUlduar::NPC_AURIAYA }, BossStateEquals(DcUlduar::BOSS_AURIAYA, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              // Fear Ward against her Terrifying Screech
              { Sized(25, 2, 4, {DcRosterPick::NeedClass(CLASS_PRIEST, 1)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_PRIEST, 1)}) },
              { DcUlduar::NPC_STORM_TEMPERED_KEEPER, DcUlduar::NPC_STORM_TEMPERED_KEEPER_2 } },

            // Ulduar: Hodir. He never aggroes on sight, but hitting a frozen helper's ice block
            // pulls him, so the drop sits 10yd inside his entrance door, 46yd from the nearest
            // block: out of reach of an AoE cast there. The Winter Revenant pack turns just
            // outside that door, so it goes. A wipe brings him back 20s later with fresh frozen
            // helpers and the Rare Cache.
            { "uld-hodir",       "Ulduar: Hodir",                 DcUlduar::MAP, 1998.0f, -288.0f, 432.7f, 1.571f, 80, "", 0,
              "uld", { DcUlduar::NPC_HODIR }, BossStateEquals(DcUlduar::BOSS_HODIR, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              // Frost Resistance Aura against Frozen Blows
              { Sized(25, 2, 4, {DcRosterPick::NeedClass(CLASS_PALADIN, 1)}),
                Sized(10, 2, 2, {DcRosterPick::NeedClass(CLASS_PALADIN, 1)}) },
              { DcUlduar::NPC_WINTER_REVENANT, DcUlduar::NPC_WINTER_RUMBLER } },

            // Ulduar: Freya. She patrols the conservatory on path 1365540 and aggroes on sight, so the
            // drop sits south of it, 35yd from the nearest leg and from her spawn.
            // The Guardian Lasher patrol (path 1366040) crosses the fight area and the Swarmers lie
            // 50yd north of it, so both go, and so do the four Elder trash packs a raid clears on the
            // way in (a Sun Beam dodge pulled one into the fight). The three Elders stand 140 to 180yd
            // out, alive at every pull: that is her hard mode.
            { "uld-freya",       "Ulduar: Freya",                 DcUlduar::MAP, 2362.0f, -78.0f, 425.8f, 1.571f, 80, "", 0,
              "uld", { DcUlduar::NPC_FREYA }, BossStateEquals(DcUlduar::BOSS_FREYA, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              // two dps death knights for Army of the Dead, one per lasher wave; Frost Nova and Frost Trap
              { Sized(25, 2, 4, {DcRosterPick::NeedClass(CLASS_DEATH_KNIGHT, 2, DcRosterPick::Role::Dps),
                                 DcRosterPick::NeedClass(CLASS_MAGE, 1), DcRosterPick::NeedClass(CLASS_HUNTER, 1)}),
                Sized(10, 2, 3, {DcRosterPick::NeedClass(CLASS_DEATH_KNIGHT, 2, DcRosterPick::Role::Dps),
                                 DcRosterPick::NeedClass(CLASS_MAGE, 1), DcRosterPick::NeedClass(CLASS_HUNTER, 1)}) },
              { kGuardianLasher, kForestSwarmer, kMangroveEnt, kIronrootLasher, kNaturesBlade, kGuardianOfLife } },

            // Ulduar: Mimiron, hard mode. The tank presses his Big Red Button every pull: it arms hard mode
            // and pulls him onto the presser, and his reset after a wipe clears hard mode and frees the
            // button. The focus is the Leviathan Mk II, his encounter's credit entry, there all fight.
            // Nothing in the room aggroes on sight. Dropped 28yd west of the room centre, 39yd inside the
            // west door that shuts on the pull. The Boomer XP-500s lap a ring outside the doors, 80yd off
            // the drop at the closest and 8yd above its floor, and only blow up on contact, so they stay.
            { "uld-mimiron",     "Ulduar: Mimiron",               DcUlduar::MAP, 2717.0f, 2570.7f, 364.31f, 0.0f, 80, "", 0,
              "uld", { DcUlduar::NPC_LEVIATHAN_MK_II }, BossStateEquals(DcUlduar::BOSS_MIMIRON, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, ObjectStart({ DcUlduar::GO_MIMIRON_BIG_RED_BUTTON }), RoomClear::Off,
              // hard mode: two paladins for Fire Resistance Aura and, in phase 3, Frost Resistance Aura (a
              // ret plus the tanks' or healers' one at 10), a hunter to slow Bomb Bots. The ret is also a
              // non-tank melee, which is all the Magnetic Core carrier has to be.
              { Sized(25, 2, 4, MimironNeeds()), Sized(10, 2, 2, MimironNeeds10()) } },

            // Ulduar: Vezax. He never aggroes on sight, the harness sets him on the tank. Dropped 15yd
            // north of his spawn, where the camp forms, and 22yd short of the nearest Twilight pack.
            // Faceless Horrors patrol the hall's flanks and a marked camp member's arc ends beside one,
            // so they go with the packs. A Pyromancer summons its Enslaved Fire Elemental on reset.
            // The Animus spawns only if the raid leaves every Saronite Vapor alive for three minutes.
            { "uld-vezax",       "Ulduar: General Vezax",         DcUlduar::MAP, 1852.8f, 96.0f, 342.4f, 4.712f, 80, "", 0,
              "uld", { DcUlduar::NPC_VEZAX }, BossStateEquals(DcUlduar::BOSS_VEZAX, kEncounterDone), 0,
              kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              // Aura of Despair blocks every mana return, so a mana tank runs dry and loses him.
              // A death knight first, else a warrior or a bear for pools without a DK tank.
              { SizedMainTank(25, 2, 4, VezaxMainTank()), SizedMainTank(10, 2, 2, VezaxMainTank()) },
              { kFacelessHorror, kTwilightAdherent, kTwilightFrostMage, kTwilightPyromancer, kTwilightGuardian,
                kTwilightSlayer, kTwilightShadowblade, kEnslavedFireElemental } },

            FlameLeviathanRow(),

            { "os-sartharion",   "Obsidian Sanctum: Sartharion",  DcObsidianSanctum::MAP, 3236.0f, 500.0f, 59.0f, 1.571f, 80, "", 0,
              "os", { DcObsidianSanctum::NPC_SARTHARION },
              BossStateEquals(DcObsidianSanctum::BOSS_SARTHARION, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
              {}, {}, RoomClear::Off,
              { Sized(25, 3, 5, {DcRosterPick::NeedClass(CLASS_HUNTER, 1)}),
                Sized(10, 2, 3, {DcRosterPick::NeedClass(CLASS_HUNTER, 1)}) },
              ObsidianSanctumTrash() },
            SoloDrakeRow("os-tenebron", "Obsidian Sanctum: Tenebron", DcObsidianSanctum::NPC_TENEBRON,
                         DcObsidianSanctum::BOSS_TENEBRON, {3282.54f, 668.89f, 86.28f, 3.403f}),
            SoloDrakeRow("os-shadron", "Obsidian Sanctum: Shadron", DcObsidianSanctum::NPC_SHADRON,
                         DcObsidianSanctum::BOSS_SHADRON, {3363.06f, 570.28f, 96.42f, 4.712f}),
            SoloDrakeRow("os-vesperon", "Obsidian Sanctum: Vesperon", DcObsidianSanctum::NPC_VESPERON,
                         DcObsidianSanctum::BOSS_VESPERON, {3145.68f, 565.71f, 89.35f, 4.712f}),

            { "eoe-malygos",     "Eye of Eternity: Malygos",      DcEyeOfEternity::MAP, 728.06f, 1329.03f, 275.0f, 5.515f, 80, "", 0,
              "eoe", { DcEyeOfEternity::NPC_MALYGOS },
              BossStateEquals(DcEyeOfEternity::BOSS_MALYGOS, kEncounterDone), 0, kRaidScenarioOverallTimeoutS, 0,
              {}, ObjectStart({ DcEyeOfEternity::GO_FOCUSING_IRIS_10, DcEyeOfEternity::GO_FOCUSING_IRIS_25 }),
              RoomClear::Off,
              { Sized(25, 2, 5), Sized(10, 2, 3) } },

            IccRow("icc-marrowgar", "Icecrown Citadel: Lord Marrowgar", {-358.0f, 2211.0f, 42.32f, 3.142f},
                   { I::NPC_LORD_MARROWGAR }, I::BOSS_LORD_MARROWGAR, {}, {},
                   { I::NPC_SERVANT_OF_THE_THRONE, I::NPC_NERUBAR_BROODKEEPER, I::NPC_ANCIENT_SKELETAL_SOLDIER }),
            IccDeathwhisperRow(),
            IccGunshipRow(),
            IccDeathbringerSaurfangRow(),
            IccRow("icc-festergut", "Icecrown Citadel: Festergut", {4267.7f, 3095.0f, 360.39f, 1.571f},
                   { I::NPC_FESTERGUT }, I::BOSS_FESTERGUT, IccLowerSpireDone(), {}, {}),
            IccRow("icc-rotface", "Icecrown Citadel: Rotface", {4445.7f, 3095.0f, 360.39f, 1.571f},
                   { I::NPC_ROTFACE }, I::BOSS_ROTFACE, IccLowerSpireDone(), {}, {}),
            IccPutricideRow(),
            IccBloodPrinceCouncilRow(),
            IccRow("icc-blood-queen", "Icecrown Citadel: Blood-Queen Lana'thel", {4575.0f, 2769.0f, 400.14f, 0.0f},
                   { I::NPC_BLOOD_QUEEN_LANA_THEL }, I::BOSS_BLOOD_QUEEN_LANA_THEL,
                   IccLowerSpireDoneAnd({ I::BOSS_BLOOD_PRINCE_COUNCIL }), {},
                   { I::NPC_PRINCE_VALANAR, I::NPC_PRINCE_KELESETH, I::NPC_PRINCE_TALDARAM,
                     I::NPC_BLOOD_QUEEN_LANA_THEL_INTRO }),
            IccRow("icc-valithria", "Icecrown Citadel: Valithria Dreamwalker", {4270.0f, 2484.0f, 365.35f, 3.142f},
                   { I::NPC_GREEN_DRAGON_COMBAT_TRIGGER }, I::BOSS_VALITHRIA_DREAMWALKER, IccLowerSpireDone(),
                   AggroStart({ I::NPC_RISEN_ARCHMAGE }), {}),
            IccSindragosaRow(),
            IccRow("icc-lich-king", "Icecrown Citadel: The Lich King", {529.302f, -2124.49f, 840.857f, 3.1765f},
                   { I::NPC_THE_LICH_KING }, I::BOSS_THE_LICH_KING,
                   IccLowerSpireDoneAnd({ I::BOSS_FESTERGUT, I::BOSS_ROTFACE, I::BOSS_PROFESSOR_PUTRICIDE,
                                          I::BOSS_BLOOD_PRINCE_COUNCIL, I::BOSS_BLOOD_QUEEN_LANA_THEL,
                                          I::BOSS_VALITHRIA_DREAMWALKER, I::BOSS_SINDRAGOSA_GAUNTLET,
                                          I::BOSS_SINDRAGOSA }),
                   GossipStart(I::NPC_HIGHLORD_TIRION_FORDRING_LK, {{{I::MENU_TIRION_LICH_KING, 0}}}), {}),

            RsRow("rs-baltharus", "Ruby Sanctum: Baltharus the Warborn", {3153.1f, 430.5f, 84.7f, 4.712f},
                  R::NPC_BALTHARUS, R::BOSS_BALTHARUS, {}, {}, { Sized(25, 2, 5), Sized(10, 2, 2) }),
            RsRow("rs-saviana", "Ruby Sanctum: Saviana Ragefire", {3177.0f, 606.0f, 77.6f, 2.26f},
                  R::NPC_SAVIANA, R::BOSS_SAVIANA, {}, {},
                  { Sized(25, 2, 5, { DcRosterPick::NeedClass(CLASS_HUNTER, 1) }),
                    Sized(10, 2, 2, { DcRosterPick::NeedClass(CLASS_HUNTER, 1) }) }),
            RsRow("rs-zarithrian", "Ruby Sanctum: General Zarithrian", {3010.0f, 505.0f, 89.2f, 0.53f},
                  R::NPC_ZARITHRIAN, R::BOSS_ZARITHRIAN, { R::BOSS_BALTHARUS, R::BOSS_SAVIANA },
                  AggroStart({}, true), { Sized(25, 2, 5), Sized(10, 2, 2) },
                  { R::NPC_BALTHARUS, R::NPC_SAVIANA }),
            RsHalionRow(),
            RsTrashRow("rs-trash-b", "Ruby Sanctum: trash pack B, Charscale Commander",
                       {3121.0f, 533.3f, 72.9f, 2.01f},
                       { R::SPAWN_PACK_B_COMMANDER, R::SPAWN_PACK_B_INVOKER_1, R::SPAWN_PACK_B_INVOKER_2,
                         R::SPAWN_PACK_B_ASSAULTER_1, R::SPAWN_PACK_B_ASSAULTER_2 }),
            RsTrashRow("rs-trash-e", "Ruby Sanctum: trash pack E, one Assaulter and two Invokers",
                       {3274.0f, 533.531f, 87.665f, 4.383f},
                       { R::SPAWN_PACK_E_ASSAULTER, R::SPAWN_PACK_E_INVOKER_1, R::SPAWN_PACK_E_INVOKER_2 }),
            RsTrashRow("rs-trash-f", "Ruby Sanctum: trash pack F, two Assaulters and one Invoker",
                       {3274.0f, 533.531f, 87.665f, 1.587f},
                       { R::SPAWN_PACK_F_ASSAULTER_1, R::SPAWN_PACK_F_ASSAULTER_2, R::SPAWN_PACK_F_INVOKER }),
            RsTrashRow("rs-trash-g", "Ruby Sanctum: trash pack G, two Charscale Elites",
                       {3077.3f, 439.6f, 78.7f, 2.72f}, { R::SPAWN_PACK_G_ELITE_1, R::SPAWN_PACK_G_ELITE_2 }),
        };
        return rows;
    }

    std::vector<Alias> const& Aliases()
    {
        static std::vector<Alias> const aliases = {
            { "brs", "lbrs" },   // Blackrock Spire before the LBRS/UBRS split
            { "brd", "brd-db" }, // Blackrock Depths before the Detention Block/Upper City split
        };
        return aliases;
    }

    char const* AliasTarget(std::string const& token)
    {
        for (Alias const& a : Aliases())
            if (token == a.from)
                return a.to;
        return nullptr;
    }

    Row const* Find(std::string const& tokenOrMapId)
    {
        return Find(tokenOrMapId, All());
    }

    Row const* Find(std::string const& tokenOrMapId, std::vector<Row> const& rows)
    {
        if (tokenOrMapId.empty())
            return nullptr;

        for (Row const& row : rows)
            if (tokenOrMapId == row.token)
                return &row;

        if (char const* target = AliasTarget(tokenOrMapId))
        {
            for (Row const& row : rows)
                if (std::string(target) == row.token)
                {
                    LOG_INFO("playerbots.dungeonclear",
                             "[dc-test] dungeon token '{}' is retired — resolving it as '{}'",
                             tokenOrMapId, target);
                    return &row;
                }
            return nullptr;
        }

        // Numeric fallback — only unambiguous for maps with a single row.
        char* end = nullptr;
        unsigned long const asMap = std::strtoul(tokenOrMapId.c_str(), &end, 10);
        if (!end || *end != '\0' || asMap == 0)
            return nullptr;

        Row const* hit = nullptr;
        for (Row const& row : rows)
        {
            // A scenario is a slice of its parent, never "the dungeon on map N":
            // `.dc test start 532` must keep meaning the whole of Karazhan no
            // matter how many scenarios hang off it.
            if (IsScenario(row) || row.mapId != asMap)
                continue;
            if (hit)
                return nullptr;  // wing-split map: demand a wing token
            hit = &row;
        }
        return hit;
    }

    std::string DescribePredicate(SuccessPredicate const& p)
    {
        switch (p.kind)
        {
            case SuccessPredicate::Kind::InstanceDataEquals:
                return "instanceData(" + std::to_string(p.dataId) + ")==" + std::to_string(p.value);
            case SuccessPredicate::Kind::BossStateEquals:
                return "bossState(" + std::to_string(p.dataId) + ")==" + std::to_string(p.value);
            case SuccessPredicate::Kind::FocusSpawnsDead:
                return "focusSpawnsDead";
            case SuccessPredicate::Kind::None:
                break;
        }
        return "";
    }

    std::string ValidateScenario(Row const& row, std::vector<Row> const& rows,
                                 std::vector<std::uint32_t> const* rosterEntries)
    {
        std::set<std::pair<std::uint32_t, bool>> compSizes;
        for (DcRosterPick::SizedComp const& c : row.comps)
        {
            if (c.size < DcTestComp::kMinPartySize || c.size > DcTestComp::kMaxPartySize)
                return "comp for size " + std::to_string(c.size) + " is outside " +
                       std::to_string(DcTestComp::kMinPartySize) + "-" + std::to_string(DcTestComp::kMaxPartySize);
            if (!compSizes.insert({c.size, c.heroic}).second)
                return "two " + std::string(c.heroic ? "heroic " : "") + "comps for size " +
                       std::to_string(c.size);
            if (std::string const why = DcRosterPick::ValidateComp(c.comp, c.size); !why.empty())
                return "comp for size " + std::to_string(c.size) + ": " + why;
        }

        if (row.heroicZoneBuff.IsSet() && (!row.heroicZoneBuff.alliance || !row.heroicZoneBuff.horde))
            return "the heroic zone buff names a spell for one faction only";

        if (!IsScenario(row))
        {
            // The scenario-only knobs mean nothing on a full-dungeon row, and a
            // focus there would silently skip most of the dungeon.
            if (!row.focusEntries.empty() || row.success.IsSet() || row.successGraceS ||
                !row.preDone.empty() || row.start.IsGossip() || row.start.summonsFocus ||
                row.start.engageAfterGossip || !row.start.clickerAchievements.empty() ||
                row.clearRoomBeforeBoss != RoomClear::Default ||
                !row.preDespawn.empty() || row.firstPullAfterS || !row.preData.empty() || !row.useObjects.empty() ||
                row.start.IsTeleport() || !row.start.engageEntries.empty() || row.start.attackableFocus ||
                row.start.IsObject() || !row.start.objectEntries.empty() || row.start.focusOnEnter)
                return "focus/success/preDone/start/room clear/preDespawn/first pull wait/preData/useObjects set "
                       "on a row that is not a scenario (no scenarioOf)";
            if (row.start.seated || row.start.staging.IsSet() || row.start.boardAt.IsSet() || !row.preState.empty() ||
                row.focusHome.IsSet() || row.enterAt.IsSet() || !row.preKill.empty() || row.replayEnter ||
                !row.focusSpawns.empty())
                return "seated start/staging line/board point/preState/focus home/entry point/preKill/replayed "
                       "player-enter hook/focusSpawns set on a row that is not a scenario (no scenarioOf)";
            if (row.start.BoardsTransport() || row.start.transportBoardOffset.IsSet() || row.start.equipItem ||
                row.start.equipItemWaitS)
                return "transport board/equipped-item wait set on a row that is not a scenario (no scenarioOf)";
            return "";
        }

        std::string const parentToken = row.scenarioOf;
        if (parentToken.empty())
            return "scenarioOf is empty";
        if (parentToken == row.token)
            return "scenario names itself as its parent";

        Row const* parent = nullptr;
        for (Row const& r : rows)
            if (parentToken == r.token)
            {
                parent = &r;
                break;
            }
        if (!parent)
            return "parent '" + parentToken + "' is not in the catalogue";
        if (IsScenario(*parent))
            return "parent '" + parentToken + "' is itself a scenario";
        if (parent->mapId != row.mapId)
            return "scenario map " + std::to_string(row.mapId) + " differs from parent '" +
                   parentToken + "' map " + std::to_string(parent->mapId);

        if (row.heroicLevel)
            return "scenarios offer no heroic mode (heroicLevel must be 0)";

        if (row.focusSpawns.empty() == ReadsFocusSpawns(row.success))
            return "focusSpawns and a success of dead spawns need each other";
        if (!row.focusSpawns.empty())
        {
            if (!row.focusEntries.empty())
                return "a row focuses entries or spawns, never both";
            std::set<std::uint32_t> spawns;
            for (std::uint32_t spawn : row.focusSpawns)
            {
                if (spawn == 0)
                    return "focus spawn 0";
                if (!spawns.insert(spawn).second)
                    return "duplicate focus spawn " + std::to_string(spawn);
            }
            if (row.start.kind != StartStep::Kind::Aggro || !row.start.engageEntries.empty() || row.start.seated ||
                row.start.focusOnEnter || row.start.BoardsTransport() || !row.preState.empty() ||
                !row.preKill.empty())
                return "focusSpawns take a plain aggro start: no gossip, teleport or object start, engage entries, "
                       "seated start, focus on enter, transport board, preState or preKill";
        }
        else if (row.focusEntries.empty())
        {
            if (!SuccessIsKill(row.success) || !row.start.IsGossip())
                return "scenario has no focusEntries; only a gossip start on a row whose success is a boss state "
                       "reaching DONE goes without";
            if (row.start.summonsFocus || row.start.engageAfterGossip || row.start.attackableFocus ||
                row.start.focusOnEnter || !row.preState.empty() || row.focusHome.IsSet() || !row.preKill.empty())
                return "a scenario with no focusEntries takes no summoned or attackable focus, engage after the "
                       "gossip, focus on enter, preState, focus home or preKill";
        }
        std::set<std::uint32_t> seen;
        std::size_t onRoster = 0;
        for (std::uint32_t entry : row.focusEntries)
        {
            if (entry == 0)
                return "focus entry 0";
            if (!seen.insert(entry).second)
                return "duplicate focus entry " + std::to_string(entry);
            if (!rosterEntries)
                continue;
            if (std::find(rosterEntries->begin(), rosterEntries->end(), entry) != rosterEntries->end())
                ++onRoster;
            else if (!row.start.summonsFocus)
                return "focus entry " + std::to_string(entry) + " is not on map " +
                       std::to_string(row.mapId) + "'s roster";
        }
        // the run is scoped to the roster entries it focuses, so it needs one
        if (rosterEntries && !row.focusEntries.empty() && onRoster == 0)
            return "no focus entry is on map " + std::to_string(row.mapId) + "'s roster";

        if (row.success.kind == SuccessPredicate::Kind::InstanceDataEquals && row.success.dataId == 0)
            return "success predicate names no instance data id";
        if (row.successGraceS && !row.success.IsSet())
            return "successGraceS without a success predicate";

        std::set<std::uint32_t> doneIds;
        for (std::uint32_t id : row.preDone)
            if (!doneIds.insert(id).second)
                return "duplicate preDone boss id " + std::to_string(id);

        std::set<std::uint32_t> despawnIds;
        for (std::uint32_t entry : row.preDespawn)
        {
            if (entry == 0)
                return "preDespawn entry 0";
            if (!despawnIds.insert(entry).second)
                return "duplicate preDespawn entry " + std::to_string(entry);
            if (seen.count(entry))
                return "preDespawn names focus entry " + std::to_string(entry);
        }

        std::set<std::uint32_t> killIds;
        for (std::uint32_t entry : row.preKill)
        {
            if (entry == 0)
                return "preKill entry 0";
            if (!killIds.insert(entry).second)
                return "duplicate preKill entry " + std::to_string(entry);
            if (seen.count(entry))
                return "preKill names focus entry " + std::to_string(entry);
            if (despawnIds.count(entry))
                return "preKill names entry " + std::to_string(entry) + ", which preDespawn removes";
        }
        if (!row.preKill.empty() && !SuccessIsKill(row.success))
            return "preKill needs a row whose success is the focus kill (the rows that re-pull)";
        if (row.replayEnter && row.preDone.empty() && row.preData.empty() && row.preState.empty() &&
            row.preKill.empty())
            return "a replayed player-enter hook needs a pre-step that sets what the hook reads";

        if (row.firstPullAfterS && !SuccessIsKill(row.success))
            return "firstPullAfterS needs a row whose success is the focus kill (the rows that re-pull)";

        std::set<std::pair<std::uint8_t, std::uint32_t>> writes;
        for (InstanceWrite const& w : row.preData)
            if (!writes.insert({static_cast<std::uint8_t>(w.kind), w.id}).second)
                return "duplicate preData write " + DescribeWrite(w);

        std::set<std::uint32_t> objects;
        for (std::uint32_t entry : row.useObjects)
        {
            if (entry == 0)
                return "useObjects entry 0";
            if (!objects.insert(entry).second)
                return "duplicate useObjects entry " + std::to_string(entry);
        }
        if (!row.useObjects.empty() && !SuccessIsKill(row.success))
            return "useObjects needs a row whose success is the focus kill (the rows that re-pull)";

        std::set<std::uint32_t> stateIds;
        for (BossStateWrite const& w : row.preState)
        {
            if (!stateIds.insert(w.bossId).second)
                return "duplicate preState boss id " + std::to_string(w.bossId);
            if (doneIds.count(w.bossId))
                return "preState sets boss id " + std::to_string(w.bossId) + ", which preDone sets DONE";
            if (w.state == kEncounterDone)
                return "preState sets boss id " + std::to_string(w.bossId) + " DONE: that is preDone's job";
            if (w.state >= kEncounterToBeDecided)
                return "preState sets boss id " + std::to_string(w.bossId) + " to state " + std::to_string(w.state) +
                       ", not a state a pull leaves";
        }
        if (row.focusHome.IsSet() && row.preState.empty())
            return "a focus home needs preState (the focus moves home with the evade preState runs)";
        if (row.enterAt.IsSet() && std::hypot(row.enterAt.x - row.x, row.enterAt.y - row.y) < 1.0f)
            return "an entry point at the drop moves nobody";
        if (!row.preState.empty() && !SuccessIsKill(row.success))
            return "preState needs a row whose success is the focus kill (the rows that re-pull)";

        if (row.start.seated || row.start.staging.IsSet())
        {
            if (!SuccessIsKill(row.success))
                return "a seated start or a staging line needs a row whose success is the focus kill (the rows "
                       "that re-pull)";
            if (row.start.IsGossip() || row.start.IsTeleport() || row.start.IsObject())
                return "a seated start and a staging line belong to an aggro start";
        }
        if (row.start.staging.IsSet())
        {
            StagingLine const& line = row.start.staging;
            if (!row.start.seated)
                return "a staging line needs the seated start: it moves the vehicles the members ride";
            if (!line.from.IsSet() || !line.to.IsSet())
                return "a staging line needs both ends";
            if (std::hypot(line.to.x - line.from.x, line.to.y - line.from.y) < 1.0f)
                return "a staging line's ends are the same point";
        }
        if (row.start.boardAt.IsSet())
        {
            if (!row.start.seated)
                return "a board point needs the seated start: it sends the members on foot to the vehicles";
            if (std::hypot(row.start.boardAt.x - row.x, row.start.boardAt.y - row.y) < 1.0f)
                return "a board point at the drop moves nobody";
        }
        if (row.start.BoardsTransport() || row.start.transportBoardOffset.IsSet())
        {
            if (!SuccessIsKill(row.success))
                return "a transport board needs a row whose success is the focus kill (the rows that re-pull)";
            if (!row.start.BoardsTransport())
                return "a transport board offset names no transport (an instance guid data id)";
            if (!row.start.transportBoardOffset.IsSet())
                return "a transport board names no offset on the transport";
        }
        if (row.start.equipItem || row.start.equipItemWaitS)
        {
            if (!SuccessIsKill(row.success))
                return "an equipped-item wait needs a row whose success is the focus kill (the rows that re-pull)";
            if (!row.start.equipItem)
                return "an equipped-item wait names no item";
            if (!row.start.equipItemWaitS)
                return "an equipped-item wait has no cap";
        }

        if ((row.start.IsTeleport() || row.start.IsObject() || !row.start.engageEntries.empty() ||
             row.start.attackableFocus || row.start.focusOnEnter) &&
            !SuccessIsKill(row.success))
            return "a teleport or object start, engage entries, an attackable focus and a focus on enter need a row "
                   "whose success is the focus kill (the rows that re-pull)";

        if (row.start.IsObject())
        {
            if (row.start.objectEntries.empty())
                return "an object start names no object";
            std::set<std::uint32_t> used;
            for (std::uint32_t entry : row.start.objectEntries)
            {
                if (entry == 0)
                    return "object start entry 0";
                if (!used.insert(entry).second)
                    return "duplicate object start entry " + std::to_string(entry);
            }
        }
        else if (!row.start.objectEntries.empty())
            return "only an object start names objects to use";

        if (row.start.tankPoint.IsSet() && !row.start.IsTeleport())
            return "only a teleport start sends the tank to a point of its own";

        if (row.start.IsGossip())
        {
            // Only a kill row re-pulls, so anywhere else the start step would never run.
            if (!SuccessIsKill(row.success))
                return "a gossip start needs a row whose success is the focus kill "
                       "(a boss state reaching DONE)";
            if (row.start.npcEntries.empty())
                return "gossip start names no NPC";
            std::set<std::uint32_t> npcs;
            for (std::uint32_t entry : row.start.npcEntries)
            {
                if (entry == 0)
                    return "gossip NPC entry 0";
                if (!npcs.insert(entry).second)
                    return "duplicate gossip NPC entry " + std::to_string(entry);
            }
            if (row.start.chains.empty())
                return "gossip start has no option chain";
            for (std::vector<GossipPick> const& chain : row.start.chains)
            {
                if (chain.empty())
                    return "gossip start has an empty option chain";
                for (GossipPick const& pick : chain)
                {
                    if (pick.scripted && pick.menuId != 0)
                        return "scripted gossip pick names menu " + std::to_string(pick.menuId) +
                               ", but a script's menu carries no id to match";
                    if (!pick.scripted && pick.menuId == 0)
                        return "gossip pick names menu 0";
                }
            }
            std::set<std::uint32_t> achievements;
            for (std::uint32_t id : row.start.clickerAchievements)
            {
                if (id == 0)
                    return "clicker achievement 0";
                if (!achievements.insert(id).second)
                    return "duplicate clicker achievement " + std::to_string(id);
            }
            if (!row.start.engageEntries.empty())
                return "a gossip start takes no engage entries";
            if (row.start.point.IsSet())
                return "a gossip start takes no teleport point";
        }
        else
        {
            if (!row.start.npcEntries.empty() || !row.start.chains.empty() ||
                !row.start.clickerAchievements.empty() || row.start.summonsFocus || row.start.engageAfterGossip)
                return "an aggro, teleport or object start takes no NPC, option chain, clicker achievement, "
                       "summoned focus or engage after the gossip";
            if (row.start.IsObject())
            {
                if (row.start.point.IsSet() || !row.start.engageEntries.empty())
                    return "an object start takes no teleport point or engage entries";
            }
            else if (row.start.IsTeleport())
            {
                if (!row.start.point.IsSet())
                    return "a teleport start names no point";
                if (!row.start.engageEntries.empty())
                    return "a teleport start engages nothing";
                if (std::abs(row.start.point.x - row.x) < 1.0f && std::abs(row.start.point.y - row.y) < 1.0f &&
                    std::abs(row.start.point.z - row.z) < 1.0f)
                    return "a teleport start's point is the drop point";
            }
            else
            {
                if (row.start.point.IsSet())
                    return "an aggro start takes no teleport point";
                std::set<std::uint32_t> engaged;
                for (std::uint32_t entry : row.start.engageEntries)
                {
                    if (entry == 0)
                        return "engage entry 0";
                    if (!engaged.insert(entry).second)
                        return "duplicate engage entry " + std::to_string(entry);
                }
            }
        }
        return "";
    }

    char const* StartStepName(StartStep const& s)
    {
        switch (s.kind)
        {
            case StartStep::Kind::Gossip:
                return "gossip";
            case StartStep::Kind::Teleport:
                return "teleport";
            case StartStep::Kind::Object:
                return "object";
            case StartStep::Kind::Aggro:
                break;
        }
        return "aggro";
    }

    std::string DescribeWrite(InstanceWrite const& w)
    {
        return std::string(w.kind == InstanceWrite::Kind::Persistent ? "persistent(" : "setData(") +
               std::to_string(w.id) + "," + std::to_string(w.value) + ")";
    }

    std::string ScenarioSidecarFields(Row const& row)
    {
        if (!IsScenario(row))
            return "";
        using DcTestRunRecord::EscapeJson;
        std::ostringstream s;
        s << ",\"scenario\":true,\"scenarioOf\":\"" << EscapeJson(row.scenarioOf)
          << "\",\"focus\":[";
        for (std::size_t i = 0; i < row.focusEntries.size(); ++i)
            s << (i ? "," : "") << row.focusEntries[i];
        s << "],\"success\":\"" << EscapeJson(DescribePredicate(row.success)) << '"'
          << ",\"successGraceS\":" << row.successGraceS
          << ",\"overallTimeoutS\":" << row.overallTimeoutS
          << ",\"noProgressS\":" << row.noProgressS;
        return s.str();
    }

    std::uint32_t ExpansionOf(Row const& row)
    {
        MapEntry const* mapEntry = sMapStore.LookupEntry(row.mapId);
        return mapEntry ? mapEntry->Expansion() : 0u;
    }

    std::uint32_t MaxPlayers(Row const& row, std::uint32_t difficulty)
    {
        if (MapDifficulty const* diff = GetMapDifficultyData(row.mapId, Difficulty(difficulty)))
            if (diff->maxPlayers)
                return diff->maxPlayers;
        MapEntry const* mapEntry = sMapStore.LookupEntry(row.mapId);
        return mapEntry ? mapEntry->maxPlayers : 0u;
    }

    std::array<bool, 4> RaidDifficultiesOf(Row const& row)
    {
        std::array<bool, 4> out{};
        MapEntry const* mapEntry = sMapStore.LookupEntry(row.mapId);
        if (!mapEntry || !mapEntry->IsRaid())
            return out;
        for (std::size_t d = 0; d < out.size(); ++d)
            out[d] = GetMapDifficultyData(row.mapId, Difficulty(d)) != nullptr;
        return out;
    }

    DcTestDifficulty::Resolved ResolveDifficulty(Row const& row, bool heroic,
                                                 std::optional<DcTestDifficulty::Raid> raidDiff)
    {
        MapEntry const* mapEntry = sMapStore.LookupEntry(row.mapId);
        return DcTestDifficulty::Resolve(row.token, mapEntry && mapEntry->IsRaid(), row.heroicLevel != 0,
                                         heroic, raidDiff, RaidDifficultiesOf(row));
    }

    std::vector<std::uint32_t> RaidSizePresets(std::uint32_t cap)
    {
        std::vector<std::uint32_t> out;
        for (std::uint32_t preset : {10u, 25u})
            if (SizeFits(preset, cap))
                out.push_back(preset);
        return out;
    }

    std::uint32_t RaidSizeMax(std::uint32_t cap)
    {
        auto const hardMax = static_cast<std::uint32_t>(DcTestComp::kMaxPartySize);
        return cap == 0 ? hardMax : std::min(cap, hardMax);
    }

    void WriteSidecar()
    {
        char const* path = "dc_test_dungeons.json";
        if (char const* env = std::getenv("DC_TEST_DUNGEONS_FILE"))
            if (env[0])
                path = env;

        using DcTestRunRecord::EscapeJson;

        // The ilvl ladder the dashboard's start form offers, per row and per
        // difficulty (heroic runs at a different level, so a TBC row's two
        // ladders differ). Emitted here rather than computed in the dashboard so
        // the two can't drift: this file IS the catalogue.
        auto appendLadder = [](std::ostringstream& out, std::uint32_t mapId, std::uint32_t level)
        {
            out << '[';
            bool firstChoice = true;
            for (DcTestGearTiers::Choice const& choice : DcTestGearTiers::Ladder(mapId, level))
            {
                if (!firstChoice)
                    out << ',';
                firstChoice = false;
                out << "{\"ilvl\":" << choice.ilvl << ",\"label\":\"" << EscapeJson(choice.label)
                    << "\"}";
            }
            out << ']';
        };

        std::ostringstream s;
        s << "{\"limits\":{\"maxConcurrent\":"
          << DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.MaxConcurrent")
          << ",\"maxPlans\":"
          << DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.MaxPlans")
          << ",\"planMaxTotal\":"
          << DcSettings::GetUInt(ObjectGuid::Empty, "TestRun.Plan.MaxTotal")
          // Feature flag: this server takes `.dc test plan start pool=…`,
          // edit, pause and resume (the Test Deck's Continuous page).
          << ",\"planPool\":true}";

        // What a run gets when it asks for nothing. Read once at startup like
        // the rest of this file, so it is a label for the form's "server
        // default" entry, not an authority — the worldserver resolves the real
        // values when the run starts.
        s << ",\"gearDefaults\":{\"ilvl\":"
          << (DC_PB_CONFIG(AutoGearScoreLimit, autoGearScoreLimit) > 0 ? DC_PB_CONFIG(AutoGearScoreLimit, autoGearScoreLimit) : 0)
          << ",\"quality\":"
          << (DC_PB_CONFIG(AutoGearQualityLimit, autoGearQualityLimit) > 0 ? DC_PB_CONFIG(AutoGearQualityLimit, autoGearQualityLimit)
                                                          : 3)
          << "},\"qualities\":[";
        for (std::uint32_t q = 1; q <= 5; ++q)
            s << (q > 1 ? "," : "") << "{\"v\":" << q << ",\"label\":\""
              << DcTestGearTiers::QualityName(q) << "\"}";
        // Retired tokens -> their replacements, so the Deck and streamcast can
        // normalise stored tokens (soak pools, queued requests) instead of
        // rejecting them.
        s << "],\"aliases\":{";
        for (std::size_t i = 0; i < Aliases().size(); ++i)
            s << (i ? "," : "") << '"' << EscapeJson(Aliases()[i].from) << "\":\""
              << EscapeJson(Aliases()[i].to) << '"';
        s << "},\"dungeons\":[";
        bool first = true;
        for (Row const& row : All())
        {
            if (!first)
                s << ',';
            first = false;
            s << "{\"token\":\"" << EscapeJson(row.token) << '"'
              << ",\"name\":\"" << EscapeJson(row.name) << '"'
              << ",\"mapId\":" << row.mapId
              << ",\"expansion\":" << ExpansionOf(row)
              << ",\"level\":" << row.recommendedLevel
              << ",\"heroicLevel\":" << row.heroicLevel
              << ",\"wing\":\"" << EscapeJson(row.wing) << '"'
              // Scenario rows: the Deck shelves them under the parent dungeon,
              // locks the size to the parent's default and hides heroic.
              << ScenarioSidecarFields(row);
            // RAID rows (raid-support Plan D): tell the dashboard's launch
            // form to offer the size control, with the module's own bounds so
            // the two can't drift. The upper bound and presets are capped by
            // the map's own player limit (Karazhan: 10, no 25 preset).
            // defaultSize 10 mirrors the plan's iteration-speed choice; the
            // worldserver still validates.
            if (MapEntry const* mapEntry = sMapStore.LookupEntry(row.mapId);
                mapEntry && mapEntry->IsRaid())
            {
                std::uint32_t const cap = MaxPlayers(row);
                s << ",\"raid\":true"
                  << ",\"sizeMin\":" << DcTestComp::kMinPartySize
                  << ",\"sizeMax\":" << RaidSizeMax(cap) << ",\"sizePresets\":[";
                bool firstPreset = true;
                for (std::uint32_t preset : RaidSizePresets(cap))
                {
                    s << (firstPreset ? "" : ",") << preset;
                    firstPreset = false;
                }
                s << "],\"defaultSize\":" << std::min(kRaidDefaultSize, RaidSizeMax(cap));
                // The diff= tokens this map takes; sizeMax above is difficulty 0's.
                s << ",\"difficulties\":[";
                std::array<bool, 4> const offered = RaidDifficultiesOf(row);
                bool firstDiff = true;
                for (DcTestDifficulty::Raid d : {DcTestDifficulty::Raid::Normal10, DcTestDifficulty::Raid::Heroic10,
                                                 DcTestDifficulty::Raid::Normal25, DcTestDifficulty::Raid::Heroic25})
                    if (offered[DcTestDifficulty::Value(d)])
                    {
                        s << (firstDiff ? "" : ",") << '"' << DcTestDifficulty::Token(d) << '"';
                        firstDiff = false;
                    }
                s << ']';
            }
            s << ",\"gear\":";
            appendLadder(s, row.mapId, row.recommendedLevel);
            if (row.heroicLevel)
            {
                s << ",\"gearHeroic\":";
                appendLadder(s, row.mapId, row.heroicLevel);
            }
            s << '}';
        }
        s << "]}";

        std::ofstream f(path, std::ios::out | std::ios::trunc);
        if (!f.is_open())
            return;
        f << s.str() << '\n';
    }
}
