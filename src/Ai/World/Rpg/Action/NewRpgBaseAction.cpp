/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "NewRpgBaseAction.h"
#include "BroadcastHelper.h"
#include "ChatHelper.h"
#include "Creature.h"
#include "DCCraterQuestline.h"
#include "DCQuestSpawnIndex.h"
#include "DCQuestTalk.h"
#include "DCWorldQuests.h"
#include "GameObject.h"
#include "GatherNodeMgr.h"
#include "GossipDef.h"
#include "GridTerrainData.h"
#include "IVMapMgr.h"
#include "MapTickStats.h"
#include "MoveSpline.h"
#include "NewRpgHelpers.h"
#include "NewRpgInfo.h"
#include "QuestLevelRules.h"
#include "NewRpgStrategy.h"
#include "Object.h"
#include "ObjectAccessor.h"
#include "ObjectDefines.h"
#include "ObjectGuid.h"
#include "ObjectMgr.h"
#include "OutdoorPvPMgr.h"
#include "PathGenerator.h"
#include "PerfMonitor.h"
#include "Player.h"
#include "PlayerMovementMgr.h"
#include "PlayerbotAI.h"
#include "PlayerbotAIConfig.h"
#include "PlayerbotTextMgr.h"
#include "Playerbots.h"
#include "Position.h"
#include "QuestDef.h"
#include "QuestPackets.h"
#include "Random.h"
#include "RandomPlayerbotMgr.h"
#include "SharedDefines.h"
#include "StatsWeightCalculator.h"
#include "Timer.h"
#include "Transport.h"
#include "TravelMgr.h"
#include "G3D/Vector2.h"
#include <algorithm>
#include <iterator>
#include <limits>
#include <map>
#include <utility>

namespace
{
constexpr float CrossMapPoiRank = 1.0e9f;
constexpr float NoPointRank = 2.0e9f;
constexpr uint64 PressureLogHashOffset = 14695981039346656037ull;
constexpr uint64 PressureLogHashPrime = 1099511628211ull;
}

bool NewRpgBaseAction::isUseful() { return !bot->isMoving() || bot->IsInFlight(); }

bool NewRpgBaseAction::MoveFarTo(WorldPosition dest)
{
    // `.playerbots pmon`: the path helpers' share of the RPG actions' time.
    PerformanceData* perfData = nullptr;
    if (sPerfMonitor.IsEnabled())
    {
        static thread_local PerformanceData* data = sPerfMonitor.acquire(PERF_MON_TOTAL, "NewRpg MoveFarTo");
        perfData = data;
    }
    PerfMonitorScope perfScope(perfData);

    if (dest == WorldPosition())
        return false;

    if (bot->IsInFlight())
    {
        botAI->rpgInfo.stuckTs = getMSTime();
        botAI->rpgInfo.stuckAttempts = 0;
        return true;
    }

    if (!CanOverrideMovement(MovementPriority::MOVEMENT_NORMAL))
        return false;

    if (dest != botAI->rpgInfo.moveFarPos)
    {
        // clear stuck information if it's a new dest
        botAI->rpgInfo.SetMoveFarTo(dest);
    }

    bool const inCombat = bot->IsInCombat();
    if (inCombat)
    {
        botAI->rpgInfo.stuckTs = getMSTime();
        botAI->rpgInfo.stuckAttempts = 0;
    }

    // The time the bot spent fighting, resting or doing anything but this walk is no time stuck: the combat branch above
    // only runs when this action is called in combat, which the combat engine seldom does, so after a long fight on the
    // way the bot was counted stuck at once and teleported to its target. A gap of more than MOVE_FAR_GAP_MS between two
    // calls shortens the time counted as stuck by that gap (never below zero: the mark cannot move past now).
    // Ported from SquidBots (Zyth45/mod-playerbots 5d4d0e08).
    constexpr uint32 MOVE_FAR_GAP_MS = 5000;
    uint32 gap = 0;
    {
        uint32 const now = getMSTime();
        uint32& last = botAI->rpgInfo.moveFarLastMs;
        if (last)
            gap = getMSTimeDiff(last, now);
        if (last && botAI->rpgInfo.stuckTs && gap > MOVE_FAR_GAP_MS)
        {
            uint32 const stuckFor = getMSTimeDiff(botAI->rpgInfo.stuckTs, now);
            botAI->rpgInfo.stuckTs = now - (stuckFor > gap ? stuckFor - gap : 0);
        }

        last = now;
    }

    // GetDistance does not check the map, so a destination on a different map gets no stuck check.
    Transport const* const transport = bot->GetTransport();
    bool const crossMap = bot->GetMapId() != dest.GetMapId();
    uint32 dockEntry = 0;
    bool const waitingAtDock = !transport && !crossMap && IsHoldingAtDockWait(&dockEntry);
    if (transport || crossMap || waitingAtDock)
    {
        botAI->rpgInfo.stuckTs = getMSTime();
        botAI->rpgInfo.stuckAttempts = 0;

        // A lift comes back in 143 s or less (the Deeprun Tram). A bot that waited for one or rode it for LIFT_WAIT_MS
        // cannot board it or finds no place to get off: it teleports, as a stuck bot below. A gap between two calls
        // counts as MOVE_FAR_GAP_MS at most.
        constexpr uint32 LIFT_WAIT_MS = 5 * MINUTE * IN_MILLISECONDS;
        bool const ridingLift = transport && transport->IsStaticTransport();
        GameObjectTemplate const* dock = waitingAtDock ? sObjectMgr->GetGameObjectTemplate(dockEntry) : nullptr;
        if (ridingLift || (dock && dock->type == GAMEOBJECT_TYPE_TRANSPORT))
        {
            botAI->rpgInfo.liftWaitMs += std::min(gap, MOVE_FAR_GAP_MS);
            if (botAI->rpgInfo.liftWaitMs >= LIFT_WAIT_MS)
            {
                botAI->rpgInfo.liftWaitMs = 0;
                return TeleportStuckBot(dest, Acore::StringFormat("waited too long {} lift {}",
                                                                  ridingLift ? "on" : "for",
                                                                  ridingLift ? transport->GetEntry() : dockEntry));
            }
        }
        else
            botAI->rpgInfo.liftWaitMs = 0;

        return MoveTo2(dest);
    }

    // stuck check
    NewRpgInfo& info = botAI->rpgInfo;
    float disToDest = bot->GetDistance(dest);
    // Require a meaningful improvement (5yd) to reset the stuck counter.
    // The old 1yd threshold was small enough that bots oscillating back
    // and forth around an obstacle would keep "making progress" forever
    // and never trigger the teleport recovery below.
    if (disToDest + 5.0f < info.nearestMoveFarDis)
    {
        info.nearestMoveFarDis = disToDest;
        info.stuckTs = getMSTime();
        info.stuckAttempts = 0;
        info.liftWaitMs = 0;
    }
    else if (!inCombat)
    {
        bool const samePlace = WorldPosition(bot).sqDistance(info.stuckFromPos) < 10.0f * 10.0f;
        if (++info.stuckAttempts == 1)
        {
            info.stuckFromPos = WorldPosition(bot);
            info.stuckFromMs = getMSTime();
            info.stuckNearMs = 0;
        }
        else if (samePlace)
            info.stuckNearMs += std::min(gap, MOVE_FAR_GAP_MS);

        // No meaningful progress toward dest for `stuckTime`: fall back to teleporting directly so the bot can get on
        // with its RPG objective instead of oscillating indefinitely.
        bool const stuckByTime = info.stuckAttempts >= 5 && GetMSTimeDiffToNow(info.stuckTs) >= stuckTime;
        // The gap rule above keeps the stuck time of a bot called seldom (a throttled bot) near zero: MOVE_FAR_TRIES
        // calls within 10 yd of the first, over stuckTime or more, also count.
        constexpr uint32 MOVE_FAR_TRIES = 20;
        bool const stuckByTries = info.stuckAttempts >= MOVE_FAR_TRIES &&
                                  GetMSTimeDiffToNow(info.stuckFromMs) >= stuckTime && samePlace;
        // A bot that stands still right under, over or next to its goal has walked as far as the ground goes: the goal
        // is on a rock, in a flooded room or on a ledge without a way up. It needs no long wait to know that.
        constexpr float NEAR_GOAL_DISTANCE = 60.0f;
        constexpr uint32 NEAR_GOAL_STUCK_MS = 25 * IN_MILLISECONDS;
        bool const stuckNearGoal = info.stuckAttempts >= 5 && samePlace && info.stuckNearMs >= NEAR_GOAL_STUCK_MS &&
                                   bot->GetExactDist2d(dest.GetPositionX(), dest.GetPositionY()) <= NEAR_GOAL_DISTANCE;
        if (stuckByTime || stuckByTries || stuckNearGoal)
        {
            info.stuckTs = getMSTime();
            info.stuckAttempts = 0;
            return TeleportStuckBot(dest, stuckNearGoal ? "stuck close to its goal"
                                          : stuckByTime ? "stuck when moving far"
                                                        : "stuck when moving far (tries)");
        }
    }
    return MoveTo2(dest);
}

