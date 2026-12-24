/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license, you may redistribute it
 * and/or modify it under version 3 of the License, or (at your option), any later version.
 */

#ifndef _PLAYERBOT_DCTESTDUNGEONREGISTRY_H
#define _PLAYERBOT_DCTESTDUNGEONREGISTRY_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "TestRun/DcRosterPick.h"
#include "TestRun/DcTestDifficulty.h"

// Hand-authored catalogue of the dungeons the `.dc test` harness can run:
// every map with a curated clear definition (roster patch / event file), one
// row per *enterable unit*. Split-wing maps whose wings are physically
// isolated (Dire Maul, Scarlet Monastery, Blackrock Spire, Blackrock Depths) get
// one row per wing, so each wing has its own token and entrance. On DM/SM the wing
// a run covers is decided by where the party stands; on Blackrock Spire,
// Blackrock Depths and Maraudon the row's token IS the run wing
// (DungeonWing::token, latched by the harness). Maraudon also keeps its
// whole-dungeon row, `maraudon`, whose wing lists every boss.
//
// Entrance coordinates are the world-DB areatrigger_teleport targets (the
// point just inside the instance portal) — safely on the navmesh, where a
// walked-in party would stand. Static vanilla/TBC data, so it lives in code
// like the module's other registries (wings, room-aggro, routes).

namespace DcTestDungeonRegistry
{
    // A SCENARIO row's own success condition (Karazhan chess plan, T1). Plain
    // data, so this catalogue — and src/TestRun as a whole — stays free of
    // content code: the harness evaluates it against the instance each monitor
    // tick, and nothing here knows what DATA id 9 means on map 532.
    //
    //   None                -> no predicate: DC's own all-cleared is the only
    //                          success (every full-dungeon row, and a scenario
    //                          whose focus boss is a plain kill).
    //   InstanceDataEquals  -> InstanceScript::GetData(dataId) == value, e.g.
    //                          Karazhan's DATA_CHESS_EVENT (8) reading DONE (3).
    //   BossStateEquals     -> InstanceScript::GetBossState(dataId) == value, e.g.
    //                          Trial of the Crusader's boss 0 reading DONE.
    //   FocusSpawnsDead     -> every spawn in the row's focusSpawns has died.
    struct SuccessPredicate
    {
        enum class Kind : std::uint8_t
        {
            None,
            InstanceDataEquals,
            BossStateEquals,
            FocusSpawnsDead
        };

        Kind kind = Kind::None;
        std::uint32_t dataId = 0;  // the boss id for BossStateEquals
        std::uint32_t value = 0;

        bool IsSet() const { return kind != Kind::None; }
    };

    // EncounterState values, spelled here so the catalogue needs no core header
    inline constexpr std::uint32_t kEncounterNotStarted = 0;
    inline constexpr std::uint32_t kEncounterDone = 3;
    inline constexpr std::uint32_t kEncounterSpecial = 4;
    inline constexpr std::uint32_t kEncounterToBeDecided = 5;

    // Row-literal spelling: `InstanceDataEquals(9, 3)`.
    constexpr SuccessPredicate InstanceDataEquals(std::uint32_t dataId, std::uint32_t value)
    {
        return SuccessPredicate{SuccessPredicate::Kind::InstanceDataEquals, dataId, value};
    }

    // Row-literal spelling: `BossStateEquals(0, kEncounterDone)`. Boss id 0 is a real one.
    constexpr SuccessPredicate BossStateEquals(std::uint32_t bossId, std::uint32_t state)
    {
        return SuccessPredicate{SuccessPredicate::Kind::BossStateEquals, bossId, state};
    }

    constexpr SuccessPredicate FocusSpawnsDead()
    {
        return SuccessPredicate{SuccessPredicate::Kind::FocusSpawnsDead, 0, 1};
    }

    // the harness feeds PredicateHolds GetBossState(dataId) for ReadsBossState, 1 or 0 for
    // ReadsFocusSpawns, else GetData(dataId)
    inline bool ReadsBossState(SuccessPredicate const& p)
    {
        return p.kind == SuccessPredicate::Kind::BossStateEquals;
    }

    inline bool ReadsFocusSpawns(SuccessPredicate const& p)
    {
        return p.kind == SuccessPredicate::Kind::FocusSpawnsDead;
    }

