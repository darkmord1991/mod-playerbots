/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_NEWRPGBASEACTION_H
#define PLAYERBOTS_NEWRPGBASEACTION_H

#include "LastMovementValue.h"
#include "MovementActions.h"
#include "NewRpgInfo.h"
#include "NewRpgStrategy.h"
#include "Object.h"
#include "ObjectDefines.h"
#include "ObjectGuid.h"
#include "PlayerbotAI.h"
#include "QuestDef.h"
#include "TravelMgr.h"
#include <optional>

struct POIInfo
{
    G3D::Vector2 pos;
    int32 objectiveIdx;
    // Known height, for a position taken from a spawn. Without it the caller looks the ground up.
    std::optional<float> z{};
    // The area trigger whose centre this is, for an objective the trigger gives; 0 for any other point.
    uint32 triggerId{0};
};

/// A base (composition) class for all new rpg actions
/// All functions that may be shared by multiple actions should be declared here
/// And we should make all actions composable instead of inheritable
class NewRpgBaseAction : public MovementAction
{
public:
    NewRpgBaseAction(PlayerbotAI* botAI, std::string name) : MovementAction(botAI, name) {}

    bool isUseful() override;

protected:
    /* MOVEMENT RELATED */
    bool MoveFarTo(WorldPosition dest);
    // MoveFarTo's last resort: the bot goes to dest at once. reason goes into the debug line.
    bool TeleportStuckBot(WorldPosition const& dest, std::string const& reason);
    bool MoveWorldObjectTo(ObjectGuid guid, float distance = INTERACTION_DISTANCE);
    bool MoveRandomNear(float moveStep = 50.0f, MovementPriority priority = MovementPriority::MOVEMENT_NORMAL, WorldObject* center = nullptr);

    /* QUEST RELATED CHECK */
    bool IsQuestAcceptableFromMenu(uint32 questId, Quest const* quest);
    bool InteractWithNpcOrGameObjectForQuest(ObjectGuid guid);
    bool IsWithinInteractionDist(Object* object);
    uint32 BestRewardIndex(Quest const* quest);

    /* QUEST RELATED ACTION */
    bool SearchQuestGiverAndAcceptOrReward();
    static constexpr uint32 questGiverStayTime = 5 * 1000;
    bool AcceptQuest(Quest const* quest, ObjectGuid guid);
    bool TurnInQuest(Quest const* quest, ObjectGuid guid);
    bool OrganizeQuestLog();

protected:
    bool GetQuestPOIPosAndObjectiveIdx(uint32 questId, std::vector<POIInfo>& poiInfo, bool toComplete = false);
    // Adds a point of the POI to poiInfo, or to otherZone when it lies in another zone.
    bool AddQuestPoi(uint32 questId, QuestPOI const& poi, std::vector<POIInfo>& poiInfo, std::vector<POIInfo>& otherZone,
                     float range = questPoiRange);
    // Which quest a full log drops first (the highest): given up, no known point, points on other maps only, distance.
    float GetQuestPressureRank(Quest const* quest);
    bool IsQuestGivenUp(uint32 questId);
    static WorldPosition SelectRandomGrindPos(Player* bot);
    static WorldPosition SelectRandomCampPos(Player* bot);
    bool SelectRandomFlightTaxiNode(uint32& flightMasterEntry, WorldPosition& flightMasterPos, std::vector<uint32>& path);
    bool RandomChangeStatus(std::vector<NewRpgStatus> candidateStatus);
    bool CheckRpgStatusAvailable(NewRpgStatus status);
    bool IsSelectionFailureRecent(NewRpgInfo::SelectionFailure const& failure) const;
    void RememberSelectionFailure(NewRpgInfo::SelectionFailure& failure) const;

    /* DARKCHAOS: AZSHARA CRATER QUESTLINE, see DCCraterQuestline */
    bool FollowCraterQuestline();
    bool GetCraterQuestlinePos(Quest const* quest, std::vector<POIInfo>& poiInfo, bool toComplete);
    bool CanPickUpCraterQuest(Quest const* quest);

    /* DARKCHAOS: LEVELING CONTINENTS, see DCQuestSpawnIndex */
    // POI positions from the map's own spawns, for a quest with no usable POI on the bot's map.
    bool GetDCQuestSpawnPos(Quest const* quest, std::vector<POIInfo>& poiInfo, bool toComplete);
    // A POI stored for the stock map counts on its DarkChaos copy (Playerbots.DCLevelAreas.QuestPoiMapAlias).
    bool IsPoiOnBotMap(uint32 poiMapId) const;
    // The centres of the area triggers on the bot's map, within POI range, that give the quest's open objectives
    // (DCQuestSpawnIndex::GetQuestTriggers), and the creatures that give its event (DCQuestTalk). With `anyDistance`
    // an objective without one in range gets the nearest on the map. Returns the kill objectives given that way, one
    // bit each.
    uint32 AddQuestTriggerPois(Quest const* quest, QuestStatusData const& status, std::vector<POIInfo>& poiInfo,
                               bool anyDistance);
    // Finds the nearest giver on the map with a quest for the bot and remembers it in availablePickUp*. For a bot
    // without a quest to work on where it is: it met a giver only by chance.
    bool FindQuestToPickUp();
    // The bot's zone, or the zone of the land around it: a cave with a map of its own (AreaTable 6001-6046) is a
    // zone without a parent, while the quest points above it, on the surface, lie in the surrounding zone.
    bool IsInBotZone(uint32 zoneId) const;