bool NewRpgBaseAction::TeleportStuckBot(WorldPosition const& dest, std::string const& reason)
{
    AreaTableEntry const* entry = sAreaTableStore.LookupEntry(bot->GetZoneId());
    std::string zone_name = PlayerbotAI::GetLocalizedAreaName(entry);
    LOG_DEBUG("playerbots", "[New RPG] Teleport {} from ({},{},{},{}) to ({},{},{},{}) as it {} - Zone: {} ({})",
              bot->GetName(), bot->GetPositionX(), bot->GetPositionY(), bot->GetPositionZ(), bot->GetMapId(),
              dest.GetPositionX(), dest.GetPositionY(), dest.GetPositionZ(), dest.GetMapId(), reason, bot->GetZoneId(),
              zone_name);
    bot->RemoveAurasWithInterruptFlags(AURA_INTERRUPT_FLAG_TELEPORTED | AURA_INTERRUPT_FLAG_CHANGE_MAP);
    return bot->GetMovementMgr().TeleportTo(dest);
}

bool NewRpgBaseAction::MoveWorldObjectTo(ObjectGuid guid, float distance)
{
    if (IsWaitingForLastMove(MovementPriority::MOVEMENT_NORMAL))
        return false;

    WorldObject* object = botAI->GetWorldObject(guid);
    if (!object)
        return false;
    float x = object->GetPositionX();
    float y = object->GetPositionY();
    float z = object->GetPositionZ();
    float mapId = object->GetMapId();
    float angle = 0.f;

    if (!object->ToUnit() || !object->ToUnit()->isMoving())
        angle = object->GetAngle(bot) + (M_PI * irand(-25, 25) / 100.0);  // Closest 45 degrees towards the target
    else
        angle = object->GetOrientation() +
                (M_PI * irand(-25, 25) / 100.0);  // 45 degrees infront of target (leading it's movement)

    float rnd = rand_norm();
    x += cos(angle) * distance * rnd;
    y += sin(angle) * distance * rnd;
    if (!object->GetMap()->CheckCollisionAndGetValidCoords(object, object->GetPositionX(), object->GetPositionY(),
                                                           object->GetPositionZ(), x, y, z))
    {
        x = object->GetPositionX();
        y = object->GetPositionY();
        z = object->GetPositionZ();
    }
    return MoveTo(mapId, x, y, z, false, false, false, true);
}

bool NewRpgBaseAction::MoveRandomNear(float moveStep, MovementPriority priority, WorldObject*)
{
    PerformanceData* perfData = nullptr;
    if (sPerfMonitor.IsEnabled())
    {
        static thread_local PerformanceData* data = sPerfMonitor.acquire(PERF_MON_TOTAL, "NewRpg MoveRandomNear");
        perfData = data;
    }
    PerfMonitorScope perfScope(perfData);

    if (IsWaitingForLastMove(priority))
        return false;

    Map* map = bot->GetMap();
    const float x = bot->GetPositionX();
    const float y = bot->GetPositionY();
    const float z = bot->GetPositionZ();
    // Previously: attempts = 1. A single random sample often landed in
    // water / blocked geometry / unreachable poly, the function returned
    // false, and the caller had no fallback — bot stood still. Retry a
    // handful of times with a fresh distance each loop so a bad roll
    // doesn't lock the bot in place.
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        float distance = (0.4f + rand_norm() * 0.6f) * moveStep;
        float angle = (float)rand_norm() * 2 * static_cast<float>(M_PI);
        float dx = x + distance * cos(angle);
        float dy = y + distance * sin(angle);
        float dz = z;

        // The reach check rejects a spot the bot cannot walk to in a straight line and pulls one behind a wall in
        // front of it; the move then searches its own path, so a path search here would only repeat that work.
        if (!map->CanReachPositionAndGetValidCoords(bot, dx, dy, dz))
            continue;

        if (map->IsInWater(bot->GetPhaseMask(), dx, dy, dz, bot->GetCollisionHeight()))
            continue;

        bool moved = MoveTo(bot->GetMapId(), dx, dy, dz, false, false, false, true, priority);
        if (moved)
            return true;
    }

    return false;
}

/// @TODO: Fix redundant code
/// Quest related method refer to TalkToQuestGiverAction.h
bool NewRpgBaseAction::InteractWithNpcOrGameObjectForQuest(ObjectGuid guid)
{
    WorldObject* object = ObjectAccessor::GetWorldObject(*bot, guid);
    if (!object || !bot->CanInteractWithQuestGiver(object))
        return false;

    // Creature* creature = bot->GetNPCIfCanInteractWith(guid, UNIT_NPC_FLAG_NONE);
    // if (creature)
    // {
    //     WorldPacket packet(CMSG_GOSSIP_HELLO);
    //     packet << guid;
    //     bot->GetSession()->HandleGossipHelloOpcode(packet);
    // }

    bot->PrepareQuestMenu(guid);
    QuestMenu const& menu = bot->PlayerTalkClass->GetQuestMenu();
    if (menu.Empty())
        return true;

    for (uint8 idx = 0; idx < menu.GetMenuItemCount(); idx++)
    {
        QuestMenuItem const& item = menu.GetItem(idx);
        Quest const* quest = sObjectMgr->GetQuestTemplate(item.QuestId);
        if (!quest)
            continue;

        if (IsQuestAcceptableFromMenu(item.QuestId, quest))
        {
            AcceptQuest(quest, guid);
            if (botAI->GetMaster())
                botAI->TellMasterNoFacing(PlayerbotTextMgr::instance().GetBotTextOrDefault(
                    "new_rpg_quest_accepted",
                    "Quest accepted %quest",
                    {{"%quest", ChatHelper::FormatQuest(quest)}}));
            BroadcastHelper::BroadcastQuestAccepted(botAI, bot, quest);
            botAI->RecordQuestAccepted(quest->GetQuestId());
            LOG_DEBUG("playerbots", "[New RPG] {} accept quest {}", bot->GetName(), quest->GetQuestId());
        }
        // DarkChaos: the menu also lists a finished quest at its giver. If somebody else takes it, the server refuses the
        // hand-in; it was still announced and counted as rewarded.
        if (object->hasInvolvedQuest(item.QuestId) && bot->GetQuestStatus(item.QuestId) == QUEST_STATUS_COMPLETE &&
            bot->CanRewardQuest(quest, 0, false))
        {
            TurnInQuest(quest, guid);
            if (botAI->GetMaster())
                botAI->TellMasterNoFacing(PlayerbotTextMgr::instance().GetBotTextOrDefault(
                    "new_rpg_quest_rewarded",
                    "Quest rewarded %quest",
                    {{"%quest", ChatHelper::FormatQuest(quest)}}));
            BroadcastHelper::BroadcastQuestTurnedIn(botAI, bot, quest);
            botAI->RecordQuestRewarded(quest->GetQuestId());
            LOG_DEBUG("playerbots", "[New RPG] {} turned in quest {}", bot->GetName(), quest->GetQuestId());
        }
    }
    return true;
}

bool NewRpgBaseAction::IsWithinInteractionDist(Object* questGiver)
{
    // This is a variant of Player::CanInteractWithQuestGiver
    // that only keep the distance check
    switch (questGiver->GetTypeId())
    {
        case TYPEID_UNIT:
        {
            ObjectGuid guid = questGiver->GetGUID();
            // unit checks
            if (!guid)
                return false;

            // exist (we need look pets also for some interaction (quest/etc)
            Creature* creature = ObjectAccessor::GetCreatureOrPetOrVehicle(*bot, guid);
            if (!creature)
                return false;

            if (!creature->IsWithinDistInMap(bot, INTERACTION_DISTANCE))
                return false;

            return true;
        }
        case TYPEID_GAMEOBJECT:
        {
            ObjectGuid guid = questGiver->GetGUID();
            if (GameObject* go = bot->GetMap()->GetGameObject(guid))
            {
                if (go->IsWithinDistInMap(bot))
                {
                    return true;
                }
            }
            return false;
        }
        // case TYPEID_PLAYER:
        //     return bot->IsAlive() && questGiver->ToPlayer()->IsAlive();
        // case TYPEID_ITEM:
        //     return bot->IsAlive();
        default:
            break;
    }
    return false;
}

bool NewRpgBaseAction::AcceptQuest(Quest const* quest, ObjectGuid guid)
{
    WorldPacket p(CMSG_QUESTGIVER_ACCEPT_QUEST);
    uint32 unk1 = 0;
    p << guid << quest->GetQuestId() << unk1;
    p.rpos(0);
    bot->GetSession()->HandleQuestgiverAcceptQuestOpcode(p);

    return true;
}

bool NewRpgBaseAction::TurnInQuest(Quest const* quest, ObjectGuid guid)
{
    uint32 questID = quest->GetQuestId();

    if (bot->GetQuestRewardStatus(questID))
    {
        return false;
    }

    if (!bot->CanRewardQuest(quest, false))
    {
        return false;
    }

    bot->PlayDistanceSound(621);

    WorldPacket p(CMSG_QUESTGIVER_CHOOSE_REWARD);
    p << guid << quest->GetQuestId();
    if (quest->GetRewChoiceItemsCount() <= 1)
    {
        p << 0;
        bot->GetSession()->HandleQuestgiverChooseRewardOpcode(p);
    }
    else
    {
        uint32 bestId = BestRewardIndex(quest);
        p << bestId;
        bot->GetSession()->HandleQuestgiverChooseRewardOpcode(p);
    }

    return true;
}