    // Whether the predicate holds for the value the harness read off the live
    // instance (see ReadsBossState). Pure so the kernel's half of the contract is
    // pinned in gtest; an unset predicate never holds — it means "wait for
    // all-cleared", not "already done".
    inline bool PredicateHolds(SuccessPredicate const& p, std::uint32_t observed)
    {
        switch (p.kind)
        {
            case SuccessPredicate::Kind::InstanceDataEquals:
            case SuccessPredicate::Kind::BossStateEquals:
            case SuccessPredicate::Kind::FocusSpawnsDead:
                return observed == p.value;
            case SuccessPredicate::Kind::None:
                break;
        }
        return false;
    }

    // Is the row's success the focus kill? Only a boss reaching DONE or a row's
    // focusSpawns all dead is, and only such rows re-pull: DC is held through every
    // re-pulled fight, so its own all-cleared never fires there. An event's state
    // (chess) is not a kill.
    inline bool SuccessIsKill(SuccessPredicate const& p)
    {
        return ReadsFocusSpawns(p) || (ReadsBossState(p) && p.value == kEncounterDone);
    }

    // Stable token for logs / the record ("instanceData(8)==3"); "" when unset.
    std::string DescribePredicate(SuccessPredicate const& p);

    // optionId is gossip_menu_option.OptionID on a DB menu, not the option's position,
    // and the position on a scripted pick, whose C++ menu sets no id to match.
    struct GossipPick
    {
        std::uint32_t menuId = 0;
        std::uint32_t optionId = 0;
        bool scripted = false;
    };

    inline constexpr GossipPick ScriptedPick(std::uint32_t position)
    {
        return GossipPick{0, position, true};
    }

    // A point in the row's map, for a start that moves the raid.
    struct StartPoint
    {
        float x = 0.f, y = 0.f, z = 0.f, o = 0.f;

        bool IsSet() const { return x != 0.f || y != 0.f || z != 0.f; }
    };

    // The line the members' vehicles are spread along, `from` to `to`, before an aggro start's engage.
    struct StagingLine
    {
        StartPoint from{};
        StartPoint to{};

        bool IsSet() const { return from.IsSet() || to.IsSet(); }
    };

    // How each pull of a re-pulled scenario starts. Aggro: DC engages the focus
    // boss, or the creatures of engageEntries when the encounter starts from
    // one of those; for a fight fought from vehicles it can first wait until
    // every member is seated and move their vehicles, riders and all, onto a
    // staging line. Gossip: the raid leader picks one option per menu from the
    // first of npcEntries that is up (an NPC whose entry differs per difficulty
    // lists each); the first chain whose opening pick is on offer runs, so a
    // first pull and a retry that show different options (Barrett Ramsey) are
    // two chains. Teleport: the raid is moved to `point`, the tank to
    // `tankPoint` when set, and the encounter starts by itself once someone
    // stands in its range (a boss whose start range is larger than the drop's
    // distance would pull during the refresh).
    // Object: the tank uses the first of objectEntries on the map, every pull,
    // with the key its lock asks for lent, for an encounter a button or console
    // starts and a wipe resets.
    struct StartStep
    {
        enum class Kind : std::uint8_t
        {
            Aggro,
            Gossip,
            Teleport,
            Object
        };

        Kind kind = Kind::Aggro;
        // aggro only: engaged instead of the focus, the first of them that is up
        std::vector<std::uint32_t> engageEntries{};
        // aggro only: the start also waits until every member sits in a vehicle
        bool seated = false;
        // aggro only, needs `seated`: each vehicle carrying a member is teleported onto the line
        // before the engage, in the order the vehicles stand along it
        StagingLine staging{};
        StartPoint boardAt{};
        // teleport only
        StartPoint point{};
        StartPoint tankPoint{};
        // object only: GameObject entries, so an object that differs per difficulty lists each
        std::vector<std::uint32_t> objectEntries{};
        // The start also waits until the focus is attackable (visible, no non-attackable, immune-to-players
        // or not-selectable flag): a summoned boss plays an intro that engaging breaks.
        bool attackableFocus = false;
        // Gossip only, for an intro that leaves the focus waiting for a player's pull: once every
        // living focus creature is attackable and none fights, the first focus entry up is set on
        // the tank, once per pull. DC stays held.
        bool engageAfterGossip = false;
        std::vector<std::uint32_t> npcEntries{};
        std::vector<std::vector<GossipPick>> chains{};
        // granted to the clicker before the gossip when it lacks them, for an
        // option gated on an achievement (Barrett's heroic first pull)
        std::vector<std::uint32_t> clickerAchievements{};
        // The start brings the focus in (script summons), so focus entries need
        // not be on the map's roster.
        bool summonsFocus = false;