    // Destinations found by CheckRpgStatusAvailable, reused by RandomChangeStatus for the status it picks
    // so the search does not run twice in one status change.
    WorldPosition availableGrindPos;
    WorldPosition availableCampPos;
    uint32 availablePickUpQuest{0};
    WorldPosition availablePickUpPos;
    NewRpgInfo::SelectionFailure pickUpSelectionFailure;

    // The open goals of a quest, one bit per objective index, at which the bot stood its time without progress, and the
    // quest's progress then. See PutGoalOff.
    uint32 goalsPutOffQuest{0};
    uint32 goalsPutOff{0};
    uint32 goalsPutOffProgress{0};
    // Everything counted for the quest so far, over all goals.
    static uint32 GetQuestProgress(QuestStatusData const& status);
    // The goals put off for this quest; none once anything was counted for it since.
    uint32 GetGoalsPutOff(uint32 questId, QuestStatusData const& status);
    // Another open goal may have to come first: puts this one off. False when no other goal is left to try.
    bool PutGoalOff(Quest const* quest, QuestStatusData const& status, int32 objectiveIdx);

    // The finished quest RandomChangeStatus chose last for being finished. It does not choose it twice in a row.
    uint32 lastTurnInQuest{0};
    // The quest SelectNearQuest chose last. It does not choose it twice in a row either, unless it drew no other.
    uint32 lastNearQuest{0};
    uint32 SelectNearQuest(std::vector<std::pair<float, uint32>> const& quests);

protected:
    /* FOR MOVE FAR */
    const float pathFinderDis = 70.0f;
    // Time without real progress toward dest before MoveFarTo
    // falls back to teleport recovery. Kept short enough that a
    // bot truly oscillating around an unreachable destination
    // (mmap returning non-progressing partial paths, or NOPATH +
    // cone fallback wandering) doesn't spin for 5 minutes before
    // the teleport fires, but long enough that a genuine long
    // walk that is slowly making progress never triggers it.
    const uint32 stuckTime = 90 * IN_MILLISECONDS;

    /* FOR DESTINATION SELECTION */
    // A GO_GRIND / GO_CAMP search that found nothing is retried after this long, or sooner once the bot
    // has moved this far, changed map or zone, or levelled up.
    const uint32 selectionFailureRetryTime = 5 * MINUTE * IN_MILLISECONDS;
    const float selectionFailureRetryDistance = 100.0f;
    // Quest points farther away (2D) count only when a quest has no other place on the map.
    static constexpr float questPoiRange = 1500.0f;
    // Out of so many quests of its log, drawn at random, the bot works on the nearest.
    const uint32 questDraws = 3;
    // How often, in percent, a bot that turns to its quests goes to hand in a finished one.
    const uint32 turnInFirstChance = 75;
    // The same for a world quest in reach: they are gone the next day, and bots come to a scout only for them.
    const uint32 worldQuestFirstChance = 75;
    /* FOR QUEST GIVER */
    // Time on one giver, walking and interacting, after which it is skipped until the next IDLE.
    const uint32 questGiverGiveUpTime = 60 * IN_MILLISECONDS;
    // A longer pause (combat, eating) starts the timer over.
    const uint32 questGiverRetryGap = 5 * IN_MILLISECONDS;
    // DarkChaos: a log that stayed full after a clean-up is not walked again sooner than this.
    const uint32 questLogOrganizeGap = 30 * IN_MILLISECONDS;
    // How far (2D) a bot without a quest to work on walks to a giver, as far as to a camp.
    const float questGiverSearchRange = 2500.0f;
    const float questGiverSearchRangeNewcomer = 500.0f;  // up to level 5
    // A turn-in spawn this close (2D) to a turn-in point is where the bot goes, at the spawn's height.
    const float turnInSpawnRadius = 60.0f;
    // The nearest spawn of an objective's target, looked for this far (2D) around an objective point, becomes the
    // bot's point when the point is of no use: the target stands more than objectiveHeightGap above or below it (bots
    // attack nothing more than INTERACTION_DISTANCE off their own height), or farther away than objectiveSightRange
    // (LootDistance for an object to loot: bots pick up nothing farther away).
    const float objectiveSpawnRadius = 300.0f;
    const float objectiveHeightGap = 5.0f;
    const float objectiveSightRange = 60.0f;
};

#endif