uint32 NewRpgBaseAction::BestRewardIndex(Quest const* quest)
{
    ItemIds returnIds;
    ItemUsage bestUsage = ITEM_USAGE_NONE;
    if (quest->GetRewChoiceItemsCount() <= 1)
        return 0;
    else
    {
        for (uint8 i = 0; i < quest->GetRewChoiceItemsCount(); ++i)
        {
            ItemUsage usage = AI_VALUE2(ItemUsage, "item usage", quest->RewardChoiceItemId[i]);
            if (usage == ITEM_USAGE_EQUIP || usage == ITEM_USAGE_REPLACE)
                bestUsage = ITEM_USAGE_EQUIP;
            else if (usage == ITEM_USAGE_BAD_EQUIP && bestUsage != ITEM_USAGE_EQUIP)
                bestUsage = usage;
            else if (usage != ITEM_USAGE_NONE && bestUsage == ITEM_USAGE_NONE)
                bestUsage = usage;
        }
        StatsWeightCalculator calc(bot);
        uint32 best = 0;
        float bestScore = 0;
        for (uint8 i = 0; i < quest->GetRewChoiceItemsCount(); ++i)
        {
            ItemUsage usage = AI_VALUE2(ItemUsage, "item usage", quest->RewardChoiceItemId[i]);
            if (usage == bestUsage || usage == ITEM_USAGE_REPLACE)
            {
                uint32 const itemId = quest->RewardChoiceItemId[i];
                ItemTemplate const* rewardProto = sObjectMgr->GetItemTemplate(itemId);
                uint8 rewardSlot = NULL_SLOT;
                if (rewardProto)
                    rewardSlot = botAI->FindEquipSlot(rewardProto, NULL_SLOT, true);
                float score = calc.CalculateItem(itemId, 0, rewardSlot);
                if (score > bestScore)
                {
                    bestScore = score;
                    best = i;
                }
            }
        }
        return best;
    }
}

bool NewRpgBaseAction::OrganizeQuestLog()
{
    // DarkChaos: a bot fills only the slots of a stock client. The slots after them belong to clients that
    // negotiated the extended quest log, and counting those as free kept this clean-up from ever running.
    uint16 const capacity = bot->GetSession()->HasExtendedQuestLog() ? MAX_QUEST_LOG_SIZE : CLIENT_QUEST_LOG_SIZE;
    int32 freeSlotNum = 0;

    for (uint16 i = 0; i < capacity; ++i)
    {
        uint32 questId = bot->GetQuestSlotQuestId(i);
        if (!questId)
            freeSlotNum++;
    }

    // it's ok if we have two more free slots
    if (freeSlotNum >= 2)
        return false;

    // DarkChaos: with nothing left to drop the log stays full until a turn-in. Do not walk it on every call.
    NewRpgInfo& rpgInfo = botAI->rpgInfo;
    if (rpgInfo.questLogOrganizedAt && GetMSTimeDiffToNow(rpgInfo.questLogOrganizedAt) < questLogOrganizeGap)
        return false;
    rpgInfo.questLogOrganizedAt = getMSTime();

    auto dropSlot = [&](uint16 slot, Quest const* quest, QuestDropReason reason) -> bool
    {
        LOG_DEBUG("playerbots", "[New RPG] {} drop quest {}", bot->GetName(), quest->GetQuestId());
        WorldPacket packet(CMSG_QUESTLOG_REMOVE_QUEST);
        packet << (uint8)slot;
        WorldPackets::Quest::QuestLogRemoveQuest removeQuest(std::move(packet));
        removeQuest.Read();
        bot->GetSession()->HandleQuestLogRemoveQuest(removeQuest);
        if (bot->GetQuestSlotQuestId(slot) != 0)
            return false;

        if (botAI->GetMaster())
            botAI->TellMasterNoFacing(PlayerbotTextMgr::instance().GetBotTextOrDefault(
                "new_rpg_quest_dropped",
                "Quest dropped %quest",
                {{"%quest", ChatHelper::FormatQuest(quest)}}));
        botAI->RecordQuestDropped(quest->GetQuestId(), reason);
        return true;
    };

    // remove quests that not worth doing or not capable of doing
    for (uint16 i = 0; i < MAX_QUEST_LOG_SIZE; ++i)
    {
        uint32 questId = bot->GetQuestSlotQuestId(i);
        if (!questId)
            continue;

        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        bool const worthDoing = NewRpgHelpers::IsQuestWorthDoing(bot, quest);
        bool const capableDoing = NewRpgHelpers::IsQuestCapableDoing(bot, quest);
        bool const failed = bot->GetQuestStatus(questId) == QUEST_STATUS_FAILED;
        if (!worthDoing || !capableDoing || failed)
        {
            QuestDropReason const reason = !worthDoing    ? QuestDropReason::NotWorth
                                           : !capableDoing ? QuestDropReason::NotCapable
                                                           : QuestDropReason::Failed;
            if (dropSlot(i, quest, reason) && i < capacity)
                ++freeSlotNum;
        }
    }

    if (freeSlotNum < 2)
    {
        // Skip the scan when the quest log did not change since the last scan. A quest the bot gave up on counts as a
        // change (DarkChaos): it goes first below.
        uint64 logKey = PressureLogHashOffset;
        for (uint16 i = 0; i < MAX_QUEST_LOG_SIZE; ++i)
        {
            uint32 const questId = bot->GetQuestSlotQuestId(i);
            logKey ^= questId;
            logKey *= PressureLogHashPrime;
            logKey ^= IsQuestGivenUp(questId);
            logKey *= PressureLogHashPrime;
        }

        if (rpgInfo.pressureLogKey == logKey)
            return true;

        rpgInfo.pressureLogKey = logKey;
    }

    // DarkChaos: a finished quest the bot can still hand in from where it is stays, so the work is not thrown away. A
    // quest it already failed to hand in is not kept.
    auto const awaitsTurnIn = [this](uint32 questId)
    {
        if (bot->GetQuestStatus(questId) != QUEST_STATUS_COMPLETE || IsQuestGivenUp(questId))
            return false;

        std::vector<POIInfo> poiInfo;
        return GetQuestPOIPosAndObjectiveIdx(questId, poiInfo, true);
    };

    while (freeSlotNum < 2)
    {
        uint16 worstSlot = MAX_QUEST_LOG_SIZE;
        float worstRank = -1.0f;
        for (uint16 i = 0; i < capacity; ++i)
        {
            uint32 questId = bot->GetQuestSlotQuestId(i);
            if (!questId)
                continue;

            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            // Never drop sort quests (class, profession, holiday).
            if (quest->GetZoneOrSort() < 0)
                continue;

            float const rank = GetQuestPressureRank(quest);
            if (rank > worstRank && !awaitsTurnIn(questId))
            {
                worstRank = rank;
                worstSlot = i;
            }
        }

        if (worstSlot == MAX_QUEST_LOG_SIZE)
            break;

        Quest const* worstQuest = sObjectMgr->GetQuestTemplate(bot->GetQuestSlotQuestId(worstSlot));
        if (!dropSlot(worstSlot, worstQuest, QuestDropReason::LogFull))
            break;

        // If the bot can accept the quest again, it accepts and drops it in a loop.
        botAI->SetLowPriorityQuest(worstQuest->GetQuestId());
        freeSlotNum++;
    }

    return true;
}

// DarkChaos: a bot gives a quest up after five minutes without progress. Often it finds the rest on its way to other
// quests, but the finished quest stayed given up: never handed in on purpose, and the first to go from a full log (up
// to 155 of 1,787 on 2026-12-26). Once finished it counts again, unless the hand-in itself failed.
bool NewRpgBaseAction::IsQuestGivenUp(uint32 questId)
{
    if (!botAI->IsLowPriorityQuest(questId))
        return false;

    return bot->GetQuestStatus(questId) != QUEST_STATUS_COMPLETE || botAI->rpgInfo.failedTurnIns.count(questId);
}

float NewRpgBaseAction::GetQuestPressureRank(Quest const* quest)
{
    uint32 const questId = quest->GetQuestId();
    if (IsQuestGivenUp(questId))
        return std::numeric_limits<float>::max();

    // Use x/y only: a height lookup can load the terrain of a far grid.
    bool const complete = bot->GetQuestStatus(questId) == QUEST_STATUS_COMPLETE;
    float nearest = std::numeric_limits<float>::max();
    bool hasOtherMapPoi = false;
    if (QuestPOIVector const* pois = sObjectMgr->GetQuestPOIVector(questId))
    {
        for (QuestPOI const& poi : *pois)
        {
            // A completed quest uses only its turn-in POI (ObjectiveIndex -1).
            if ((complete && poi.ObjectiveIndex != -1) || poi.points.empty())
                continue;

            if (!IsPoiOnBotMap(poi.MapId))
            {
                hasOtherMapPoi = true;
                continue;
            }

            float dx = 0.0f, dy = 0.0f;
            for (QuestPOIPoint const& point : poi.points)
            {
                dx += point.x;
                dy += point.y;
            }
            nearest = std::min(nearest, bot->GetDistance2d(dx / poi.points.size(), dy / poi.points.size()));
        }
    }

    if (nearest < std::numeric_limits<float>::max())
        return nearest;

    // DarkChaos: many quests of the leveling continents have no POI. Their spawns tell where they are done.
    std::vector<POIInfo> spawns;
    if (GetCraterQuestlinePos(quest, spawns, true) || GetDCQuestSpawnPos(quest, spawns, true))
    {
        for (POIInfo const& spawn : spawns)
            nearest = std::min(nearest, bot->GetDistance2d(spawn.pos.x, spawn.pos.y));
        return nearest;
    }

    return hasOtherMapPoi ? CrossMapPoiRank : NoPointRank;
}