        bool focusOnEnter = false;

        std::optional<std::uint32_t> transportData{};
        StartPoint transportBoardOffset{};
        std::uint32_t equipItem = 0;
        std::uint32_t equipItemWaitS = 0;

        bool IsGossip() const { return kind == Kind::Gossip; }
        bool BoardsTransport() const { return transportData.has_value(); }
        bool IsTeleport() const { return kind == Kind::Teleport; }
        bool IsObject() const { return kind == Kind::Object; }
    };

    // Row-literal spelling: `AggroStart({32882})` engages the Behemoth instead of the
    // focus, `AggroStart({}, true)` waits for an attackable focus.
    inline StartStep AggroStart(std::vector<std::uint32_t> engageEntries = {}, bool attackableFocus = false)
    {
        StartStep s;
        s.engageEntries = std::move(engageEntries);
        s.attackableFocus = attackableFocus;
        return s;
    }

    // Row-literal spelling: `StagedVehicleStart({175.0f, 38.4f, 409.8f, 0.0f}, {175.0f, -112.4f, 409.8f, 0.0f})`.
    inline StartStep StagedVehicleStart(StartPoint from, StartPoint to)
    {
        StartStep s;
        s.seated = true;
        s.staging = StagingLine{from, to};
        return s;
    }

    // Row-literal spelling: `TeleportStart(1896.0f, -25.0f, 330.0f, 0.0f)`.
    inline StartStep TeleportStart(float x, float y, float z, float o)
    {
        StartStep s;
        s.kind = StartStep::Kind::Teleport;
        s.point = StartPoint{x, y, z, o};
        return s;
    }

    // Row-literal spelling: `ObjectStart({194739})`.
    inline StartStep ObjectStart(std::vector<std::uint32_t> objectEntries)
    {
        StartStep s;
        s.kind = StartStep::Kind::Object;
        s.objectEntries = std::move(objectEntries);
        return s;
    }

    // Row-literal spelling: `GossipStart(34816, {{{10599, 0}, {10600, 0}},
    // {{10599, 1}, {10600, 1}}})`, or `GossipStart({34816, 35909}, ...)`.
    inline StartStep GossipStart(std::vector<std::uint32_t> npcEntries,
                                 std::vector<std::vector<GossipPick>> chains)
    {
        StartStep s;
        s.kind = StartStep::Kind::Gossip;
        s.npcEntries = std::move(npcEntries);
        s.chains = std::move(chains);
        return s;
    }

    inline StartStep GossipStart(std::uint32_t npcEntry,
                                 std::vector<std::vector<GossipPick>> chains)
    {
        return GossipStart(std::vector<std::uint32_t>{npcEntry}, std::move(chains));
    }

    // Row-literal spelling: `EngageAfterGossip(GossipStart(...))`.
    inline StartStep EngageAfterGossip(StartStep s)
    {
        s.engageAfterGossip = true;
        return s;
    }

    inline StartStep FocusOnEnter(StartStep s)
    {
        s.focusOnEnter = true;
        return s;
    }

    inline StartStep BoardTransport(StartStep s, std::uint32_t instanceDataId, StartPoint offsetOnTransport)
    {
        s.transportData = instanceDataId;
        s.transportBoardOffset = offsetOnTransport;
        return s;
    }

    inline StartStep EquipBeforeStart(StartStep s, std::uint32_t item, std::uint32_t waitS)
    {
        s.equipItem = item;
        s.equipItemWaitS = waitS;
        return s;
    }

    // "aggro" / "gossip" / "teleport" / "object", for logs and the run record.
    char const* StartStepName(StartStep const& s);

    // One write to the fresh instance's script before the first pull. Data: SetData(id, value),
    // the script's own handling runs. Persistent: StorePersistentData(id, value), the
    // slot the script keeps across saves.
    struct InstanceWrite
    {
        enum class Kind : std::uint8_t
        {
            Data,
            Persistent
        };

        Kind kind = Kind::Data;
        std::uint32_t id = 0;
        std::uint32_t value = 0;
    };

    // Row-literal spellings: `SetInstanceData(815, 0)`, `StorePersistent(0, 1)`.
    constexpr InstanceWrite SetInstanceData(std::uint32_t id, std::uint32_t value)
    {
        return InstanceWrite{InstanceWrite::Kind::Data, id, value};
    }

