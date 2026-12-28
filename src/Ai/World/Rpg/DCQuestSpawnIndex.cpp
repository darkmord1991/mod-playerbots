/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCQuestSpawnIndex.h"
#include "DCQuestTalk.h"
#include "DCSpawnEntries.h"

#include <algorithm>
#include <array>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "ConditionMgr.h"
#include "DBCStores.h"
#include "DCQuestPhaseElsewhere.h"
#include "DatabaseEnv.h"
#include "GameEventMgr.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "PlayerbotAIConfig.h"
#include "QueryResult.h"
#include "QuestDef.h"
#include "SmartScriptMgr.h"
#include "StringFormat.h"

namespace
{
// A spawn and the phases it is in (CreatureData / GameObjectData::phaseMask).
struct Spawn
{
    WorldPosition pos;
    uint32 phaseMask;
};

using SpawnList = std::vector<Spawn>;
using SpawnPositions = std::unordered_map<uint32, SpawnList>;  // entry -> spawns

// The rule of the header: phase 1, or a phase the bot is in.
bool IsInSight(Spawn const& spawn, uint32 phaseMask) { return (spawn.phaseMask & (phaseMask | PHASEMASK_NORMAL)) != 0; }

std::vector<WorldPosition> InSight(SpawnList const& spawns, uint32 phaseMask)
{
    std::vector<WorldPosition> positions;
    positions.reserve(spawns.size());
    for (Spawn const& spawn : spawns)
        if (IsInSight(spawn, phaseMask))
            positions.push_back(spawn.pos);

    return positions;
}

// Quest items each indexed map can give: the loot, skinning and pickpocket tables of its creature spawns and the
// loot of its chests and fishing holes, one reference level deep. ItemSources holds the items, ItemDroppers the
// creature (false) or gameobject (true) entries giving each. Written by Init() before the index is built; no entry
// for a map means the item rule is off there.
std::unordered_map<uint32, std::unordered_set<uint32>> ItemSources;
std::unordered_map<uint32, std::unordered_map<uint32, std::vector<std::pair<bool, uint32>>>> ItemDroppers;

// Quest item -> the gathering skill that is its only source. Written by Init(), read-only afterwards.
std::unordered_map<uint32, uint32> GatheredItems;

// A creature that carries the item this often (in percent) is a source of its own.
constexpr float GATHERED_ITEM_MAX_DROP_CHANCE = 10.0f;

// The items some quest asks for, one column named Item.
std::string QuestItemQuery()
{
    std::string items;
    for (uint32 i = 1; i <= QUEST_ITEM_OBJECTIVES_COUNT; ++i)
        items += Acore::StringFormat("{}SELECT RequiredItemId{} AS Item FROM quest_template WHERE RequiredItemId{} > 0",
                                     items.empty() ? "" : " UNION ", i, i);
    return items;
}

// Rows of (item, creature entry) for the quest items the creatures spawned on the map give. Filtered here and per
// entry, not per spawn: unfiltered, the DC continents returned ~400k rows each (2.5 s per map at startup).
std::string CreatureItemQuery(uint32 mapId)
{
    std::string sql = Acore::StringFormat("WITH q AS ({}), c AS (SELECT DISTINCT id FROM creature WHERE map = {}) ",
                                          QuestItemQuery(), mapId);
    bool first = true;

    std::pair<char const*, char const*> const creatureLoot[] = {{"creature_loot_template", "lootid"},
                                                                {"skinning_loot_template", "skinloot"},
                                                                {"pickpocketing_loot_template", "pickpocketloot"}};
    for (auto const& [table, column] : creatureLoot)
    {
        sql += Acore::StringFormat(
            "{}SELECT l.Item, t.entry FROM c JOIN creature_template t ON t.entry = c.id JOIN {} l ON l.Entry = t.{} "
            "JOIN q ON q.Item = l.Item WHERE t.{} > 0 AND l.Reference = 0 "
            "UNION SELECT r.Item, t.entry FROM c JOIN creature_template t ON t.entry = c.id "
            "JOIN {} l ON l.Entry = t.{} AND l.Reference > 0 JOIN reference_loot_template r ON r.Entry = l.Reference "
            "JOIN q ON q.Item = r.Item WHERE t.{} > 0",
            first ? "" : " UNION ", table, column, column, table, column, column);
        first = false;
    }
    return sql;
}

// Rows of (item, gameobject entry) for the chests (type 3) and fishing holes (type 25, loot id in data1 for both)
// spawned on the map.
std::string GameObjectItemQuery(uint32 mapId)
{
    return Acore::StringFormat(
        "SELECT l.Item, t.entry FROM gameobject g JOIN gameobject_template t ON t.entry = g.id "
        "JOIN gameobject_loot_template l ON l.Entry = t.Data1 "
        "WHERE g.map = {} AND t.type IN (3, 25) AND t.Data1 > 0 AND l.Reference = 0 "
        "UNION SELECT r.Item, t.entry FROM gameobject g "
        "JOIN gameobject_template t ON t.entry = g.id "
        "JOIN gameobject_loot_template l ON l.Entry = t.Data1 AND l.Reference > 0 "
        "JOIN reference_loot_template r ON r.Entry = l.Reference "
        "WHERE g.map = {} AND t.type IN (3, 25) AND t.Data1 > 0",
        mapId, mapId);
}

// Rows of (item, creature entry) over every creature template: loot, skinning and pickpocket, one reference level
// deep, for the items some quest asks for.
std::string AllCreatureQuestItemQuery()
{
    std::string const items = QuestItemQuery();
    std::string sql;
    std::pair<char const*, char const*> const creatureLoot[] = {{"creature_loot_template", "lootid"},
                                                                {"skinning_loot_template", "skinloot"},
                                                                {"pickpocketing_loot_template", "pickpocketloot"}};
    for (auto const& [table, column] : creatureLoot)
    {
        sql += Acore::StringFormat(
            "{}SELECT l.Item, t.entry FROM creature_template t JOIN {} l ON l.Entry = t.{} "
            "JOIN ({}) q ON q.Item = l.Item WHERE t.{} > 0 AND l.Reference = 0 "
            "UNION SELECT r.Item, t.entry FROM creature_template t JOIN {} l ON l.Entry = t.{} AND l.Reference > 0 "
            "JOIN reference_loot_template r ON r.Entry = l.Reference JOIN ({}) q ON q.Item = r.Item WHERE t.{} > 0",
            sql.empty() ? "" : " UNION ", table, column, items, column, table, column, items, column);
    }
    return sql;
}

// Rows of (item, gameobject entry) over every chest (type 3) and fishing hole (type 25) template.
std::string AllGameObjectItemQuery()
{
    return "SELECT l.Item, t.entry FROM gameobject_template t JOIN gameobject_loot_template l ON l.Entry = t.Data1 "
           "WHERE t.type IN (3, 25) AND t.Data1 > 0 AND l.Reference = 0 "
           "UNION SELECT r.Item, t.entry FROM gameobject_template t "
           "JOIN gameobject_loot_template l ON l.Entry = t.Data1 AND l.Reference > 0 "
           "JOIN reference_loot_template r ON r.Entry = l.Reference WHERE t.type IN (3, 25) AND t.Data1 > 0";
}

void LoadGatheredItems()
{
    // sql-ok: every value is a constant of this file or the core
    QueryResult result = WorldDatabase.Query(
        "SELECT t.entry, t.subclass FROM ({}) q JOIN item_template t ON t.entry = q.Item "
        "WHERE t.class = {} AND t.subclass IN ({}, {}, {}) AND t.entry NOT IN "
        "(SELECT Item FROM creature_loot_template WHERE Reference = 0 AND Chance >= {})",
        QuestItemQuery(), uint32(ITEM_CLASS_TRADE_GOODS), uint32(ITEM_SUBCLASS_LEATHER),
        uint32(ITEM_SUBCLASS_METAL_STONE), uint32(ITEM_SUBCLASS_HERB), GATHERED_ITEM_MAX_DROP_CHANCE);
    if (!result)
        return;

    do
    {
        uint32 skill = SKILL_HERBALISM;
        switch ((*result)[1].Get<uint8>())
        {
            case ITEM_SUBCLASS_LEATHER:
                skill = SKILL_SKINNING;
                break;
            case ITEM_SUBCLASS_METAL_STONE:
                skill = SKILL_MINING;
                break;
            default:
                break;
        }
        GatheredItems.emplace((*result)[0].Get<uint32>(), skill);
    } while (result->NextRow());

    LOG_INFO("playerbots", "Quest items only a gathering profession gives: {}", GatheredItems.size());
}

// The quest is filed under a zone of another map: a battleground, dungeon, raid or a city of another continent.
// The map the copy was made from (Playerbots.DCLevelAreas.QuestPoiMapAlias) counts as this map.
bool IsSortedToAnotherMap(Quest const* quest, uint32 mapId, uint32 stockMapId)
{
    int32 const sort = quest->GetZoneOrSort();
    if (sort <= 0)
        return false;

    AreaTableEntry const* area = sAreaTableStore.LookupEntry(static_cast<uint32>(sort));
    return area && area->mapid != mapId && area->mapid != stockMapId;
}

// The item objectives (one bit per objective index) whose item the quest does not hand out and nothing on the map
// gives. On 750/751 every such quest bots took in the 2026-11-10 runs (28 of them) was never finished: crafted items,
// items from dungeons, raids or battlegrounds, or items made by using a quest item.
uint32 GetUnobtainableItems(Quest const* quest, std::unordered_set<uint32> const& mapItems)
{
    uint32 objectives = 0;
    for (uint32 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
    {
        uint32 const item = quest->RequiredItemId[i];
        if (!item || !quest->RequiredItemCount[i] || mapItems.count(item) || item == quest->GetSrcItemId())
            continue;

        if (std::find(std::begin(quest->ItemDrop), std::end(quest->ItemDrop), item) == std::end(quest->ItemDrop))
            objectives |= 1u << (QUEST_OBJECTIVES_COUNT + i);
    }

    return objectives;
}

// The objectives (one bit per objective index) the quest has a map point for, on the map or on the one it was copied
// from.
uint32 GetObjectivesWithPoint(uint32 questId, uint32 mapId, uint32 stockMapId)
{
    QuestPOIVector const* points = sObjectMgr->GetQuestPOIVector(questId);
    if (!points)
        return 0;

    uint32 objectives = 0;
    for (QuestPOI const& point : *points)
        if ((point.MapId == mapId || point.MapId == stockMapId) && !point.points.empty() &&
            point.ObjectiveIndex >= 0 && point.ObjectiveIndex < DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX)
            objectives |= 1u << point.ObjectiveIndex;

    return objectives;
}

// The kinds of quest whose objectives may be credited at their map point, see DCQuestSpawnIndex::IsPointGoal.
bool MayCreditAtPoint(Quest const* quest)
{
    return !quest->IsDailyOrWeekly() && !quest->IsMonthly() && !quest->IsRepeatable() && !quest->IsSeasonal() &&
           !quest->GetType() && quest->GetSuggestedPlayers() < 2;
}

// The player factions of both teams (each team's first race), index TeamId.
std::array<FactionTemplateEntry const*, 2> GetTeamFactions()
{
    std::array<FactionTemplateEntry const*, 2> factions{};
    for (TeamId const team : {TEAM_ALLIANCE, TEAM_HORDE})
        if (ChrRacesEntry const* race = sChrRacesStore.LookupEntry(team == TEAM_ALLIANCE ? RACE_HUMAN : RACE_ORC))
            factions[team] = sFactionTemplateStore.LookupEntry(race->FactionID);

    return factions;
}

// The level of a creature that a player of this faction has to fight for a quest, 0 for one that is friendly, cannot
// be attacked or is there to be talked to. The rules of NewRpgHelpers::GetHighestKillTargetLevel.
uint8 GetLevelToFight(uint32 entry, FactionTemplateEntry const* playerFaction)
{
    CreatureTemplate const* creature = sObjectMgr->GetCreatureTemplate(entry);
    if (!creature || (creature->flags_extra & CREATURE_FLAG_EXTRA_TRIGGER) ||
        (creature->unit_flags & (UNIT_FLAG_NON_ATTACKABLE | UNIT_FLAG_NOT_SELECTABLE | UNIT_FLAG_IMMUNE_TO_PC)))
        return 0;

    FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(creature->faction);
    if (!faction || !playerFaction || faction->IsFriendlyTo(*playerFaction))
        return 0;

    if (creature->npcflag && !faction->IsHostileTo(*playerFaction))
        return 0;

    return creature->minlevel;
}

// The lowest level among the creatures, 0 as soon as one of them needs no fight.
uint8 GetLowestLevelToFight(std::vector<uint32> const& entries, FactionTemplateEntry const* playerFaction)
{
    uint8 lowest = 0;
    for (uint32 entry : entries)
    {
        uint8 const level = GetLevelToFight(entry, playerFaction);
        if (!level)
            return 0;

        if (!lowest || level < lowest)
            lowest = level;
    }
    return lowest;
}

struct QuestSpawns
{
    bool playable{true};
    uint32 pointGoals{0};  // one bit per objective index, see DCQuestSpawnIndex::IsPointGoal
    // [team][objective index], see DCQuestSpawnIndex::GetFightLevel; 0 = no fight needed
    std::array<std::array<uint8, DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX>, 2> fightLevels{};
    SpawnList enders;
    std::array<SpawnList, QUEST_OBJECTIVES_COUNT> objectives;
};

struct Index
{
    std::unordered_map<uint32, std::unordered_map<uint32, QuestSpawns>> byMap;
    // map -> quest item -> spawns of the creatures and objects on the map that give it
    std::unordered_map<uint32, std::unordered_map<uint32, SpawnList>> itemPositionsByMap;

    void Build();
    void BuildMap(uint32 mapId);
};

std::vector<DCQuestSpawnIndex::QuestTrigger> const NoTriggers{};

// Every map: where the targets of kill, object and item objectives stand, and the area triggers that give
// objectives.
struct ObjectiveSpawns
{
    SpawnPositions creatures;    // entry -> spawns, for the entries some objective needs
    SpawnPositions gameObjects;  // likewise
    std::unordered_map<uint32, std::vector<uint32>> creditedBy;                    // kill credit -> creatures
    std::unordered_map<uint32, std::vector<std::pair<bool, uint32>>> itemSources;  // item -> (is object, entry)
    std::unordered_map<uint32, std::vector<DCQuestSpawnIndex::QuestTrigger>> questTriggers;  // quest -> triggers
};

// A SmartAI condition a bot in the open world may never meet.
bool IsClosedCondition(ConditionTypes type)
{
    return type == CONDITION_INSTANCE_INFO || type == CONDITION_MAPID || type == CONDITION_PHASEMASK;
}

// The SmartAI event, or an event linking to it, runs only for an invoker holding an aura (CONDITION_AURA on target 0,
// the invoker). Such buffs come from quest items bots do not use (Triangulation Point One/Two).
bool NeedsInvokerAura(SmartAIEventList const& events, SmartScriptHolder const& e)
{
    uint32 eventId = e.event_id;
    for (size_t step = 0; step <= events.size(); ++step)
    {
        for (Condition const* condition :
             sConditionMgr->GetConditionsForSmartEvent(e.entryOrGuid, eventId, SMART_SCRIPT_TYPE_AREATRIGGER))
            if (condition->ConditionType == CONDITION_AURA && !condition->ConditionTarget &&
                !condition->NegativeCondition)
                return true;

        // link 0 means no link, so nothing links to event 0
        if (!eventId)
            return false;

        auto const linksHere = [eventId](SmartScriptHolder const& other) { return other.link == eventId; };
        auto const parent = std::find_if(events.begin(), events.end(), linksHere);
        if (parent == events.end())
            return false;

        eventId = parent->event_id;
    }

    return false;
}

// An area trigger that gives a quest objective, as found before the filters.
struct FoundTrigger
{
    uint32 questId;
    DCQuestSpawnIndex::QuestTrigger trigger;
    bool needsAura;  // the crediting SmartAI event needs an aura on the invoker
};

// The area triggers that give quest objectives: areatrigger_involvedrelation, and the SmartAI of the triggers bound
// to SmartTrigger (only those run it). The SmartAI part and the filters are ported from SquidBots, Zyth45's GPL fork
// of mod-playerbots for Ascension CoA (src/Ai/Coa/CoaQuestTriggers.cpp).
void LoadQuestTriggers(ObjectiveSpawns& out)
{
    std::vector<FoundTrigger> found;
    if (QueryResult result = WorldDatabase.Query("SELECT id, quest FROM areatrigger_involvedrelation"))
    {
        do
            found.push_back({(*result)[1].Get<uint32>(),
                             {(*result)[0].Get<uint32>(), DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX},
                             false});
        while (result->NextRow());
    }
    size_t const involved = found.size();

    std::unordered_set<uint32> closed;
    // creature -> (trigger giving its kill credit, the credit needs an aura on the invoker)
    std::unordered_map<uint32, std::vector<std::pair<uint32, bool>>> creditTriggers;
    uint32 const smartTrigger = sObjectMgr->GetScriptId("SmartTrigger");
    for (auto const& [triggerId, scriptId] : sObjectMgr->GetAllAreaTriggerScriptData())
    {
        if (!smartTrigger || scriptId != smartTrigger)
            continue;

        SmartAIEventList const events =
            sSmartScriptMgr->GetScript(static_cast<int32>(triggerId), SMART_SCRIPT_TYPE_AREATRIGGER);
        for (SmartScriptHolder const& e : events)
        {
            for (Condition const* condition :
                 sConditionMgr->GetConditionsForSmartEvent(e.entryOrGuid, e.event_id, SMART_SCRIPT_TYPE_AREATRIGGER))
                if (IsClosedCondition(condition->ConditionType))
                    closed.insert(triggerId);

            if (e.GetActionType() == SMART_ACTION_CALL_AREAEXPLOREDOREVENTHAPPENS && e.action.quest.quest)
                found.push_back({e.action.quest.quest,
                                 {triggerId, DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX},
                                 NeedsInvokerAura(events, e)});
            else if (e.GetActionType() == SMART_ACTION_CALL_KILLEDMONSTER && e.action.killedMonster.creature)
                creditTriggers[e.action.killedMonster.creature].emplace_back(triggerId, NeedsInvokerAura(events, e));
        }
    }

    // A kill credit counts for every quest that asks for the creature.
    if (!creditTriggers.empty())
    {
        for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
        {
            for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
            {
                int32 const target = quest->RequiredNpcOrGo[i];
                auto const triggers =
                    target > 0 ? creditTriggers.find(static_cast<uint32>(target)) : creditTriggers.end();
                if (triggers != creditTriggers.end())
                    for (auto const& [triggerId, needsAura] : triggers->second)
                        found.push_back({questId, {triggerId, static_cast<int32>(i)}, needsAura});
            }
        }
    }

    // A teleporter would take the bot to another map; an instance map or a script condition on instance data, a map
    // or a phase is not the open world the bots quest in.
    uint32 teleporters = 0;
    uint32 instanced = 0;
    uint32 conditioned = 0;
    uint32 auraGated = 0;
    uint32 noShape = 0;
    for (FoundTrigger const& entry : found)
    {
        // Not a structured binding: the lambda below captures it, which Apple clang before 16 rejects.
        DCQuestSpawnIndex::QuestTrigger const& trigger = entry.trigger;
        AreaTrigger const* at = sObjectMgr->GetAreaTrigger(trigger.triggerId);
        MapEntry const* map = at ? sMapStore.LookupEntry(at->map) : nullptr;
        if (!map)
            ++noShape;
        else if (sObjectMgr->GetAreaTriggerTeleport(trigger.triggerId))
            ++teleporters;
        else if (map->Instanceable())
            ++instanced;
        else if (closed.count(trigger.triggerId))
            ++conditioned;
        else if (entry.needsAura)
            ++auraGated;
        else
        {
            std::vector<DCQuestSpawnIndex::QuestTrigger>& triggers = out.questTriggers[entry.questId];
            auto const same = [&trigger](DCQuestSpawnIndex::QuestTrigger const& other)
            { return other.triggerId == trigger.triggerId && other.objectiveIdx == trigger.objectiveIdx; };
            if (std::none_of(triggers.begin(), triggers.end(), same))
                triggers.push_back(trigger);
        }
    }

    LOG_INFO("playerbots",
             "Quest area triggers: {} quests from {} (quest, trigger) pairs, {} of them from SmartAI; left out: {} "
             "teleporters, {} on instance maps, {} behind an instance data, map or phase condition, {} needing an aura "
             "on the invoker, {} with no shape",
             out.questTriggers.size(), found.size(), found.size() - involved, teleporters, instanced, conditioned,
             auraGated, noShape);
}

// The nearest of `spawns` on the map, in sight of `phaseMask`, within the distance `nearestDistSq` (squared, 2D)
// of (x, y).
void KeepNearest(SpawnList const& spawns, uint32 mapId, uint32 phaseMask, float x, float y,
                 WorldPosition const*& nearest, float& nearestDistSq)
{
    for (Spawn const& spawn : spawns)
    {
        if (spawn.pos.GetMapId() != mapId || !IsInSight(spawn, phaseMask))
            continue;

        float const dx = spawn.pos.GetPositionX() - x;
        float const dy = spawn.pos.GetPositionY() - y;
        float const distSq = dx * dx + dy * dy;
        if (distSq <= nearestDistSq)
        {
            nearestDistSq = distSq;
            nearest = &spawn.pos;
        }
    }
}

void AppendSpawns(SpawnList& out, SpawnPositions const& spawns, uint32 entry)
{
    auto itr = spawns.find(entry);
    if (itr != spawns.end())
        out.insert(out.end(), itr->second.begin(), itr->second.end());
}

void Index::Build()
{
    for (uint32 mapId : sPlayerbotAIConfig.DCQuestSpawnMaps)
        BuildMap(mapId);
}

void Index::BuildMap(uint32 mapId)
{
    SpawnPositions creatureSpawns;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        if (data.mapid != mapId)
            continue;

        Spawn const spawn{WorldPosition(mapId, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask};
        for (uint32 entry : DCCreatureSpawnEntries(data))
            if (entry)
                creatureSpawns[entry].push_back(spawn);
    }

    SpawnPositions goSpawns;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllGOData())
        if (data.mapid == mapId)
            goSpawns[data.id].push_back(
                {WorldPosition(mapId, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask});

    // Killing a creature whose template names a kill credit counts for that entry too. The DC continents rely on
    // this: their clone creatures credit the stock entries the stock quests ask for.
    std::unordered_map<uint32, std::vector<uint32>> creditedBy;
    for (auto const& [entry, creatureTemplate] : *sObjectMgr->GetCreatureTemplates())
        for (uint32 credit : creatureTemplate.KillCredit)
            if (credit && creatureSpawns.count(entry))
                creditedBy[credit].push_back(entry);

    // So does talking to a creature whose script gives the credit.
    for (auto const& [credit, entry] : DCQuestTalk::GetOtherTalkers())
        if (creatureSpawns.count(entry))
            creditedBy[credit].push_back(entry);

    std::unordered_set<uint32> quests;
    std::unordered_set<uint32> givenHere;  // the item and sort rules apply only to these
    std::unordered_map<uint32, std::vector<uint32>> creatureEnders;
    std::unordered_map<uint32, std::vector<uint32>> goEnders;
    for (auto const& [entry, questId] : *sObjectMgr->GetCreatureQuestRelationMap())
        if (creatureSpawns.count(entry))
            givenHere.insert(questId);
    for (auto const& [entry, questId] : *sObjectMgr->GetGOQuestRelationMap())
        if (goSpawns.count(entry))
            givenHere.insert(questId);
    quests = givenHere;
    for (auto const& [entry, questId] : *sObjectMgr->GetCreatureQuestInvolvedRelationMap())
    {
        creatureEnders[questId].push_back(entry);
        if (creatureSpawns.count(entry))
            quests.insert(questId);
    }
    for (auto const& [entry, questId] : *sObjectMgr->GetGOQuestInvolvedRelationMap())
    {
        goEnders[questId].push_back(entry);
        if (goSpawns.count(entry))
            quests.insert(questId);
    }

    // Where to go for an item objective: the spawns on this map of what gives the item.
    auto const droppers = ItemDroppers.find(mapId);
    if (droppers != ItemDroppers.end())
    {
        std::unordered_map<uint32, SpawnList>& itemPositions = itemPositionsByMap[mapId];
        for (auto const& [item, sources] : droppers->second)
        {
            SpawnList& positions = itemPositions[item];
            for (auto const& [isGameObject, entry] : sources)
                AppendSpawns(positions, isGameObject ? goSpawns : creatureSpawns, entry);
        }
    }

    auto const alias = sPlayerbotAIConfig.DCQuestPoiMapAlias.find(mapId);
    uint32 const stockMapId = alias != sPlayerbotAIConfig.DCQuestPoiMapAlias.end() ? alias->second : mapId;
    auto const itemSources = ItemSources.find(mapId);
    std::unordered_set<uint32> const* mapItems = itemSources != ItemSources.end() ? &itemSources->second : nullptr;
    std::vector<uint32> const& skipList = sPlayerbotAIConfig.DCSkipQuests;
    uint32 skipped = 0;
    uint32 sortedElsewhere = 0;
    uint32 missingItem = 0;

    std::vector<uint32> const& pointMaps = sPlayerbotAIConfig.DCPointCreditMaps;
    std::vector<uint32> const& pointQuests = sPlayerbotAIConfig.DCPointCreditQuests;
    bool const pointMap = std::find(pointMaps.begin(), pointMaps.end(), mapId) != pointMaps.end();
    uint32 creditedAtPoint = 0;

    std::array<FactionTemplateEntry const*, 2> const teamFactions = GetTeamFactions();
    auto const setFightLevels = [&teamFactions](QuestSpawns& spawns, uint32 objectiveIdx,
                                                std::vector<uint32> const& entries)
    {
        for (size_t team = 0; team < teamFactions.size(); ++team)
            spawns.fightLevels[team][objectiveIdx] = GetLowestLevelToFight(entries, teamFactions[team]);
    };

    std::unordered_map<uint32, QuestSpawns>& byQuest = byMap[mapId];
    std::vector<uint32> unplayable;
    for (uint32 questId : quests)
    {
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        if (!quest)
            continue;

        QuestSpawns& spawns = byQuest[questId];
        for (uint32 ender : creatureEnders[questId])
            AppendSpawns(spawns.enders, creatureSpawns, ender);
        for (uint32 ender : goEnders[questId])
            AppendSpawns(spawns.enders, goSpawns, ender);

        if (spawns.enders.empty())
            spawns.playable = false;

        uint32 const withPoint = pointMap && givenHere.count(questId) && MayCreditAtPoint(quest)
                                     ? GetObjectivesWithPoint(questId, mapId, stockMapId)
                                     : 0;
        for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
        {
            int32 const target = quest->RequiredNpcOrGo[i];
            if (!target)
                continue;

            SpawnList& positions = spawns.objectives[i];
            if (target > 0)
            {
                AppendSpawns(positions, creatureSpawns, static_cast<uint32>(target));
                for (uint32 source : creditedBy[static_cast<uint32>(target)])
                    AppendSpawns(positions, creatureSpawns, source);
            }
            else
                AppendSpawns(positions, goSpawns, static_cast<uint32>(-target));

            if (target > 0 && DCQuestTalk::GetCreditObjects(static_cast<uint32>(target)).empty() &&
                DCQuestTalk::GetScriptedSources(static_cast<uint32>(target)).empty())
            {
                std::vector<uint32> toFight = creditedBy[static_cast<uint32>(target)];
                if (creatureSpawns.count(static_cast<uint32>(target)))
                    toFight.push_back(static_cast<uint32>(target));
                setFightLevels(spawns, i, toFight);
            }

            if (!positions.empty())
                continue;

            // Objects whose use gives the credit make the quest playable, and so do creatures whose script gives it
            // when they die or a player walks up to them. The objective stays a point goal all the same, for a bot
            // that finds none of them or gets no credit there.
            if (target > 0)
            {
                for (uint32 object : DCQuestTalk::GetCreditObjects(static_cast<uint32>(target)))
                    AppendSpawns(positions, goSpawns, object);
                for (uint32 source : DCQuestTalk::GetScriptedSources(static_cast<uint32>(target)))
                    AppendSpawns(positions, creatureSpawns, source);
            }

            if (withPoint & (1u << i))
                spawns.pointGoals |= 1u << i;
            else if (positions.empty())
                spawns.playable = false;
        }

        for (uint32 i = 0; droppers != ItemDroppers.end() && i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
        {
            uint32 const item = quest->RequiredItemId[i];
            auto const sources = item && item != quest->GetSrcItemId() ? droppers->second.find(item)
                                                                       : droppers->second.end();
            if (sources == droppers->second.end() ||
                std::find(std::begin(quest->ItemDrop), std::end(quest->ItemDrop), item) != std::end(quest->ItemDrop))
                continue;

            bool inObject = false;
            std::vector<uint32> toFight;
            for (auto const& [isGameObject, entry] : sources->second)
            {
                inObject |= isGameObject;
                if (!isGameObject)
                    toFight.push_back(entry);
            }
            if (!inObject)
                setFightLevels(spawns, QUEST_OBJECTIVES_COUNT + i, toFight);
        }

        // Only for quests given here: a quest merely turned in here may have been done elsewhere.
        if (spawns.playable && givenHere.count(questId))
        {
            if (std::find(skipList.begin(), skipList.end(), questId) != skipList.end())
            {
                spawns.playable = false;
                ++skipped;
            }
            else if (IsSortedToAnotherMap(quest, mapId, stockMapId))
            {
                spawns.playable = false;
                ++sortedElsewhere;
            }
            else if (uint32 const items = mapItems ? GetUnobtainableItems(quest, *mapItems) : 0)
            {
                spawns.pointGoals |= items & withPoint;
                if (items & ~withPoint)
                {
                    spawns.playable = false;
                    ++missingItem;
                }
            }
        }

        if (spawns.playable && std::find(pointQuests.begin(), pointQuests.end(), questId) != pointQuests.end())
            spawns.pointGoals |= withPoint;

        if (!spawns.playable)
        {
            spawns.pointGoals = 0;
            unplayable.push_back(questId);
        }
        else if (spawns.pointGoals)
            ++creditedAtPoint;
    }

    std::sort(unplayable.begin(), unplayable.end());
    std::string sample;
    for (size_t i = 0; i < unplayable.size() && i < 40; ++i)
        sample += (sample.empty() ? "" : " ") + std::to_string(unplayable[i]);

    LOG_INFO("playerbots",
             "DC quest spawn index: map {}: {} quests, {} cannot be finished there ({} on the skip list, {} sorted to "
             "another map, {} need an item nothing there gives{}); {} quest items have known sources{}{}",
             mapId, byQuest.size(), unplayable.size(), skipped, sortedElsewhere, missingItem,
             mapItems ? "" : "; item check off", itemPositionsByMap[mapId].size(),
             unplayable.empty() ? "" : " - bots skip them: ", sample);
    if (pointMap)
        LOG_INFO("playerbots", "DC quest spawn index: map {}: {} quests with objectives credited at their map point",
                 mapId, creditedAtPoint);
}

Index const& GetIndex()
{
    static Index index;
    static std::once_flag built;
    std::call_once(built, [] { index.Build(); });
    return index;
}

// Spawns of the turn-ins of every quest, on every map.
std::unordered_map<uint32, SpawnList> BuildEnderSpawns()
{
    std::unordered_map<uint32, std::vector<uint32>> creatureQuests;
    for (auto const& [entry, questId] : *sObjectMgr->GetCreatureQuestInvolvedRelationMap())
        creatureQuests[entry].push_back(questId);
    std::unordered_map<uint32, std::vector<uint32>> goQuests;
    for (auto const& [entry, questId] : *sObjectMgr->GetGOQuestInvolvedRelationMap())
        goQuests[entry].push_back(questId);

    std::unordered_map<uint32, SpawnList> enders;
    size_t spawns = 0;
    auto const add = [&enders, &spawns](std::vector<uint32> const& quests, Spawn const& spawn)
    {
        for (uint32 questId : quests)
        {
            enders[questId].push_back(spawn);
            ++spawns;
        }
    };
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        Spawn const spawn{WorldPosition(data.mapid, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask};
        for (uint32 entry : DCCreatureSpawnEntries(data))
        {
            auto const quests = entry ? creatureQuests.find(entry) : creatureQuests.end();
            if (quests != creatureQuests.end())
                add(quests->second, spawn);
        }
    }
    for (auto const& [spawnId, data] : sObjectMgr->GetAllGOData())
    {
        auto const quests = goQuests.find(data.id);
        if (quests != goQuests.end())
            add(quests->second,
                {WorldPosition(data.mapid, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask});
    }

    LOG_INFO("playerbots", "Quest turn-in spawns: {} quests, {} spawns", enders.size(), spawns);
    return enders;
}

// A spawn that gives a quest.
struct Starter
{
    uint32 questId;
    uint32 minLevel;
    std::array<bool, 2> forTeam;  // index TeamId
    Spawn spawn;
    std::vector<uint16> events;  // the giver is there only during one of these game events; empty: always
};

using SpawnEvents = std::unordered_map<ObjectGuid::LowType, std::vector<uint16>>;

// The game events that bring each spawn. eventGuids: the spawns of every event id, which starts at -(events - 1).
SpawnEvents GetSpawnEvents(auto const& eventGuids)
{
    SpawnEvents spawnEvents;
    size_t const events = sGameEventMgr->GetEventMap().size();
    for (size_t event = 1; event < events && events - 1 + event < eventGuids.size(); ++event)
        for (ObjectGuid::LowType spawnId : eventGuids[events - 1 + event])
            spawnEvents[spawnId].push_back(static_cast<uint16>(event));

    return spawnEvents;
}

// Spawns of the givers of every quest, by map.
std::unordered_map<uint32, std::vector<Starter>> BuildStarterSpawns()
{
    std::unordered_map<uint32, std::vector<uint32>> creatureQuests;
    for (auto const& [entry, questId] : *sObjectMgr->GetCreatureQuestRelationMap())
        creatureQuests[entry].push_back(questId);
    std::unordered_map<uint32, std::vector<uint32>> goQuests;
    for (auto const& [entry, questId] : *sObjectMgr->GetGOQuestRelationMap())
        goQuests[entry].push_back(questId);

    std::unordered_map<uint32, std::vector<Starter>> starters;
    size_t spawns = 0;
    auto const add = [&starters, &spawns](std::vector<uint32> const& quests, std::array<bool, 2> const& forTeam,
                                          Spawn const& spawn, SpawnEvents const& spawnEvents,
                                          ObjectGuid::LowType spawnId)
    {
        auto const events = spawnEvents.find(spawnId);
        for (uint32 questId : quests)
        {
            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            if (!quest)
                continue;

            starters[spawn.pos.GetMapId()].push_back(
                {questId, quest->GetMinLevel(), forTeam, spawn,
                 events != spawnEvents.end() ? events->second : std::vector<uint16>()});
            ++spawns;
        }
    };

    SpawnEvents const creatureEvents = GetSpawnEvents(sGameEventMgr->GameEventCreatureGuids);
    SpawnEvents const objectEvents = GetSpawnEvents(sGameEventMgr->GameEventGameobjectGuids);
    std::array<FactionTemplateEntry const*, 2> const teamFactions = GetTeamFactions();
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        for (uint32 entry : DCCreatureSpawnEntries(data))
        {
            auto const quests = creatureQuests.find(entry);
            CreatureTemplate const* creature =
                quests != creatureQuests.end() ? sObjectMgr->GetCreatureTemplate(entry) : nullptr;
            if (!creature || !((data.npcflag ? data.npcflag : creature->npcflag) & UNIT_NPC_FLAG_QUESTGIVER))
                continue;

            FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(creature->faction);
            std::array<bool, 2> forTeam{};
            for (size_t team = 0; team < teamFactions.size(); ++team)
                forTeam[team] = faction && teamFactions[team] && !faction->IsHostileTo(*teamFactions[team]);

            add(quests->second, forTeam,
                {WorldPosition(data.mapid, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask},
                creatureEvents, spawnId);
        }
    }
    for (auto const& [spawnId, data] : sObjectMgr->GetAllGOData())
    {
        auto const quests = goQuests.find(data.id);
        GameObjectTemplate const* object =
            quests != goQuests.end() ? sObjectMgr->GetGameObjectTemplate(data.id) : nullptr;
        // The objects NewRpgHelpers lets a bot take quests from.
        if (!object || object->type != GAMEOBJECT_TYPE_QUESTGIVER || object->IconName == "Point")
            continue;

        add(quests->second, {true, true},
            {WorldPosition(data.mapid, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask},
            objectEvents, spawnId);
    }

    LOG_INFO("playerbots", "Quest giver spawns: {} maps, {} spawns", starters.size(), spawns);
    return starters;
}

// The item sources and quest area triggers come from the world database, so only Init() (world thread, startup)
// reads them; a build on first use from a map thread leaves them out.
ObjectiveSpawns BuildObjectiveSpawns(bool withDatabase)
{
    ObjectiveSpawns out;
    std::unordered_set<uint32> creatureEntries;
    std::unordered_set<uint32> goEntries;
    std::unordered_set<uint32> questItems;
    for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
    {
        for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
        {
            int32 const target = quest->RequiredNpcOrGo[i];
            if (target > 0)
                creatureEntries.insert(static_cast<uint32>(target));
            else if (target < 0)
                goEntries.insert(static_cast<uint32>(-target));
        }
        for (uint32 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
            if (quest->RequiredItemId[i])
                questItems.insert(quest->RequiredItemId[i]);
    }

    for (auto const& [entry, creatureTemplate] : *sObjectMgr->GetCreatureTemplates())
        for (uint32 credit : creatureTemplate.KillCredit)
            if (credit && credit != entry && creatureEntries.count(credit))
                out.creditedBy[credit].push_back(entry);
    for (auto const& [credit, entry] : DCQuestTalk::GetOtherTalkers())
        if (creatureEntries.count(credit))
            out.creditedBy[credit].push_back(entry);
    for (uint32 credit : creatureEntries)
    {
        std::vector<uint32> const& objects = DCQuestTalk::GetCreditObjects(credit);
        goEntries.insert(objects.begin(), objects.end());
        for (uint32 source : DCQuestTalk::GetScriptedSources(credit))
            if (source != credit)
                out.creditedBy[credit].push_back(source);
    }
    for (auto const& [credit, sources] : out.creditedBy)
        creatureEntries.insert(sources.begin(), sources.end());

    if (withDatabase)
    {
        for (bool const isGameObject : {false, true})
        {
            // sql-ok: table and column names are literals
            QueryResult result =
                WorldDatabase.Query(isGameObject ? AllGameObjectItemQuery() : AllCreatureQuestItemQuery());
            if (!result)
                continue;

            do
            {
                uint32 const item = (*result)[0].Get<uint32>();
                if (!questItems.count(item))
                    continue;

                uint32 const entry = (*result)[1].Get<uint32>();
                out.itemSources[item].emplace_back(isGameObject, entry);
                (isGameObject ? goEntries : creatureEntries).insert(entry);
            } while (result->NextRow());
        }

        LoadQuestTriggers(out);
    }

    size_t spawns = 0;
    for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
    {
        for (uint32 entry : DCCreatureSpawnEntries(data))
        {
            if (!entry || !creatureEntries.count(entry))
                continue;

            out.creatures[entry].push_back(
                {WorldPosition(data.mapid, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask});
            ++spawns;
        }
    }
    for (auto const& [spawnId, data] : sObjectMgr->GetAllGOData())
    {
        if (!goEntries.count(data.id))
            continue;

        out.gameObjects[data.id].push_back(
            {WorldPosition(data.mapid, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask});
        ++spawns;
    }

    LOG_INFO("playerbots",
             "Quest objective spawns: {} creature and {} object entries, {} spawns, {} quest items "
             "with sources, {} quests with area trigger objectives",
             out.creatures.size(), out.gameObjects.size(), spawns, out.itemSources.size(), out.questTriggers.size());
    return out;
}

bool ObjectiveSpawnsFromInit = false;

ObjectiveSpawns const& GetObjectiveSpawns()
{
    static ObjectiveSpawns spawns;
    static std::once_flag built;
    std::call_once(built, [] { spawns = BuildObjectiveSpawns(ObjectiveSpawnsFromInit); });
    return spawns;
}

std::unordered_map<uint32, SpawnList> const& GetEnderSpawns()
{
    static std::unordered_map<uint32, SpawnList> enders;
    static std::once_flag built;
    std::call_once(built, [] { enders = BuildEnderSpawns(); });
    return enders;
}

std::unordered_map<uint32, std::vector<Starter>> const& GetStarterSpawns()
{
    static std::unordered_map<uint32, std::vector<Starter>> starters;
    static std::once_flag built;
    std::call_once(built, [] { starters = BuildStarterSpawns(); });
    return starters;
}

QuestSpawns const* FindQuest(uint32 questId, uint32 mapId)
{
    if (sPlayerbotAIConfig.DCQuestSpawnMaps.empty())
        return nullptr;

    Index const& index = GetIndex();
    auto map = index.byMap.find(mapId);
    if (map == index.byMap.end())
        return nullptr;

    auto quest = map->second.find(questId);
    return quest != map->second.end() ? &quest->second : nullptr;
}
}  // namespace

void DCQuestSpawnIndex::Init()
{
    // Only items some quest asks for are kept.
    std::unordered_set<uint32> questItems;
    for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
        for (uint32 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
            if (quest->RequiredItemId[i])
                questItems.insert(quest->RequiredItemId[i]);

    for (uint32 mapId : sPlayerbotAIConfig.DCQuestSpawnMaps)
    {
        std::unordered_set<uint32>& items = ItemSources[mapId];
        std::unordered_map<uint32, std::vector<std::pair<bool, uint32>>>& droppers = ItemDroppers[mapId];
        for (bool const isGameObject : {false, true})
        {
            // sql-ok: table and column names are literals, the map id is a number from the config
            std::string const sql = isGameObject ? GameObjectItemQuery(mapId) : CreatureItemQuery(mapId);
            QueryResult result = WorldDatabase.Query(sql);
            if (!result)
                continue;

            do
            {
                uint32 const item = (*result)[0].Get<uint32>();
                if (!questItems.count(item))
                    continue;

                items.insert(item);
                droppers[item].emplace_back(isGameObject, (*result)[1].Get<uint32>());
            } while (result->NextRow());
        }
    }

    LoadGatheredItems();
    GetIndex();
    GetEnderSpawns();
    GetStarterSpawns();
    ObjectiveSpawnsFromInit = true;
    GetObjectiveSpawns();
}

std::vector<WorldPosition> DCQuestSpawnIndex::GetItemSourcePositions(uint32 itemId, uint32 mapId, uint32 phaseMask)
{
    if (sPlayerbotAIConfig.DCQuestSpawnMaps.empty())
        return {};

    Index const& index = GetIndex();
    auto const map = index.itemPositionsByMap.find(mapId);
    if (map == index.itemPositionsByMap.end())
        return {};

    auto const item = map->second.find(itemId);
    return item != map->second.end() ? InSight(item->second, phaseMask) : std::vector<WorldPosition>{};
}

bool DCQuestSpawnIndex::IsPointGoal(uint32 questId, uint32 mapId, int32 objectiveIdx)
{
    if (sPlayerbotAIConfig.DCPointCreditMaps.empty() || objectiveIdx < 0 || objectiveIdx >= EXPLORE_OBJECTIVE_IDX)
        return false;

    QuestSpawns const* quest = FindQuest(questId, mapId);
    return quest && (quest->pointGoals & (1u << objectiveIdx));
}

bool DCQuestSpawnIndex::IsSkipped(uint32 questId)
{
    std::vector<uint32> const& skipList = sPlayerbotAIConfig.DCSkipQuests;
    return std::binary_search(skipList.begin(), skipList.end(), questId);
}

WorldPosition const* DCQuestSpawnIndex::FindEnderNear(uint32 questId, uint32 mapId, uint32 phaseMask, float x, float y,
                                                      float radius)
{
    std::unordered_map<uint32, SpawnList> const& enders = GetEnderSpawns();
    auto const quest = enders.find(questId);
    if (quest == enders.end())
        return nullptr;

    WorldPosition const* nearest = nullptr;
    float nearestDistSq = radius * radius;
    KeepNearest(quest->second, mapId, phaseMask, x, y, nearest, nearestDistSq);
    return nearest;
}

WorldPosition const* DCQuestSpawnIndex::FindStarterNear(uint32 mapId, uint32 phaseMask, TeamId teamId, uint8 level,
                                                        float x, float y, float radius,
                                                        std::function<bool(uint32)> const& accept, uint32& questId)
{
    std::unordered_map<uint32, std::vector<Starter>> const& starters = GetStarterSpawns();
    auto const map = starters.find(mapId);
    if (map == starters.end() || teamId > TEAM_HORDE)
        return nullptr;

    std::vector<std::pair<float, Starter const*>> inReach;  // squared 2D distance, giver
    for (Starter const& starter : map->second)
    {
        if (starter.minLevel > level || !starter.forTeam[teamId] || !IsInSight(starter.spawn, phaseMask))
            continue;

        float const dx = starter.spawn.pos.GetPositionX() - x;
        float const dy = starter.spawn.pos.GetPositionY() - y;
        float const distSq = dx * dx + dy * dy;
        if (distSq > radius * radius)
            continue;

        // The givers of a holiday are gone the rest of the year.
        if (!starter.events.empty() &&
            std::none_of(starter.events.begin(), starter.events.end(),
                         [](uint16 event) { return sGameEventMgr->IsActiveEvent(event); }))
            continue;

        inReach.emplace_back(distSq, &starter);
    }
    std::sort(inReach.begin(), inReach.end(), [](auto const& a, auto const& b) { return a.first < b.first; });

    for (auto const& [distSq, starter] : inReach)
    {
        if (accept(starter->questId))
        {
            questId = starter->questId;
            return &starter->spawn.pos;
        }
    }
    return nullptr;
}

WorldPosition const* DCQuestSpawnIndex::FindObjectiveTargetNear(uint32 questId, int32 objectiveIdx, uint32 mapId,
                                                                uint32 phaseMask, float x, float y, float radius)
{
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
    if (!quest || objectiveIdx < 0 || objectiveIdx >= EXPLORE_OBJECTIVE_IDX)
        return nullptr;

    ObjectiveSpawns const& spawns = GetObjectiveSpawns();
    WorldPosition const* nearest = nullptr;
    float nearestDistSq = radius * radius;
    auto const consider = [&](SpawnPositions const& positions, uint32 entry)
    {
        auto const itr = positions.find(entry);
        if (itr != positions.end())
            KeepNearest(itr->second, mapId, phaseMask, x, y, nearest, nearestDistSq);
    };

    if (objectiveIdx < QUEST_OBJECTIVES_COUNT)
    {
        int32 const target = quest->RequiredNpcOrGo[objectiveIdx];
        if (target > 0)
        {
            consider(spawns.creatures, static_cast<uint32>(target));
            auto const credits = spawns.creditedBy.find(static_cast<uint32>(target));
            if (credits != spawns.creditedBy.end())
                for (uint32 source : credits->second)
                    consider(spawns.creatures, source);
            for (uint32 object : DCQuestTalk::GetCreditObjects(static_cast<uint32>(target)))
                consider(spawns.gameObjects, object);
        }
        else if (target < 0)
            consider(spawns.gameObjects, static_cast<uint32>(-target));

        return nearest;
    }

    uint32 const item = quest->RequiredItemId[objectiveIdx - QUEST_OBJECTIVES_COUNT];
    auto const sources = item ? spawns.itemSources.find(item) : spawns.itemSources.end();
    if (sources != spawns.itemSources.end())
        for (auto const& [isGameObject, entry] : sources->second)
            consider(isGameObject ? spawns.gameObjects : spawns.creatures, entry);

    return nearest;
}

std::vector<uint32> DCQuestSpawnIndex::GetLootObjects(uint32 questId, int32 objectiveIdx)
{
    std::vector<uint32> objects;
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
    if (!quest || objectiveIdx < QUEST_OBJECTIVES_COUNT || objectiveIdx >= EXPLORE_OBJECTIVE_IDX)
        return objects;

    ObjectiveSpawns const& spawns = GetObjectiveSpawns();
    auto const sources = spawns.itemSources.find(quest->RequiredItemId[objectiveIdx - QUEST_OBJECTIVES_COUNT]);
    if (sources != spawns.itemSources.end())
        for (auto const& [isGameObject, entry] : sources->second)
            if (isGameObject)
                objects.push_back(entry);

    return objects;
}

std::vector<DCQuestSpawnIndex::QuestTrigger> const& DCQuestSpawnIndex::GetQuestTriggers(uint32 questId)
{
    ObjectiveSpawns const& spawns = GetObjectiveSpawns();
    auto const itr = spawns.questTriggers.find(questId);
    return itr != spawns.questTriggers.end() ? itr->second : NoTriggers;
}

bool DCQuestSpawnIndex::IsPlayable(uint32 questId, uint32 mapId)
{
    if (IsSkipped(questId))
        return false;

    QuestSpawns const* quest = FindQuest(questId, mapId);
    return !quest || quest->playable;
}

uint32 DCQuestSpawnIndex::GetQuestPhaseMask(Player const* bot)
{
    return bot->GetPhaseMask() | DarkChaos::GetQuestPhaseElsewhere(bot);
}

std::vector<WorldPosition> DCQuestSpawnIndex::GetEnderPositions(uint32 questId, uint32 mapId, uint32 phaseMask)
{
    QuestSpawns const* quest = FindQuest(questId, mapId);
    return quest ? InSight(quest->enders, phaseMask) : std::vector<WorldPosition>{};
}

std::vector<WorldPosition> DCQuestSpawnIndex::GetObjectivePositions(uint32 questId, uint32 mapId, uint32 objectiveIdx,
                                                                    uint32 phaseMask)
{
    QuestSpawns const* quest = FindQuest(questId, mapId);
    return quest && objectiveIdx < QUEST_OBJECTIVES_COUNT ? InSight(quest->objectives[objectiveIdx], phaseMask)
                                                          : std::vector<WorldPosition>{};
}

uint32 DCQuestSpawnIndex::GetFightLevel(Quest const* quest, uint32 mapId, TeamId teamId,
                                       QuestStatusData const* progress)
{
    QuestSpawns const* spawns = teamId < TEAM_NEUTRAL ? FindQuest(quest->GetQuestId(), mapId) : nullptr;
    if (!spawns)
        return 0;

    uint32 highest = 0;
    for (uint32 i = 0; i < EXPLORE_OBJECTIVE_IDX; ++i)
    {
        uint32 const level = spawns->fightLevels[teamId][i];
        if (level <= highest || (spawns->pointGoals & (1u << i)))
            continue;

        bool done = false;
        if (progress)
            done = i < QUEST_OBJECTIVES_COUNT
                       ? progress->CreatureOrGOCount[i] >= quest->RequiredNpcOrGoCount[i]
                       : progress->ItemCount[i - QUEST_OBJECTIVES_COUNT] >=
                             quest->RequiredItemCount[i - QUEST_OBJECTIVES_COUNT];
        if (!done)
            highest = level;
    }
    return highest;
}

uint32 DCQuestSpawnIndex::GetGatheringSkill(uint32 itemId)
{
    auto const itr = GatheredItems.find(itemId);
    return itr != GatheredItems.end() ? itr->second : 0;
}

std::vector<std::pair<uint32, uint32>> DCQuestSpawnIndex::GetUnplayable()
{
    std::vector<std::pair<uint32, uint32>> result;
    if (sPlayerbotAIConfig.DCQuestSpawnMaps.empty())
        return result;

    for (auto const& [mapId, byQuest] : GetIndex().byMap)
        for (auto const& [questId, spawns] : byQuest)
            if (!spawns.playable)
                result.emplace_back(mapId, questId);

    std::sort(result.begin(), result.end());
    return result;
}