bool NewRpgBaseAction::SearchQuestGiverAndAcceptOrReward()
{
    OrganizeQuestLog();
    ObjectGuid npcOrGo = AI_VALUE(ObjectGuid, "new rpg quest giver");
    if (!npcOrGo)
        return false;

    WorldObject* object = ObjectAccessor::GetWorldObject(*bot, npcOrGo);
    if (!object)
        return false;

    NewRpgInfo& info = botAI->rpgInfo;
    if (info.questGiver != npcOrGo || GetMSTimeDiffToNow(info.questGiverLastTry) > questGiverRetryGap)
    {
        info.questGiver = npcOrGo;
        info.questGiverSince = getMSTime();
    }
    info.questGiverLastTry = getMSTime();

    // Unreachable, or an offer the interaction never clears: let the status action and grinding resume.
    if (GetMSTimeDiffToNow(info.questGiverSince) > questGiverGiveUpTime)
    {
        LOG_DEBUG("playerbots", "[New RPG] {} gives up on quest giver {}", bot->GetName(), npcOrGo.ToString());
        info.ignoredQuestGivers.insert(npcOrGo);
        info.questGiver.Clear();
        return false;
    }

    if (bot->CanInteractWithQuestGiver(object))
    {
        InteractWithNpcOrGameObjectForQuest(npcOrGo);
        SetNextMovementDelay(questGiverStayTime, MovementPriority::MOVEMENT_NORMAL);
        return true;
    }
    return MoveWorldObjectTo(npcOrGo);
}

bool NewRpgBaseAction::IsQuestAcceptableFromMenu(uint32 questId, Quest const* quest)
{
    if (botAI->IsLowPriorityQuest(questId))
        return false;

    return bot->GetQuestStatus(questId) == QUEST_STATUS_NONE && bot->CanTakeQuest(quest, false) &&
           bot->CanAddQuest(quest, false) && NewRpgHelpers::IsQuestWorthDoing(bot, quest) &&
           NewRpgHelpers::IsQuestCapableDoing(bot, quest);
}

static std::vector<float> GenerateRandomWeights(int n)
{
    std::vector<float> weights(n);
    float sum = 0.0;

    for (int i = 0; i < n; ++i)
    {
        weights[i] = rand_norm();
        sum += weights[i];
    }
    for (int i = 0; i < n; ++i)
    {
        weights[i] /= sum;
    }
    return weights;
}

uint32 NewRpgBaseAction::GetQuestProgress(QuestStatusData const& status)
{
    uint32 progress = status.Explored;
    for (uint16 const count : status.CreatureOrGOCount)
        progress += count;
    for (uint16 const count : status.ItemCount)
        progress += count;

    return progress;
}

uint32 NewRpgBaseAction::GetGoalsPutOff(uint32 questId, QuestStatusData const& status)
{
    return goalsPutOffQuest == questId && goalsPutOffProgress == GetQuestProgress(status) ? goalsPutOff : 0;
}

