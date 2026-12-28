/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCQUESTSPAWNINDEX_H
#define PLAYERBOTS_DCQUESTSPAWNINDEX_H

#include <functional>
#include <utility>
#include <vector>

#include "Define.h"
#include "QuestDef.h"
#include "TravelMgr.h"

// DarkChaos: spawn data for the quests on the leveling continents of Playerbots.DCLevelAreas.QuestSpawnMaps.
//
// Those maps copy stock zones. Many of their quests have no POI there, and some name a turn-in or target the copy
// never spawned, which a bot only finds out after five minutes at a POI. Both are answered from the map's own
// spawns. Built once by Init() at startup (or on first use, without the item rule, if Init never ran); read-only
// afterwards, so safe from the map threads.
namespace DCQuestSpawnIndex
{
// Objective index of a quest's exploration objective (an area trigger), after the kill/object and item ones.
inline constexpr int32 EXPLORE_OBJECTIVE_IDX = QUEST_OBJECTIVES_COUNT + QUEST_ITEM_OBJECTIVES_COUNT;

// Loads, from the world database, the items each indexed map's creatures and chests can give, then builds the
// index. Call once at startup on the world thread, before any bot update.
void Init();

// False when the quest has a giver or turn-in on an indexed map but cannot be finished there: no turn-in is
// spawned, or nothing spawned counts for one of its kill or object objectives (unless that one is a point goal, see
// IsPointGoal). A quest GIVEN there is also
// unplayable when it is on Playerbots.DCLevelAreas.SkipQuests, when its QuestSortID is a zone of another map (a
// battleground, dungeon, raid or another continent's city), or when it needs an item it does not hand out and
// nothing on the map drops. True for any other quest or map.
bool IsPlayable(uint32 questId, uint32 mapId);

// True for an objective of a quest given on the map that nothing there stands for: its credit comes from a script, a
// vehicle or a special spell, or its item from one of these. The bot spends a while at the objective's quest map point
// and gets the credit there. Only on the maps of Playerbots.DCLevelAreas.PointCreditMaps, only for an objective with a
// map point, and never for a daily, weekly, monthly, repeatable, seasonal, group, dungeon, raid or battleground quest.
// The quests of Playerbots.DCLevelAreas.PointCreditQuests get all their objectives with a map point this way.
bool IsPointGoal(uint32 questId, uint32 mapId, int32 objectiveIdx);

// True for a quest on Playerbots.DCLevelAreas.SkipQuests. The list holds on every map: IsPlayable and
// DCCraterQuestline::IsPlayable both ask here, so a bot neither takes such a quest nor works on one it carries.
// The config keeps the list sorted.
bool IsSkipped(uint32 questId);

// Every lookup below takes the phase mask of the bot asking and leaves out the spawns it cannot see: a spawn
// counts when it is in phase 1 or in a phase the bot is in. Quest phasing (the DarkChaos quest phase layer, phase
// auras) puts copies of an NPC in other phases, which a bot outside them would walk to and never find. Phase 1
// always counts: only a phase aura of the area takes it away, and the bot may be on its way out of that area.
//
// The mask to pass: the bot's own phases, and those its quests give it in other areas of the map (dc_quest_phase rules
// with an area list). Its own mask alone hides the targets of such an area until the bot stands there.
uint32 GetQuestPhaseMask(Player const* bot);

// Spawn positions on the map of the quest's turn-ins, and of what counts for kill/object objective
// `objectiveIdx`. Empty when there are none or the map is not indexed.
std::vector<WorldPosition> GetEnderPositions(uint32 questId, uint32 mapId, uint32 phaseMask);
std::vector<WorldPosition> GetObjectivePositions(uint32 questId, uint32 mapId, uint32 objectiveIdx, uint32 phaseMask);

// The level a player of the team has to cope with on the map to do the open kill and item objectives of the quest: for
// each objective the lowest level among the creatures there that count for it or drop its item, of these the highest.
// Objectives something there gives without a fight are left out (an object, someone to talk to, a map point). The
// copies of stock zones need this: a quest there asks for the stock creature, a copy fifty levels above it gives the
// credit. 0 when nothing has to be fought or the map is not indexed. `progress` nullptr: all objectives count as open.
uint32 GetFightLevel(Quest const* quest, uint32 mapId, TeamId teamId, QuestStatusData const* progress);

// The spawn of one of the quest's turn-ins on the map nearest to (x, y), when one stands within `radius` yards of
// it (2D); nullptr otherwise. Unlike the rest of the index this covers every map: the ground height at a turn-in
// point is the top surface, and a turn-in in a cave, a cellar or a building under a hill stands far below it.
WorldPosition const* FindEnderNear(uint32 questId, uint32 mapId, uint32 phaseMask, float x, float y, float radius);

// The spawn on the map nearest to (x, y), within `radius` yards (2D), that gives a quest `accept` says yes to: a
// creature that is not hostile to the team, or an object to click. `questId` is set to that quest. nullptr when there
// is none. Covers every map. Quests with a minimum level above `level` are left out; `accept` is asked about the
// others, from the nearest giver outwards, up to the first yes.
WorldPosition const* FindStarterNear(uint32 mapId, uint32 phaseMask, TeamId teamId, uint8 level, float x, float y,
                                     float radius, std::function<bool(uint32)> const& accept, uint32& questId);

// The spawn on the map nearest to (x, y), within `radius` yards (2D), of something that counts for the quest's
// objective `objectiveIdx`: for a kill or object objective the creature or object and the creatures that
// kill-credit it, for an item objective the creatures (loot, skinning, pickpocket) and chests that give the item.
// nullptr when none stands there. Covers every map; item sources only when Init() ran.
WorldPosition const* FindObjectiveTargetNear(uint32 questId, int32 objectiveIdx, uint32 mapId, uint32 phaseMask,
                                             float x, float y, float radius);

// The objects (chests, crates, plants) whose loot gives the item of the quest's objective `objectiveIdx`; empty for any
// other objective and before Init() ran.
std::vector<uint32> GetLootObjects(uint32 questId, int32 objectiveIdx);

// An area trigger that gives a quest objective to the player standing in it, and that objective:
// EXPLORE_OBJECTIVE_IDX for an exploration (areatrigger_involvedrelation, or the trigger's SmartAI action 15), else
// the kill objective the kill credit of the trigger's SmartAI (action 33) counts for.
struct QuestTrigger
{
    uint32 triggerId;
    int32 objectiveIdx;
};

// The area triggers that give one of the quest's objectives. Teleporters, triggers on instance maps and triggers
// whose SmartAI has an instance data, map or phase condition are left out. Empty when there are none or Init()
// never ran.
std::vector<QuestTrigger> const& GetQuestTriggers(uint32 questId);

// Spawn positions on the map of the creatures (loot, skinning, pickpocket) and chests that give a quest item.
// Empty when nothing there does, the item is no quest's objective, or the map is not indexed.
std::vector<WorldPosition> GetItemSourcePositions(uint32 itemId, uint32 mapId, uint32 phaseMask);

// The gathering profession (skinning, mining or herbalism) that is the only source of a quest item: leather, ore or
// herbs that no creature carries in its ordinary loot. 0 for any other item, or when Init() never ran.
uint32 GetGatheringSkill(uint32 itemId);

// (map, quest) of every quest the index found unplayable, for the quest stats dump.
std::vector<std::pair<uint32, uint32>> GetUnplayable();
}  // namespace DCQuestSpawnIndex

#endif