    constexpr InstanceWrite StorePersistent(std::uint32_t index, std::uint32_t value)
    {
        return InstanceWrite{InstanceWrite::Kind::Persistent, index, value};
    }

    // "setData(815,0)" / "persistent(0,1)", for logs.
    std::string DescribeWrite(InstanceWrite const& w);

    // One boss state set on the fresh instance before the first pull, for an encounter whose
    // later pulls start differently from its first one.
    struct BossStateWrite
    {
        std::uint32_t bossId = 0;
        std::uint32_t state = 0;
    };

    // Row-literal spelling: `BossStateTo(0, kEncounterSpecial)`.
    constexpr BossStateWrite BossStateTo(std::uint32_t bossId, std::uint32_t state)
    {
        return BossStateWrite{bossId, state};
    }

    struct FactionSpell
    {
        std::uint32_t alliance = 0;
        std::uint32_t horde = 0;

        bool IsSet() const { return alliance != 0 || horde != 0; }
        std::uint32_t For(bool isHorde) const { return isHorde ? horde : alliance; }
    };

    // A row's own DungeonClear.ClearRoomBeforeBoss for its runs; Default keeps
    // the conf value.
    enum class RoomClear : std::uint8_t
    {
        Default,
        Off,
        On
    };

    // overallTimeoutS of a raid boss row: several pulls of a long fight, resets included
    inline constexpr std::uint32_t kRaidScenarioOverallTimeoutS = 6 * 3600;

    struct Row
    {
        char const* token;        // command token: ".dc test start <token>"
        char const* name;         // human-readable dungeon (wing) name
        std::uint32_t mapId;
        float x, y, z, o;         // entrance teleport target
        std::uint32_t recommendedLevel;  // default bot level for the run
        char const* wing;         // wing label for split maps, "" otherwise
        // Default bot level for a HEROIC run, and the "heroic offered" flag in
        // one: 0 = no heroic mode for this row. TBC rows carry 70, WotLK rows
        // 80. Classic dungeons have no heroic mode at all, so they stay 0 and
        // this stays a trailing member — those rows need no edit
        // (value-initialized).
        std::uint32_t heroicLevel = 0;

        // --- SCENARIO fields (Karazhan chess plan, T1) ---------------------
        // Every one is optional and its default is today's behaviour, so the
        // full-dungeon rows above spell none of them. A scenario is a row that
        // drops the raid at an IN-MAP point (x,y,z,o above — already just a
        // teleport target), scopes the run to one objective, and passes on its
        // own predicate instead of (or ahead of) DC's all-cleared.
        //
        // Parent row's token ("kara"). Non-null marks the row as a scenario:
        // it must name an existing non-scenario row on the SAME map, it is
        // never returned by the numeric map lookup (".dc test start 532" still
        // means the whole of Karazhan), and it inherits no heroic mode.
        char const* scenarioOf = nullptr;

        // Roster entries the run is scoped to. At start the harness fills the
        // tank's DcKey::Skipped with every OTHER roster entry — the same set a
        // hand-typed `dc skip` builds — and counts only these in bossesTotal /
        // bossRoster. Each must be on the parent map's live roster, or the run
        // refuses at Starting. A scenario row without any names focusSpawns or starts
        // by gossip.
        std::vector<std::uint32_t> focusEntries{};

        // Optional success predicate, checked every monitor tick. Once it
        // holds the run gets `successGraceS` for the event to finish its tail
        // (the chest loot) — all-cleared inside the grace wins as usual; the
        // grace running out is a success too, recorded as successBy "grace",
        // with tailPending unless the success is a kill.
        SuccessPredicate success{};
        std::uint32_t successGraceS = 0;

        // Per-row overrides of DungeonClear.TestRun.OverallTimeoutS /
        // NoProgressS; 0 = the global value. A long scripted event (chess:
        // ~1800 / 300) wants its own watchdog budget without loosening every
        // other run's.
        std::uint32_t overallTimeoutS = 0;
        std::uint32_t noProgressS = 0;

        // InstanceScript boss ids set DONE on the fresh instance before the
        // start, in order, each running the script's own DONE handling like a
        // kill would (ToC's next-stage scene). The stale-instance check ignores
        // what they set.
        std::vector<std::uint32_t> preDone{};