// DarkChaos: some goals count only after another one of the quest. The fires of Nursing the Wounds go out only for who
// took the totem first, but nine of its ten points lie at the fires: bots stood there for five minutes and gave the
// quest up. A goal without progress is put off now, and the quest given up when no open goal is left to try.
bool NewRpgBaseAction::PutGoalOff(Quest const* quest, QuestStatusData const& status, int32 objectiveIdx)
{
    if (objectiveIdx < 0 || objectiveIdx >= QUEST_OBJECTIVES_COUNT + QUEST_ITEM_OBJECTIVES_COUNT)
        return false;

    // A goal that comes up a second time was the only one left to go to.
    uint32 const before = GetGoalsPutOff(quest->GetQuestId(), status);
    if (before & (1u << objectiveIdx))
        return false;

    uint32 const putOff = before | (1u << objectiveIdx);
    bool otherGoal = false;
    for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
        if (quest->RequiredNpcOrGo[i] && status.CreatureOrGOCount[i] < quest->RequiredNpcOrGoCount[i])
            otherGoal |= !(putOff & (1u << i));
    for (uint32 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
        if (quest->RequiredItemId[i] && status.ItemCount[i] < quest->RequiredItemCount[i])
            otherGoal |= !(putOff & (1u << (QUEST_OBJECTIVES_COUNT + i)));

    goalsPutOffQuest = otherGoal ? quest->GetQuestId() : 0;
    goalsPutOff = putOff;
    goalsPutOffProgress = GetQuestProgress(status);
    return otherGoal;
}

bool NewRpgBaseAction::AddQuestPoi(uint32 questId, QuestPOI const& qPoi, std::vector<POIInfo>& poiInfo,
                                   std::vector<POIInfo>& otherZone, float range)
{
    if (qPoi.points.empty())
        return false;

    float dx = 0.0f, dy = 0.0f;
    std::vector<float> weights = GenerateRandomWeights(qPoi.points.size());
    for (size_t i = 0; i < qPoi.points.size(); i++)
    {
        QuestPOIPoint const& point = qPoi.points[i];
        dx += point.x * weights[i];
        dy += point.y * weights[i];
    }

    if (bot->GetDistance2d(dx, dy) >= range)
        return false;

    // DarkChaos: the ground height under the point is the top surface. A turn-in in a cave, a cellar or a building
    // under a hill stands far below it (Tracker Val'zij 200 yd, Bruor Ironbane 159 yd), so the bot waited on the hill
    // over its head and gave up after five minutes. Go to the turn-in's own spawn when one stands at the point.
    std::optional<float> spawnZ;
    if (qPoi.ObjectiveIndex == -1)
        if (WorldPosition const* ender = DCQuestSpawnIndex::FindEnderNear(
                questId, bot->GetMapId(), DCQuestSpawnIndex::GetQuestPhaseMask(bot), dx, dy, turnInSpawnRadius))
        {
            dx = ender->GetPositionX();
            dy = ender->GetPositionY();
            spawnZ = ender->GetPositionZ();
        }

    float const dz =
        spawnZ ? *spawnZ : std::max(bot->GetMap()->GetHeight(dx, dy, MAX_HEIGHT), bot->GetMap()->GetWaterLevel(dx, dy));
    if (dz == INVALID_HEIGHT || dz == VMAP_INVALID_HEIGHT_VALUE)
        return false;

    uint32 const zoneId = bot->GetMap()->GetZoneId(bot->GetPhaseMask(), dx, dy, dz);
    (IsInBotZone(zoneId) ? poiInfo : otherZone).push_back({{dx, dy}, qPoi.ObjectiveIndex, spawnZ});
    return true;
}

bool NewRpgBaseAction::GetQuestPOIPosAndObjectiveIdx(uint32 questId, std::vector<POIInfo>& poiInfo, bool toComplete)
{
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
    if (!quest)
        return false;

    if (GetCraterQuestlinePos(quest, poiInfo, toComplete))
        return true;

    QuestPOIVector const* poiVector = sObjectMgr->GetQuestPOIVector(questId);
    if (!poiVector)
        return GetDCQuestSpawnPos(quest, poiInfo, toComplete);

    // DarkChaos: a quest can stand in a log slot without a status (at() threw and stopped the server, 2026-12-25).
    QuestStatusMap const& statusMap = bot->getQuestStatusMap();
    auto const status = statusMap.find(questId);
    if (status == statusMap.end())
        return false;

    QuestStatusData const& q_status = status->second;

    // DarkChaos: points in another zone, kept for when the bot's own zone and the spawn index have none.
    std::vector<POIInfo> otherZone;

    if (toComplete && q_status.Status == QUEST_STATUS_COMPLETE)
    {
        for (QuestPOI const& qPoi : *poiVector)
        {
            if (!IsPoiOnBotMap(qPoi.MapId))
                continue;

            // not the poi pos to reward quest
            if (qPoi.ObjectiveIndex != -1)
                continue;

            AddQuestPoi(questId, qPoi, poiInfo, otherZone);
        }

        // DarkChaos: AddQuestPoi knows the height of a point where an ender stands that the bot can see. The other
        // points are only used when no such place is known. 97 quests of our maps have no right point at all, and some
        // enders stand somewhere else in a later quest phase: bots waited five minutes and gave a finished quest up.
        auto const noEnder = [](POIInfo const& poi) { return !poi.z; };
        std::vector<POIInfo> bare;
        std::copy_if(poiInfo.begin(), poiInfo.end(), std::back_inserter(bare), noEnder);
        std::erase_if(poiInfo, noEnder);

        if (poiInfo.empty() && GetDCQuestSpawnPos(quest, poiInfo, toComplete))
            return true;

        if (poiInfo.empty())
            poiInfo = std::move(bare);

        // A finished quest is handed in wherever its ender stands. Rejecting a turn-in in the next zone left 19,417
        // finished quests in bot logs at the 11-20 shutdown, 4,244 of them with the ender 100-1,500 yd away.
        if (poiInfo.empty())
            poiInfo = std::move(otherZone);

        return !poiInfo.empty();
    }

    if (q_status.Status != QUEST_STATUS_INCOMPLETE)
        return false;

    // Get incomplete quest objective index
    std::vector<int32> incompleteObjectiveIdx;
    for (int i = 0; i < QUEST_OBJECTIVES_COUNT; i++)
    {
        int32 npcOrGo = quest->RequiredNpcOrGo[i];
        if (!npcOrGo)
            continue;

        if (q_status.CreatureOrGOCount[i] < quest->RequiredNpcOrGoCount[i])
            incompleteObjectiveIdx.push_back(i);
    }
    for (int i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; i++)
    {
        uint32 itemId = quest->RequiredItemId[i];
        if (!itemId)
            continue;

        if (q_status.ItemCount[i] < quest->RequiredItemCount[i])
            incompleteObjectiveIdx.push_back(QUEST_OBJECTIVES_COUNT + i);
    }

    // DarkChaos: an exploration objective is an area trigger, and so is a kill objective that a trigger's SmartAI
    // credits. Upstream never went there, so bots took such quests (The Fargodeep Mine 179 times in one run) and
    // finished none. The trigger itself is the point, at its height; the POIs of such a kill objective only show
    // the area around it (as in SquidBots, Zyth45's CoA fork: CoaWorldQuestTravel.cpp).
    uint32 const triggerObjectives = AddQuestTriggerPois(quest, q_status, poiInfo, false);
    auto const givenByTrigger = [triggerObjectives](int32 idx)
    { return idx < QUEST_OBJECTIVES_COUNT && (triggerObjectives & (1u << idx)); };
    incompleteObjectiveIdx.erase(
        std::remove_if(incompleteObjectiveIdx.begin(), incompleteObjectiveIdx.end(), givenByTrigger),
        incompleteObjectiveIdx.end());

    // DarkChaos: a talk whose option needs the items of the quest comes after them. Bots that went to the creature
    // first found nothing to choose, waited five minutes and gave the quest up (The Death of the Eldest: taken 501
    // times, handed in 122 times).
    auto const waitsForItems = [this, quest](int32 idx)
    {
        return idx < QUEST_OBJECTIVES_COUNT && quest->RequiredNpcOrGo[idx] > 0 &&
               DCQuestTalk::WaitsForItems(bot, static_cast<uint32>(quest->RequiredNpcOrGo[idx]));
    };
    if (!std::all_of(incompleteObjectiveIdx.begin(), incompleteObjectiveIdx.end(), waitsForItems))
        std::erase_if(incompleteObjectiveIdx, waitsForItems);

    uint32 const putOff = GetGoalsPutOff(questId, q_status);
    auto const isPutOff = [putOff](int32 idx) { return (putOff & (1u << idx)) != 0; };
    if (!std::all_of(incompleteObjectiveIdx.begin(), incompleteObjectiveIdx.end(), isPutOff))
        std::erase_if(incompleteObjectiveIdx, isPutOff);

    // Get POIs to go
    auto const addPois = [&](float range)
    {
        for (QuestPOI const& qPoi : *poiVector)
            if (IsPoiOnBotMap(qPoi.MapId) && std::find(incompleteObjectiveIdx.begin(), incompleteObjectiveIdx.end(),
                                                       qPoi.ObjectiveIndex) != incompleteObjectiveIdx.end())
                AddQuestPoi(questId, qPoi, poiInfo, otherZone, range);
    };
    addPois(questPoiRange);

    if (poiInfo.empty() && GetDCQuestSpawnPos(quest, poiInfo, toComplete))
        return true;

    if (poiInfo.empty())
        poiInfo = std::move(otherZone);

    if (!poiInfo.empty())
        return true;

    // DarkChaos: a goal without a spawn (a talk, an item to use, an event) is not in the spawn index, so out of range
    // it had no place at all: 1,600 bots held 2,900 such quests and handed in 40 of 100 they took, against 73 of the
    // others. As for the spawns, the nearest place on the map then, on the maps the index is for.
    std::vector<uint32> const& ownMaps = sPlayerbotAIConfig.DCQuestSpawnMaps;
    if (std::find(ownMaps.begin(), ownMaps.end(), bot->GetMapId()) == ownMaps.end())
        return false;

    otherZone.clear();
    addPois(std::numeric_limits<float>::max());
    poiInfo.insert(poiInfo.end(), otherZone.begin(), otherZone.end());
    if (poiInfo.empty())
        return false;

    POIInfo const nearest = *std::min_element(poiInfo.begin(), poiInfo.end(), [this](POIInfo const& a, POIInfo const& b)
        { return bot->GetDistance2d(a.pos.x, a.pos.y) < bot->GetDistance2d(b.pos.x, b.pos.y); });
    poiInfo = {nearest};
    return true;
}

namespace
{
    using DistanceAndLocation = std::pair<float, WorldLocation>;

    // Candidates in a neighbouring zone are only used when the bot's own zone has none for its level, which
    // happens where a zone split off a larger one (Tiragarde Keep inside Durotar is its own zone here) or
    // where the bot has out-levelled its zone. Walking to one of the closest keeps that trip short.
    WorldPosition SelectNearestLocation(std::vector<DistanceAndLocation>& candidates)
    {
        if (candidates.empty())
            return WorldPosition();

        size_t const pool = std::min<size_t>(candidates.size(), 3);
        std::partial_sort(candidates.begin(), candidates.begin() + pool, candidates.end(),
                          [](DistanceAndLocation const& a, DistanceAndLocation const& b) { return a.first < b.first; });
        return WorldPosition(candidates[urand(0, static_cast<uint32>(pool - 1))].second);
    }
}

WorldPosition NewRpgBaseAction::SelectRandomGrindPos(Player* bot)
{
    std::vector<TravelMgr::GrindSpot> const& spots = sTravelMgr.GetLocsPerLevelCache(bot->GetLevel());
    float hiRange = 500.0f;
    float loRange = 2500.0f;
    if (bot->GetLevel() < 5)
    {
        hiRange /= 3;
        loRange /= 3;
    }
    std::vector<WorldLocation> lo_prepared_locs, hi_prepared_locs;
    std::vector<DistanceAndLocation> otherZoneLocs;

    bool inCity = false;
    if (AreaTableEntry const* zone = sAreaTableStore.LookupEntry(bot->GetZoneId()))
    {
        if (zone->flags & AREA_FLAG_CAPITAL)
            inCity = true;
    }

    uint32 const visiblePhases = DCQuestSpawnIndex::GetQuestPhaseMask(bot) | PHASEMASK_NORMAL;
    for (TravelMgr::GrindSpot const& spot : spots)
    {
        WorldLocation const& loc = spot.loc;
        if (bot->GetMapId() != loc.GetMapId())
            continue;

        // Spawns in a phase the bot is not in (a quest phase it has not reached) are not there for it. Phase 1
        // always counts: only a phase aura of the area takes it away, and the bot may be heading out of that area.
        if (!(spot.phaseMask & visiblePhases))
            continue;

        // Nothing at or beyond loRange is ever picked, so skip it before the zone lookup below.
        float const distance = bot->GetExactDist(loc);
        if (distance >= loRange)
            continue;

        if (!inCity && bot->GetMap()->GetZoneId(bot->GetPhaseMask(), loc.GetPositionX(), loc.GetPositionY(),
                                                loc.GetPositionZ()) != bot->GetZoneId())
        {
            otherZoneLocs.emplace_back(distance, loc);
            continue;
        }

        if (distance < hiRange)
            hi_prepared_locs.push_back(loc);

        lo_prepared_locs.push_back(loc);
    }
    WorldPosition dest{};
    if (urand(1, 100) <= 50 && !hi_prepared_locs.empty())
    {
        uint32 idx = urand(0, hi_prepared_locs.size() - 1);
        dest = hi_prepared_locs[idx];
    }
    else if (!lo_prepared_locs.empty())
    {
        uint32 idx = urand(0, lo_prepared_locs.size() - 1);
        dest = lo_prepared_locs[idx];
    }
    else
        dest = SelectNearestLocation(otherZoneLocs);

    if (dest == WorldPosition())
    {
        LOG_TRACE("playerbots", "[New RPG] Bot {} found no grind pos (level {}, map {}, zone {}, {} spots)",
                  bot->GetName(), bot->GetLevel(), bot->GetMapId(), bot->GetZoneId(), spots.size());
        return dest;
    }

    LOG_DEBUG("playerbots",
              "[New RPG] Bot {} select random grind pos Map:{} X:{} Y:{} Z:{} ({}+{} available in {}, {} other zone)",
              bot->GetName(), dest.GetMapId(), dest.GetPositionX(), dest.GetPositionY(), dest.GetPositionZ(),
              hi_prepared_locs.size(), lo_prepared_locs.size() - hi_prepared_locs.size(), spots.size(),
              otherZoneLocs.size());
    return dest;
}

WorldPosition NewRpgBaseAction::SelectRandomCampPos(Player* bot)
{
    const std::vector<WorldLocation> locs = sTravelMgr.GetTravelHubs(bot);

    bool inCity = false;

    if (AreaTableEntry const* zone = sAreaTableStore.LookupEntry(bot->GetZoneId()))
    {
        if (zone->flags & AREA_FLAG_CAPITAL)
            inCity = true;
    }

    float const range = bot->GetLevel() <= 5 ? 500.0f : 2500.0f;
    std::vector<WorldLocation> prepared_locs;
    std::vector<DistanceAndLocation> otherZoneLocs;
    for (auto& loc : locs)
    {
        if (bot->GetMapId() != loc.GetMapId())
            continue;

        float const distance = bot->GetExactDist(loc);
        if (distance > range)
            continue;

        if (distance < 50.0f)
            continue;

        if (!inCity && bot->GetMap()->GetZoneId(bot->GetPhaseMask(), loc.GetPositionX(), loc.GetPositionY(),
                                                loc.GetPositionZ()) != bot->GetZoneId())
        {
            otherZoneLocs.emplace_back(distance, loc);
            continue;
        }

        prepared_locs.push_back(loc);
    }
    WorldPosition dest{};
    if (!prepared_locs.empty())
    {
        uint32 idx = urand(0, prepared_locs.size() - 1);
        dest = prepared_locs[idx];
    }
    else
        dest = SelectNearestLocation(otherZoneLocs);

    if (dest == WorldPosition())
    {
        LOG_TRACE("playerbots", "[New RPG] Bot {} found no inn keeper pos (level {}, map {}, zone {}, {} hubs)",
                  bot->GetName(), bot->GetLevel(), bot->GetMapId(), bot->GetZoneId(), locs.size());
        return dest;
    }

    LOG_DEBUG("playerbots",
              "[New RPG] Bot {} select random inn keeper pos Map:{} X:{} Y:{} Z:{} ({} available in {}, {} other zone)",
              bot->GetName(), dest.GetMapId(), dest.GetPositionX(), dest.GetPositionY(), dest.GetPositionZ(),
              prepared_locs.size(), locs.size(), otherZoneLocs.size());
    return dest;
}

bool NewRpgBaseAction::SelectRandomFlightTaxiNode(uint32& flightMasterEntry, WorldPosition& flightMasterPos, std::vector<uint32>& path)
{
    TravelMgr::FlightMasterInfo const* info = sTravelMgr.GetNearestFlightMasterInfo(bot);
    if (!info)
        return false;

    std::vector<std::vector<uint32>> availablePaths = sTravelMgr.GetOptimalFlightDestinations(bot);
    if (availablePaths.empty())
        return false;

    flightMasterEntry = info->templateEntry;
    flightMasterPos = info->pos;
    path = availablePaths[urand(0, availablePaths.size() - 1)];
    LOG_DEBUG("playerbots", "[New RPG] Bot {} select random flight taxi node from:{} (node {}) to:{} ({} available)",
              bot->GetName(), flightMasterEntry, path[0], path[path.size() - 1], availablePaths.size());
    return true;
}

bool NewRpgBaseAction::RandomChangeStatus(std::vector<NewRpgStatus> candidateStatus)
{
    if (std::find(candidateStatus.begin(), candidateStatus.end(), RPG_DO_QUEST) != candidateStatus.end() &&
        FollowCraterQuestline())
        return true;

    std::vector<NewRpgStatus> availableStatus;
    uint32 probSum = 0;
    for (NewRpgStatus status : candidateStatus)
    {
        if (sPlayerbotAIConfig.RpgStatusProbWeight[status] == 0)
            continue;

        if (CheckRpgStatusAvailable(status))
        {
            availableStatus.push_back(status);
            probSum += sPlayerbotAIConfig.RpgStatusProbWeight[status];
        }
    }
    // Safety check. Default to "rest" if all RPG weights = 0
    if (availableStatus.empty() || probSum == 0)
    {
        botAI->rpgInfo.ChangeToRest();
        bot->SetStandState(UNIT_STAND_STATE_SIT);
        return true;
    }
    uint32 rand = urand(1, probSum);
    uint32 accumulate = 0;
    NewRpgStatus chosenStatus = RPG_STATUS_END;
    for (NewRpgStatus status : availableStatus)
    {
        accumulate += sPlayerbotAIConfig.RpgStatusProbWeight[status];
        if (accumulate >= rand)
        {
            chosenStatus = status;
            break;
        }
    }

    switch (chosenStatus)
    {
        case RPG_WANDER_RANDOM:
        {
            botAI->rpgInfo.ChangeToWanderRandom();
            return true;
        }
        case RPG_WANDER_NPC:
        {
            botAI->rpgInfo.ChangeToWanderNpc();
            return true;
        }
        case RPG_GO_GRIND:
        {
            // CheckRpgStatusAvailable already picked the destination while building availableStatus.
            if (availableGrindPos != WorldPosition())
            {
                botAI->rpgInfo.ChangeToGoGrind(availableGrindPos);
                return true;
            }
            return false;
        }
        case RPG_GO_CAMP:
        {
            if (availableCampPos != WorldPosition())
            {
                botAI->rpgInfo.ChangeToGoCamp(availableCampPos);
                return true;
            }
            return false;
        }
        case RPG_DO_QUEST:
        {
            // CheckRpgStatusAvailable found no quest to work on, but a giver with one.
            if (Quest const* pickUp = sObjectMgr->GetQuestTemplate(availablePickUpQuest))
            {
                botAI->rpgInfo.ChangeToPickUpQuest(availablePickUpQuest, pickUp, availablePickUpPos);
                LOG_DEBUG("playerbots", "[New RPG] {} goes to pick up quest {}", bot->GetName(), availablePickUpQuest);
                return true;
            }

            std::vector<std::pair<float, uint32>> availableQuests;  // how far away, quest
            std::vector<uint32> worldQuests;
            uint32 nearestTurnIn = 0;
            float turnInDistance = std::numeric_limits<float>::max();
            for (uint8 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            {
                uint32 questId = bot->GetQuestSlotQuestId(slot);
                if (!questId || IsQuestGivenUp(questId) || !DCCraterQuestline::IsPlayable(questId) ||
                    !DCQuestSpawnIndex::IsPlayable(questId, bot->GetMapId()))
                    continue;

                // Kept in the log, but not worked on until the bot is close to its targets' level.
                Quest const* logQuest = sObjectMgr->GetQuestTemplate(questId);
                if (!logQuest || NewRpgHelpers::HasKillTargetAboveBot(bot, logQuest))
                    continue;

                std::vector<POIInfo> poiInfo;
                if (GetQuestPOIPosAndObjectiveIdx(questId, poiInfo, true))
                {
                    float nearestPoint = std::numeric_limits<float>::max();
                    for (POIInfo const& poi : poiInfo)
                        nearestPoint = std::min(nearestPoint, bot->GetDistance2d(poi.pos.x, poi.pos.y));

                    availableQuests.emplace_back(nearestPoint, questId);
                    if (DCWorldQuests::IsForBots(questId))
                        worldQuests.push_back(questId);

                    // It is handed in at the first point (DoCompletedQuest).
                    float const distance = bot->GetDistance2d(poiInfo[0].pos.x, poiInfo[0].pos.y);
                    if (questId != lastTurnInQuest && distance < turnInDistance &&
                        bot->GetQuestStatus(questId) == QUEST_STATUS_COMPLETE)
                    {
                        nearestTurnIn = questId;
                        turnInDistance = distance;
                    }
                }
                else
                    botAI->RecordQuestStuck(questId, bot->GetQuestStatus(questId) == QUEST_STATUS_COMPLETE
                                                         ? QuestStuckReason::NoTurnInPoi
                                                         : QuestStuckReason::NoPoi);
            }
            if (availableQuests.size())
            {
                // DarkChaos: finished quests come first most of the time. Chosen at random among all, they piled up
                // (5.6 of the 20+ quests in a full log), and as OrganizeQuestLog keeps them, every new quest pushed
                // an open one out: 28% of all quests taken were dropped again.
                uint32 questId = SelectNearQuest(availableQuests);
                if (!worldQuests.empty() && urand(1, 100) <= worldQuestFirstChance)
                    questId = worldQuests[urand(0, worldQuests.size() - 1)];
                else if (nearestTurnIn && urand(1, 100) <= turnInFirstChance)
                {
                    questId = nearestTurnIn;
                    lastTurnInQuest = nearestTurnIn;
                }

                Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
                if (quest)
                {
                    botAI->rpgInfo.ChangeToDoQuest(questId, quest);
                    return true;
                }
            }
            return false;
        }
        case RPG_TRAVEL_FLIGHT:
        {
            uint32 flightMasterEntry = 0;
            WorldPosition flightMasterPos;
            std::vector<uint32> path;
            if (SelectRandomFlightTaxiNode(flightMasterEntry, flightMasterPos, path))
            {
                botAI->rpgInfo.ChangeToTravelFlight(flightMasterEntry, flightMasterPos, path);
                return true;
            }
            return false;
        }
        case RPG_DO_GATHER:
        {
            botAI->rpgInfo.ChangeToDoGather();
            return true;
        }
        case RPG_IDLE:
        {
            botAI->rpgInfo.ChangeToIdle();
            return true;
        }
        case RPG_REST:
        {
            botAI->rpgInfo.ChangeToRest();
            bot->SetStandState(UNIT_STAND_STATE_SIT);
            return true;
        }
        case RPG_OUTDOOR_PVP:
        {
            botAI->rpgInfo.ChangeToOutdoorPvp();
            return true;
        }
        default:
        {
            botAI->rpgInfo.ChangeToRest();
            bot->SetStandState(UNIT_STAND_STATE_SIT);
            return true;
        }
    }
    return false;
}

// DarkChaos: the nearest of a few quests drawn at random. A single one, drawn from all, lay 830 yd away on average, and
// bots spent their time on the way (nearest of three: 530 yd; 2,473 bots, 2026-12-25). Never the nearest of all: a bot
// would stay with a quest it makes no headway in, and all bots of a place would be at the same one.
uint32 NewRpgBaseAction::SelectNearQuest(std::vector<std::pair<float, uint32>> const& quests)
{
    std::pair<float, uint32> const* nearest = nullptr;
    for (uint32 draw = 0; draw < questDraws; ++draw)
    {
        std::pair<float, uint32> const& quest = quests[urand(0, quests.size() - 1)];
        if (quest.second == lastNearQuest && quests.size() > 1)
            continue;

        if (!nearest || quest.first < nearest->first)
            nearest = &quest;
    }

    lastNearQuest = nearest ? nearest->second : quests[urand(0, quests.size() - 1)].second;
    return lastNearQuest;
}

bool NewRpgBaseAction::CheckRpgStatusAvailable(NewRpgStatus status)
{
    switch (status)
    {
        case RPG_IDLE:
        case RPG_REST:
            return true;
        case RPG_WANDER_RANDOM:
        {
            Unit* target = AI_VALUE(Unit*, "grind target");
            return target != nullptr;
        }
        case RPG_GO_GRIND:
        {
            availableGrindPos = WorldPosition();
            NewRpgInfo::SelectionFailure& failure = botAI->rpgInfo.grindSelectionFailure;
            if (IsSelectionFailureRecent(failure))
                return false;

            availableGrindPos = SelectRandomGrindPos(bot);
            if (availableGrindPos == WorldPosition())
            {
                RememberSelectionFailure(failure);
                return false;
            }
            return true;
        }
        case RPG_GO_CAMP:
        {
            availableCampPos = WorldPosition();
            NewRpgInfo::SelectionFailure& failure = botAI->rpgInfo.campSelectionFailure;
            if (IsSelectionFailureRecent(failure))
                return false;

            availableCampPos = SelectRandomCampPos(bot);
            if (availableCampPos == WorldPosition())
            {
                RememberSelectionFailure(failure);
                return false;
            }
            return true;
        }
        case RPG_WANDER_NPC:
        {
            GuidVector possibleTargets = AI_VALUE(GuidVector, "possible new rpg targets");
            return possibleTargets.size() >= 3;
        }
        case RPG_DO_QUEST:
        {
            availablePickUpQuest = 0;
            for (uint8 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            {
                uint32 questId = bot->GetQuestSlotQuestId(slot);
                if (!questId || IsQuestGivenUp(questId) || !DCCraterQuestline::IsPlayable(questId) ||
                    !DCQuestSpawnIndex::IsPlayable(questId, bot->GetMapId()))
                    continue;

                // Kept in the log, but not worked on until the bot is close to its targets' level.
                Quest const* logQuest = sObjectMgr->GetQuestTemplate(questId);
                if (!logQuest || NewRpgHelpers::HasKillTargetAboveBot(bot, logQuest))
                    continue;

                std::vector<POIInfo> poiInfo;
                if (GetQuestPOIPosAndObjectiveIdx(questId, poiInfo, true))
                {
                    return true;
                }
            }
            return FindQuestToPickUp();
        }
        case RPG_DO_GATHER:
        {
            if (!botAI->HasSkill(SKILL_HERBALISM) && !botAI->HasSkill(SKILL_MINING))
                return false;

            // No point farming with (nearly) full bags - the loot pipeline
            // can't store the harvest (see StoreLootAction).
            if (AI_VALUE(uint8, "bag space") > 80)
                return false;

            return sGatherNodeMgr.HasUsableNodes(bot);
        }
        case RPG_TRAVEL_FLIGHT:
        {
            if (IsSelectionFailureRecent(botAI->rpgInfo.flightSelectionFailure))
                return false;

            uint32 flightMasterEntry = 0;
            WorldPosition flightMasterPos;
            std::vector<uint32> path;
            return SelectRandomFlightTaxiNode(flightMasterEntry, flightMasterPos, path);
        }
        case RPG_OUTDOOR_PVP:
        {
            if (!bot->IsPvP())
                return false;
            uint32 zoneId = bot->GetZoneId();
            if (zoneId == AREA_NAGRAND)
                return false;

            return bot->GetOutdoorPvP() != nullptr;  // none in the further layers of a map
        }
        default:
            return false;
    }
    return false;
}

bool NewRpgBaseAction::IsSelectionFailureRecent(NewRpgInfo::SelectionFailure const& failure) const
{
    if (!failure.failedAt || GetMSTimeDiffToNow(failure.failedAt) >= selectionFailureRetryTime)
        return false;

    if (failure.mapId != bot->GetMapId() || failure.zoneId != bot->GetZoneId() || failure.level != bot->GetLevel())
        return false;

    return bot->GetExactDist2d(failure.x, failure.y) < selectionFailureRetryDistance;
}

void NewRpgBaseAction::RememberSelectionFailure(NewRpgInfo::SelectionFailure& failure) const
{
    // getMSTime() can be 0 right after it wraps; 0 means "no failure recorded".
    failure.failedAt = std::max<uint32>(getMSTime(), 1);
    failure.mapId = bot->GetMapId();
    failure.zoneId = bot->GetZoneId();
    failure.level = bot->GetLevel();
    failure.x = bot->GetPositionX();
    failure.y = bot->GetPositionY();
}

// DarkChaos: 5% of the bots had no quest to work on where they were (282 of 5,600, 2026-12-26). They gathered, fought
// and went from inn to inn until they passed a giver with a quest for them, some for hours, although the nearest one
// was typically 300 yd away.
bool NewRpgBaseAction::FindQuestToPickUp()
{
    availablePickUpQuest = 0;
    if (IsSelectionFailureRecent(pickUpSelectionFailure))
        return false;

    auto const accept = [this](uint32 questId)
    {
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        return quest && IsQuestAcceptableFromMenu(questId, quest);
    };
    WorldPosition const* giver = DCQuestSpawnIndex::FindStarterNear(
        bot->GetMapId(), DCQuestSpawnIndex::GetQuestPhaseMask(bot), bot->GetTeamId(), bot->GetLevel(),
        bot->GetPositionX(), bot->GetPositionY(),
        bot->GetLevel() <= 5 ? questGiverSearchRangeNewcomer : questGiverSearchRange, accept, availablePickUpQuest);
    if (!giver)
    {
        RememberSelectionFailure(pickUpSelectionFailure);
        return false;
    }

    availablePickUpPos = *giver;
    return true;
}

// DarkChaos: on the crater a bot plays the quests in DCCraterQuestline order instead of picking one from its log
// at random. The earliest questline quest it can act on decides: one waiting at its quest giver sends the bot
// there to take it, one in the log is worked on or turned in. A bot with neither -- between hubs, waiting for a
// level -- falls back to the random choice. Returns true when it changed the status.
bool NewRpgBaseAction::FollowCraterQuestline()
{
    if (!sPlayerbotAIConfig.RpgStatusProbWeight[RPG_DO_QUEST] || !DCCraterQuestline::AppliesTo(bot))
        return false;

    uint32 doQuestId = 0;
    uint32 doRank = DCCraterQuestline::NOT_IN_QUESTLINE;
    for (uint8 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
    {
        uint32 const questId = bot->GetQuestSlotQuestId(slot);
        uint32 const rank = DCCraterQuestline::GetRank(questId);
        if (rank >= doRank || IsQuestGivenUp(questId) || !DCCraterQuestline::IsPlayable(questId))
            continue;

        Quest const* logQuest = sObjectMgr->GetQuestTemplate(questId);
        if (!logQuest || NewRpgHelpers::HasKillTargetAboveBot(bot, logQuest))
            continue;

        std::vector<POIInfo> poiInfo;
        if (GetQuestPOIPosAndObjectiveIdx(questId, poiInfo, true))
        {
            doQuestId = questId;
            doRank = rank;
        }
    }

    // A quest that comes before the earliest one in the log is taken first.
    std::vector<uint32> const& quests = DCCraterQuestline::GetQuests();
    for (uint32 rank = 0; rank < doRank && rank < quests.size(); ++rank)
    {
        Quest const* quest = sObjectMgr->GetQuestTemplate(quests[rank]);
        if (!quest || !CanPickUpCraterQuest(quest))
            continue;

        std::vector<WorldPosition> const& givers = DCCraterQuestline::GetStarterPositions(quest->GetQuestId());
        auto const nearest = std::min_element(givers.begin(), givers.end(),
                                              [this](WorldPosition const& a, WorldPosition const& b)
                                              { return bot->GetExactDist(a) < bot->GetExactDist(b); });

        botAI->rpgInfo.ChangeToPickUpQuest(quest->GetQuestId(), quest, *nearest);
        LOG_DEBUG("playerbots", "[New RPG] {} goes to pick up crater quest {}", bot->GetName(), quest->GetQuestId());
        return true;
    }

    if (!doQuestId)
        return false;

    botAI->rpgInfo.ChangeToDoQuest(doQuestId, sObjectMgr->GetQuestTemplate(doQuestId));
    return true;
}

// DarkChaos: where to go for a crater questline quest, from the spawns rather than quest_poi. A quest is turned in
// at the nearest spawn of its quest ender: quest_poi has no turn-in point for many crater quests, and for "Word for
// Thalindra" it points at the zone-1 one of its two enders. A kill objective is done where its creatures are
// spawned. Returns false, leaving the quest to quest_poi, for any other quest, and once only item objectives are
// left.
bool NewRpgBaseAction::GetCraterQuestlinePos(Quest const* quest, std::vector<POIInfo>& poiInfo, bool toComplete)
{
    uint32 const questId = quest->GetQuestId();
    if (DCCraterQuestline::GetRank(questId) == DCCraterQuestline::NOT_IN_QUESTLINE ||
        !DCCraterQuestline::AppliesTo(bot))
        return false;

    auto const status = bot->getQuestStatusMap().find(questId);
    if (status == bot->getQuestStatusMap().end())
        return false;

    // The nearest `limit` positions, nearest first.
    auto const addNearest = [this, &poiInfo](std::vector<WorldPosition> positions, size_t limit, int32 objectiveIdx)
    {
        size_t const count = std::min(positions.size(), limit);
        std::partial_sort(positions.begin(), positions.begin() + count, positions.end(),
                          [this](WorldPosition const& a, WorldPosition const& b)
                          { return bot->GetExactDist(a) < bot->GetExactDist(b); });
        for (size_t i = 0; i < count; ++i)
            poiInfo.push_back({{positions[i].GetPositionX(), positions[i].GetPositionY()}, objectiveIdx,
                               positions[i].GetPositionZ()});
    };

    if (status->second.Status == QUEST_STATUS_COMPLETE)
    {
        if (!toComplete)
            return false;

        // The quest is turned in at poiInfo[0].
        addNearest(DCCraterQuestline::GetEnderPositions(questId), 1, -1);
        return !poiInfo.empty();
    }

    if (status->second.Status != QUEST_STATUS_INCOMPLETE)
        return false;

    // The caller picks one at random; a few per objective keeps the bot from crossing the crater for a spawn
    // when there are closer ones.
    for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
    {
        if (!quest->RequiredNpcOrGo[i] || status->second.CreatureOrGOCount[i] >= quest->RequiredNpcOrGoCount[i])
            continue;

        addNearest(DCCraterQuestline::GetObjectivePositions(questId, i), 5, static_cast<int32>(i));
    }

    return !poiInfo.empty();
}

bool NewRpgBaseAction::GetDCQuestSpawnPos(Quest const* quest, std::vector<POIInfo>& poiInfo, bool toComplete)
{
    uint32 const questId = quest->GetQuestId();
    uint32 const mapId = bot->GetMapId();
    // spawns of a quest phase the bot has not reached are left out
    uint32 const phaseMask = DCQuestSpawnIndex::GetQuestPhaseMask(bot);
    auto const status = bot->getQuestStatusMap().find(questId);
    if (status == bot->getQuestStatusMap().end())
        return false;

    // The nearest `limit` positions within POI range, nearest first. With none in range, the nearest on the map:
    // the spawns are known to be on this map, and a turn-in or target in a far zone (an Eastern Plaguelands
    // breadcrumb handed in at Light's Hope) is still where the quest has to go.
    auto const addNearest = [this, &poiInfo](std::vector<WorldPosition> const& source, size_t limit, int32 objectiveIdx)
    {
        std::vector<WorldPosition> positions;
        for (WorldPosition const& pos : source)
            if (bot->GetDistance2d(pos.GetPositionX(), pos.GetPositionY()) < 1500.0f)
                positions.push_back(pos);

        if (positions.empty())
            positions = source;

        size_t const count = std::min(positions.size(), limit);
        std::partial_sort(positions.begin(), positions.begin() + count, positions.end(),
                          [this](WorldPosition const& a, WorldPosition const& b)
                          { return bot->GetExactDist(a) < bot->GetExactDist(b); });
        for (size_t i = 0; i < count; ++i)
            poiInfo.push_back({{positions[i].GetPositionX(), positions[i].GetPositionY()},
                               objectiveIdx,
                               positions[i].GetPositionZ()});
    };

    if (status->second.Status == QUEST_STATUS_COMPLETE)
    {
        if (!toComplete)
            return false;

        addNearest(DCQuestSpawnIndex::GetEnderPositions(questId, mapId, phaseMask), 1, -1);
        return !poiInfo.empty();
    }

    if (status->second.Status != QUEST_STATUS_INCOMPLETE)
        return false;

    // Area triggers too, for a quest with no POI. A kill objective a trigger gives is done there, not at its spawns.
    // As for the spawns, the nearest on the map when none is in range, on the maps this index is for: the place to
    // look at of Strange Sources lies 2,450 yd from its giver, and bots kept the quest without ever going there.
    std::vector<uint32> const& ownMaps = sPlayerbotAIConfig.DCQuestSpawnMaps;
    uint32 const triggerObjectives = AddQuestTriggerPois(
        quest, status->second, poiInfo, std::find(ownMaps.begin(), ownMaps.end(), mapId) != ownMaps.end());
    for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
    {
        if (!quest->RequiredNpcOrGo[i] || status->second.CreatureOrGOCount[i] >= quest->RequiredNpcOrGoCount[i] ||
            (triggerObjectives & (1u << i)))
            continue;

        addNearest(DCQuestSpawnIndex::GetObjectivePositions(questId, mapId, i, phaseMask), 5, static_cast<int32>(i));
    }

    // Item objectives: go where the item drops; the grind strategy kills and loots there. The objective index is
    // QUEST_OBJECTIVES_COUNT + i, as for quest POIs, so DoIncompleteQuest checks the item count.
    for (uint32 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
    {
        uint32 const item = quest->RequiredItemId[i];
        if (!item || status->second.ItemCount[i] >= quest->RequiredItemCount[i])
            continue;

        addNearest(DCQuestSpawnIndex::GetItemSourcePositions(item, mapId, phaseMask), 5,
                   static_cast<int32>(QUEST_OBJECTIVES_COUNT + i));
    }

    return !poiInfo.empty();
}

bool NewRpgBaseAction::IsPoiOnBotMap(uint32 poiMapId) const
{
    if (poiMapId == bot->GetMapId())
        return true;

    auto const itr = sPlayerbotAIConfig.DCQuestPoiMapAlias.find(bot->GetMapId());
    return itr != sPlayerbotAIConfig.DCQuestPoiMapAlias.end() && itr->second == poiMapId;
}

uint32 NewRpgBaseAction::AddQuestTriggerPois(Quest const* quest, QuestStatusData const& status,
                                             std::vector<POIInfo>& poiInfo, bool anyDistance)
{
    uint32 inRange = 0;                                     // the objectives with a place in range, one bit each
    std::map<int32, std::pair<float, POIInfo>> outOfRange;  // objective -> its nearest place beyond, and how far
    auto const addPlace = [&](POIInfo const& place)
    {
        float const distance = bot->GetDistance2d(place.pos.x, place.pos.y);
        if (distance < 1500.0f)
        {
            poiInfo.push_back(place);
            inRange |= 1u << place.objectiveIdx;
        }
        else if (anyDistance)
        {
            auto const known = outOfRange.try_emplace(place.objectiveIdx, distance, place).first;
            if (distance < known->second.first)
                known->second = {distance, place};
        }
    };

    for (DCQuestSpawnIndex::QuestTrigger const& questTrigger : DCQuestSpawnIndex::GetQuestTriggers(quest->GetQuestId()))
    {
        int32 const idx = questTrigger.objectiveIdx;
        bool const open = idx == DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX
                              ? quest->HasSpecialFlag(QUEST_SPECIAL_FLAGS_EXPLORATION_OR_EVENT) && !status.Explored
                              : status.CreatureOrGOCount[idx] < quest->RequiredNpcOrGoCount[idx];
        if (!open)
            continue;

        AreaTrigger const* trigger = sObjectMgr->GetAreaTrigger(questTrigger.triggerId);
        if (trigger && trigger->map == bot->GetMapId())
            addPlace({{trigger->x, trigger->y}, idx, trigger->z, questTrigger.triggerId});
    }

    // A creature can give the event as well, by its gossip or to whoever walks up to it (DCQuestTalk).
    if (quest->HasSpecialFlag(QUEST_SPECIAL_FLAGS_EXPLORATION_OR_EVENT) && !status.Explored)
        for (WorldPosition const& pos :
             DCQuestTalk::GetQuestTalkPositions(quest->GetQuestId(), bot->GetMapId(),
                                                DCQuestSpawnIndex::GetQuestPhaseMask(bot)))
            addPlace({{pos.GetPositionX(), pos.GetPositionY()},
                      DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX,
                      pos.GetPositionZ()});

    for (auto const& [idx, place] : outOfRange)
        if (!(inRange & (1u << idx)))
        {
            poiInfo.push_back(place.second);
            inRange |= 1u << idx;
        }

    return inRange & ~(1u << DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX);
}

bool NewRpgBaseAction::IsInBotZone(uint32 zoneId) const
{
    if (zoneId == bot->GetZoneId())
        return true;

    // The terrain's own area, which leaves out the area of a cave model the bot stands in.
    GridTerrainData const* terrain = bot->GetMap()->GetGridTerrainData(bot->GetPositionX(), bot->GetPositionY());
    AreaTableEntry const* area =
        terrain ? sAreaTableStore.LookupEntry(terrain->getArea(bot->GetPositionX(), bot->GetPositionY())) : nullptr;
    return area && zoneId == (area->zone ? area->zone : area->ID);
}

bool NewRpgBaseAction::CanPickUpCraterQuest(Quest const* quest)
{
    uint32 const questId = quest->GetQuestId();
    if (bot->GetQuestStatus(questId) != QUEST_STATUS_NONE || botAI->IsLowPriorityQuest(questId) ||
        DCCraterQuestline::GetStarterPositions(questId).empty())
        return false;

    return bot->CanTakeQuest(quest, false) && bot->CanAddQuest(quest, false) &&
           NewRpgHelpers::IsQuestWorthDoing(bot, quest) && NewRpgHelpers::IsQuestCapableDoing(bot, quest);
}