        // read only by runs that re-pull (DcTestRepull::Applies, SuccessIsKill)
        StartStep start{};

        RoomClear clearRoomBeforeBoss = RoomClear::Default;

        // The party a `roster=<pool>` run fields, per party size, any row. A size with
        // none gets DcRosterPick::DefaultComp.
        std::vector<DcRosterPick::SizedComp> comps{};

        // Creature entries despawned once on the fresh instance before the first
        // pull: trash patrolling through the fight, which a run never clears.
        std::vector<std::uint32_t> preDespawn{};

        // A re-pulled row's first pull waits at least this long into its preparation,
        // for an instance scene that a preDone kill starts and that runs past the
        // usual settle. 0: no wait beyond it.
        std::uint32_t firstPullAfterS = 0;

        // Written to the instance script once on the fresh instance, in order, after preDone
        // and the despawn: state the encounter reads that only a player's earlier play sets.
        std::vector<InstanceWrite> preData{};

        // GameObject entries used once per run, before the first pull, by a member holding
        // the items the object's lock asks for (granted for the use and taken back). Whichever
        // entries exist on the map are used, so a console that differs per difficulty lists
        // both. Re-pulled rows only.
        std::vector<std::uint32_t> useObjects{};

        // Boss states set once on the fresh instance after preData, each off TO_BE_DECIDED first, then
        // every living focus creature evades once so its Reset() reads them. Re-pulled rows only.
        std::vector<BossStateWrite> preState{};
        // where that focus is moved and homed before its evade, for a boss whose later pulls start
        // from a home other than his spawn; needs preState
        StartPoint focusHome{};
        StartPoint enterAt{};
        std::vector<std::uint32_t> preKill{};
        bool replayEnter = false;
        FactionSpell heroicZoneBuff{};
        std::vector<std::uint32_t> focusSpawns{};
    };

    inline bool IsScenario(Row const& row) { return row.scenarioOf != nullptr; }

    // Row for a command argument: exact token match, or a numeric mapId when
    // that map has exactly one row (wing-split maps must be named by token —
    // a bare "429" cannot say which Dire Maul wing). nullptr when unknown.
    // Scenario rows are reachable by token only; the numeric fallback ignores
    // them, so a map with one dungeon row plus N scenarios stays unambiguous.
    Row const* Find(std::string const& tokenOrMapId);

    // Same lookup over an explicit table (gtest fixtures; Find() passes All()).
    // A retired token that has an alias (Aliases()) resolves to its target row.
    Row const* Find(std::string const& tokenOrMapId, std::vector<Row> const& rows);

    // Retired tokens that still resolve, so old commands, saved soak pools, test
    // plans and queued streamcast requests keep working: `brs` (Blackrock Spire
    // before the LBRS/UBRS split) -> `lbrs`, `brd` (Blackrock Depths before the
    // Detention Block/Upper City split) -> `brd-db`. Published in the sidecar as
    // "aliases" so the Test Deck and streamcast can normalise stored tokens.
    struct Alias
    {
        char const* from;
        char const* to;
    };
    std::vector<Alias> const& Aliases();

    // The alias target for `token`, or nullptr when it is not a retired token.
    char const* AliasTarget(std::string const& token);

    std::vector<Row> const& All();

    // Why a scenario row is malformed, or "" when it is fine (and for every
    // non-scenario row). Checks what is knowable without a live world: the
    // parent exists, is not itself a scenario and is on the same map; the focus
    // has no zero / duplicate entries and is empty only on a row with focusSpawns
    // or a gossip start whose success is the kill, with no knob that reads a focus;
    // focusSpawns has no zero / duplicate, stands in for the focus entries, needs
    // the dead-spawns success and the other way round, and takes a plain aggro
    // start; an instance-data predicate
    // names a data id; the grace only makes sense with a predicate; preDone has
    // no repeats; a gossip start names NPCs and well-formed chains (a scripted
    // pick names menu 0, any other pick a menu), and only on
    // a row whose success is the focus kill (the rows that re-pull); a clicker
    // achievement, a summoned focus or an engage after the gossip only on a
    // gossip start; preDespawn names no zero, repeated or focus entry; a
    // first-pull wait, useObjects, a teleport or object start, engage entries,
    // an attackable focus and a focus on enter only on a row that re-pulls;
    // a teleport start names a point other than the drop, an aggro start engages
    // no zero or repeated entry, an object start names objects with no zero or
    // repeat and only it names any; preData writes no data twice; preState sets
    // no boss twice, none preDone sets, and neither DONE nor TO_BE_DECIDED; a
    // focus home needs preState; preState, a seated start and a staging line
    // only on a row that re-pulls, the last two only on an aggro start, a
    // staging line needs the seated wait and two distinct ends, and a board
    // point needs the seated wait and stands off the drop; preKill names no
    // zero, repeated, despawned or focus entry and only on a row that re-pulls;
    // a replayed player-enter hook needs a pre-step before it; a transport board
    // names its transport and an offset on it, an equipped-item wait an item and
    // a cap, both only on a row that re-pulls; on any row,
    // each comp fits its size and no size has two of one mode, and a heroic zone buff
    // names a spell for both factions.
    // `rosterEntries`, when given, is the parent map's roster, and every focus
    // entry must be on it, or at least one when the start summons the focus —
    // the harness passes the live roster at Starting, gtests a fixture.
    std::string ValidateScenario(Row const& row, std::vector<Row> const& rows,
                                 std::vector<std::uint32_t> const* rosterEntries = nullptr);

    // The scenario fragment of a row's sidecar object — `,"scenario":true,
    // "scenarioOf":"kara","focus":[22520],...` — or "" for a plain row. Split
    // out of WriteSidecar so the shape the Test Deck parses is gtest-pinned.
    std::string ScenarioSidecarFields(Row const& row);

    // Map.dbc's own expansion id for a row's map: 0 classic, 1 TBC, 2 WotLK.
    // Read from the DBC rather than carried as a hand-typed column, so the
    // catalogue cannot drift from the client build the server actually loaded
    // — and a row added to the wrong section of the table still reports the
    // truth. 0 for a map the store does not know.
    inline constexpr std::uint32_t kExpansionWrath = 2;
    std::uint32_t ExpansionOf(Row const& row);

    // The player cap of the instance a run enters at `difficulty` (the core
    // Difficulty value: DcTestDifficulty::Resolved::value): MapDifficulty.dbc's
    // maxPlayers, falling back to Map.dbc's, exactly as InstanceMap::
    // GetMaxPlayers resolves it. The core refuses entry past it
    // (CANNOT_ENTER_MAX_PLAYERS), so a bigger run strands the overflow at the
    // door. Karazhan is 10, Gruul 25, Molten Core 40, Ulduar 10 or 25. 0 when
    // the stores do not know the map (unit tests): no cap.
    std::uint32_t MaxPlayers(Row const& row, std::uint32_t difficulty = 0);

    // Which raid difficulties (indexed by DcTestDifficulty::Raid) the row's map
    // has a MapDifficulty row for. All false off a raid map.
    std::array<bool, 4> RaidDifficultiesOf(Row const& row);

    // DcTestDifficulty::Resolve fed from the stores: the gate every start
    // (run, roster, plan entry) puts `heroic` / `diff=` through.
    DcTestDifficulty::Resolved ResolveDifficulty(Row const& row, bool heroic,
                                                 std::optional<DcTestDifficulty::Raid> raidDiff);

    // Whether a run of `size` members fits a map capped at `cap` (0 = no cap).
    inline bool SizeFits(std::size_t size, std::uint32_t cap)
    {
        return cap == 0 || size <= cap;
    }

    // Size a raid row launches at when nobody asked for one (the launch form's
    // defaultSize, and every raid entry of a `pool=` plan) — 10 for iteration
    // speed; RaidSizeMax still caps it by the map. A run that names diff= fills
    // that difficulty instead (DcTestDifficulty::DefaultSize).
    inline constexpr std::uint32_t kRaidDefaultSize = 10;

    // The launch form's raid-size presets (10/25) that fit `cap`, and the
    // form's upper bound: min(kMaxPartySize, cap) — kept pure so the sidecar
    // shape is testable without DBC stores.
    std::vector<std::uint32_t> RaidSizePresets(std::uint32_t cap);
    std::uint32_t RaidSizeMax(std::uint32_t cap);

    // Dump the catalogue (plus the test-run caps the dashboard's start form
    // needs) to dc_test_dungeons.json in the worldserver cwd — the same
    // sidecar pattern as the live/record files (env override
    // DC_TEST_DUNGEONS_FILE). Written once at the first world tick; the
    // dashboard serves it via /api/testdungeons.
    void WriteSidecar();
}

#endif  // _PLAYERBOT_DCTESTDUNGEONREGISTRY_H
