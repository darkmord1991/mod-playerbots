/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "NewRpgAction.h"
#include "AreaDefines.h"
#include "BroadcastHelper.h"
#include "ChatHelper.h"
#include "DBCStores.h"
#include "DCQuestSpawnIndex.h"
#include "GameObject.h"
#include "GossipDef.h"
#include "IVMapMgr.h"
#include "Item.h"
#include "MotionMaster.h"
#include "MoveSpline.h"
#include "NewRpgHelpers.h"
#include "NewRpgInfo.h"
#include "NewRpgStrategy.h"
#include "Object.h"
#include "ObjectAccessor.h"
#include "ObjectDefines.h"
#include "ObjectGuid.h"
#include "ObjectMgr.h"
#include "PathGenerator.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "PlayerbotTextMgr.h"
#include "Playerbots.h"
#include "QuestDef.h"
#include "Random.h"
#include "SharedDefines.h"
#include "Spell.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "Timer.h"
#include "TravelMgr.h"
#include "WaypointMovementGenerator.h"
#include "G3D/Vector2.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <list>

void TellRpgStatusAction::WhisperStatusChange(Player* owner, std::string const& statusName)
{
    std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
        RPG_STATUS_CHANGED_KEY, RPG_STATUS_CHANGED_DEFAULT,
        {{"%status", statusName}});
    bot->Whisper(msg, LANG_UNIVERSAL, owner);
}

bool TellRpgStatusAction::Execute(Event event)
{
    Player* owner = event.getOwner();
    if (!owner)
        return false;

    std::string const text = event.getParam();
    if (text.empty())
    {
        std::string out = botAI->rpgInfo.ToString();
        bot->Whisper(out.c_str(), LANG_UNIVERSAL, owner);
        return true;
    }

    Player* master = botAI->GetMaster();
    bool isMaster = master && master->GetGUID() == owner->GetGUID();
    bool isGM = owner->GetSession() && owner->GetSession()->GetSecurity() >= SEC_GAMEMASTER;
    if (!isMaster && !isGM)
    {
        std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
            "rpg_debug_permission_error",
            "Only your master or a GM can change my rpg status.", {});
        bot->Whisper(msg, LANG_UNIVERSAL, owner);
        return false;
    }

    std::string name = text;
    uint32 questId = 0;
    static std::string const doQuestPrefix = "do quest ";
    size_t doQuestPos = text.find(doQuestPrefix);
    if (doQuestPos != std::string::npos)
    {
        name = "do quest";
        std::string idStr = text.substr(doQuestPos + doQuestPrefix.length());
        try
        {
            questId = static_cast<uint32>(std::stoul(idStr));
        }
        catch (std::exception const&)
        {
            questId = 0;
        }
    }

    NewRpgStatus status = NewRpgInfo::StatusFromString(name);
    NewRpgInfo& info = botAI->rpgInfo;

    if (status == RPG_IDLE)
    {
        info.ChangeToIdle();
        WhisperStatusChange(owner, "IDLE");
        return true;
    }
    else if (status == RPG_REST)
    {
        info.ChangeToRest();
        bot->SetStandState(UNIT_STAND_STATE_SIT);
        WhisperStatusChange(owner, "REST");
        return true;
    }
    else if (status == RPG_WANDER_RANDOM)
    {
        info.ChangeToWanderRandom();
        WhisperStatusChange(owner, "WANDER_RANDOM");
        return true;
    }
    else if (status == RPG_WANDER_NPC)
    {
        info.ChangeToWanderNpc();
        WhisperStatusChange(owner, "WANDER_NPC");
        return true;
    }
    else if (status == RPG_GO_GRIND)
    {
        WorldPosition pos = SelectRandomGrindPos(bot);
        if (pos == WorldPosition())
        {
            std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
                "rpg_no_grind_pos_error", "No grind position available.", {});
            bot->Whisper(msg, LANG_UNIVERSAL, owner);
            return false;
        }
        info.ChangeToGoGrind(pos);
        WhisperStatusChange(owner, "GO_GRIND");
        return true;
    }
    else if (status == RPG_GO_CAMP)
    {
        WorldPosition pos = SelectRandomCampPos(bot);
        if (pos == WorldPosition())
        {
            std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
                "rpg_no_camp_pos_error", "No camp position available.", {});
            bot->Whisper(msg, LANG_UNIVERSAL, owner);
            return false;
        }
        info.ChangeToGoCamp(pos);
        WhisperStatusChange(owner, "GO_CAMP");
        return true;
    }
    else if (status == RPG_TRAVEL_FLIGHT)
    {
        uint32 flightMasterEntry = 0;
        WorldPosition flightMasterPos;
        std::vector<uint32> path;
        if (!SelectRandomFlightTaxiNode(flightMasterEntry, flightMasterPos, path))
        {
            std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
                "rpg_no_flight_path_error", "No flight path available.", {});
            bot->Whisper(msg, LANG_UNIVERSAL, owner);
            return false;
        }
        info.ChangeToTravelFlight(flightMasterEntry, flightMasterPos, std::move(path));
        WhisperStatusChange(owner, "TRAVEL_FLIGHT");
        return true;
    }
    else if (status == RPG_OUTDOOR_PVP)
    {
        info.ChangeToOutdoorPvp();
        WhisperStatusChange(owner, "OUTDOOR_PVP");
        return true;
    }
    else if (status == RPG_DO_GATHER)
    {
        if (!botAI->HasSkill(SKILL_HERBALISM) && !botAI->HasSkill(SKILL_MINING))
        {
            std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
                "rpg_gather_no_profession_error", "I have neither Herbalism nor Mining, so I can't gather.", {});
            bot->Whisper(msg, LANG_UNIVERSAL, owner);
            return false;
        }
        info.ChangeToDoGather();
        WhisperStatusChange(owner, "DO_GATHER");
        return true;
    }
    else if (status == RPG_DO_QUEST)
    {
        if (!questId)
        {
            for (uint8 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
            {
                uint32 qid = bot->GetQuestSlotQuestId(slot);
                if (!qid)
                    continue;
                std::vector<POIInfo> poi;
                if (GetQuestPOIPosAndObjectiveIdx(qid, poi, true))
                {
                    questId = qid;
                    break;
                }
            }
        }
        if (!questId)
        {
            std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
                "rpg_no_quest_error", "No quest available; use 'do quest <id>'.", {});
            bot->Whisper(msg, LANG_UNIVERSAL, owner);
            return false;
        }
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        QuestStatus questStatus = bot->GetQuestStatus(questId);
        if (!quest || (questStatus != QUEST_STATUS_INCOMPLETE && questStatus != QUEST_STATUS_COMPLETE))
        {
            std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
                "rpg_invalid_quest_error", "Invalid quest %quest_id",
                {{"%quest_id", std::to_string(questId)}});
            bot->Whisper(msg, LANG_UNIVERSAL, owner);
            return false;
        }
        info.ChangeToDoQuest(questId, quest);
        WhisperStatusChange(owner, "DO_QUEST " + std::to_string(questId));
        return true;
    }

    std::string msg = PlayerbotTextMgr::instance().GetBotTextOrDefault(
        "rpg_unknown_status_error",
        "Unknown rpg status. Options: idle, rest, wander random, wander npc, "
        "go grind, go camp, do quest [<id>], travel flight, outdoor pvp, do gather.", {});
    bot->Whisper(msg, LANG_UNIVERSAL, owner);
    return false;
}

bool StartRpgDoQuestAction::Execute(Event event)
{
    Player* owner = event.getOwner();
    if (!owner)
        return false;

    std::string const text = event.getParam();
    PlayerbotChatHandler ch(owner);
    uint32 questId = ch.extractQuestId(text);
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
    if (quest)
    {
        botAI->rpgInfo.ChangeToDoQuest(questId, quest);
        bot->Whisper("Start to do quest " + std::to_string(questId), LANG_UNIVERSAL, owner);
        return true;
    }
    bot->Whisper("Invalid quest " + text, LANG_UNIVERSAL, owner);
    return false;
}

bool NewRpgStatusUpdateAction::Execute(Event /*event*/)
{
    NewRpgInfo& info = botAI->rpgInfo;
    NewRpgStatus status = info.GetStatus();
    switch (status)
    {
        case RPG_IDLE:
            return RandomChangeStatus({RPG_GO_CAMP, RPG_GO_GRIND, RPG_WANDER_RANDOM, RPG_WANDER_NPC, RPG_DO_QUEST,
                                       RPG_TRAVEL_FLIGHT, RPG_REST, RPG_OUTDOOR_PVP, RPG_DO_GATHER});

        case RPG_GO_GRIND:
        {
            auto& data = std::get<NewRpgInfo::GoGrind>(info.data);
            WorldPosition& originalPos = data.pos;
            assert(data.pos != WorldPosition());
            // GO_GRIND -> WANDER_RANDOM
            if (bot->GetExactDist(originalPos) < 10.0f)
            {
                info.ChangeToWanderRandom();
                return true;
            }
            // DarkChaos: a walk that takes longer than a quest may will not end any more.
            if (info.HasStatusPersisted(statusDoQuestDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            break;
        }
        case RPG_GO_CAMP:
        {
            auto& data = std::get<NewRpgInfo::GoCamp>(info.data);
            WorldPosition& originalPos = data.pos;
            assert(data.pos != WorldPosition());
            // GO_CAMP -> WANDER_NPC
            if (bot->GetExactDist(originalPos) < 10.0f)
            {
                info.ChangeToWanderNpc();
                return true;
            }
            if (info.HasStatusPersisted(statusDoQuestDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            break;
        }
        case RPG_WANDER_RANDOM:
        {
            // WANDER_RANDOM -> IDLE
            if (info.HasStatusPersisted(statusWanderRandomDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            break;
        }
        case RPG_WANDER_NPC:
        {
            if (info.HasStatusPersisted(statusWanderNpcDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            break;
        }
        case RPG_DO_QUEST:
        {
            // DO_QUEST -> IDLE
            if (info.HasStatusPersisted(statusDoQuestDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            break;
        }
        case RPG_TRAVEL_FLIGHT:
        {
            auto& data = std::get<NewRpgInfo::TravelFlight>(info.data);
            if (!data.inFlight && info.HasStatusPersisted(statusDoQuestDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            if (data.inFlight && !bot->IsInFlight())
            {
                if (AI_VALUE(ObjectGuid, "new rpg quest giver").IsEmpty())
                {
                    info.ChangeToIdle();
                    return true;
                }
            }
            break;
        }
        case RPG_REST:
        {
            // REST -> IDLE
            if (info.HasStatusPersisted(statusRestDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            break;
        }
        case RPG_OUTDOOR_PVP:
        {
            if (info.HasStatusPersisted(statusOutDoorPvPDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            break;
        }
        case RPG_DO_GATHER:
        {
            // DO_GATHER -> IDLE
            if (info.HasStatusPersisted(statusDoGatherDuration))
            {
                info.ChangeToIdle();
                return true;
            }
            break;
        }
        default:
            break;
    }
    return false;
}

bool NewRpgGoGrindAction::Execute(Event /*event*/)
{
    if (SearchQuestGiverAndAcceptOrReward())
        return true;
    if (auto* data = std::get_if<NewRpgInfo::GoGrind>(&botAI->rpgInfo.data))
    {
        if (MoveFarTo(data->pos))
            return true;
        // Small nudge so the next tick's MoveFarTo starts from a
        // slightly different position. Kept small so it doesn't look
        // like the bot is abandoning its destination.
        return MoveRandomNear(10.0f);
    }

    return false;
}

bool NewRpgGoCampAction::Execute(Event /*event*/)
{
    if (SearchQuestGiverAndAcceptOrReward())
        return true;

    if (auto* data = std::get_if<NewRpgInfo::GoCamp>(&botAI->rpgInfo.data))
    {
        if (MoveFarTo(data->pos))
            return true;
        return MoveRandomNear(10.0f);
    }

    return false;
}

bool NewRpgWanderRandomAction::Execute(Event /*event*/)
{
    if (SearchQuestGiverAndAcceptOrReward())
        return true;

    return MoveRandomNear();
}

bool NewRpgWanderNpcAction::Execute(Event /*event*/)
{
    if (SearchQuestGiverAndAcceptOrReward())
        return true;

    NewRpgInfo& info = botAI->rpgInfo;
    auto* dataPtr = std::get_if<NewRpgInfo::WanderNpc>(&info.data);
    if (!dataPtr)
        return false;
    auto& data = *dataPtr;
    if (!data.npcOrGo)
    {
        // Prefer a giver with something to accept or reward, else any nearby npc; none -> IDLE
        ObjectGuid npcOrGo = NewRpgHelpers::FindQuestGiver(botAI);
        if (npcOrGo.IsEmpty())
        {
            GuidVector possibleTargets = AI_VALUE(GuidVector, "possible new rpg targets");
            if (!possibleTargets.empty())
            {
                uint32 idx = urand(0, possibleTargets.size() - 1);
                WorldObject* object = ObjectAccessor::GetWorldObject(*bot, possibleTargets[idx]);
                if (object && object->IsInWorld())
                    npcOrGo = object->GetGUID();
            }
        }
        if (npcOrGo.IsEmpty())
        {
            info.ChangeToIdle();
            return true;
        }
        data.npcOrGo = npcOrGo;
        data.lastReach = 0;
        return true;
    }

    WorldObject* object = ObjectAccessor::GetWorldObject(*bot, data.npcOrGo);
    if (object && IsWithinInteractionDist(object))
    {
        if (!data.lastReach)
        {
            data.lastReach = getMSTime();
            if (bot->CanInteractWithQuestGiver(object))
                InteractWithNpcOrGameObjectForQuest(data.npcOrGo);

            if (Creature* creature = object->ToCreature())
            {
                constexpr uint32 MIN_VENDOR_BALANCE = 1000;  // 10 silver

                if (creature->HasNpcFlag(UNIT_NPC_FLAG_VENDOR) && AI_VALUE(bool, "can sell"))
                {
                    botAI->DoSpecificAction("sell", Event("sell", "vendor"), true);

                    // Buying sorts the vendor list through the weight calculator; skip it for
                    // bots without money for cheap consumables.
                    if (bot->GetMoney() >= MIN_VENDOR_BALANCE)
                        botAI->DoSpecificAction("buy", Event("buy", "vendor"), true);
                }

                if (creature->HasNpcFlag(UNIT_NPC_FLAG_REPAIR) && AI_VALUE(bool, "can repair"))
                    botAI->DoSpecificAction("repair", Event("repair"), true);
            }

            return true;
        }

        if (data.lastReach && GetMSTimeDiffToNow(data.lastReach) < npcStayTime)
            return false;

        // has reached the npc for more than `npcStayTime`, select the next target
        data.npcOrGo = ObjectGuid();
        data.lastReach = 0;
    }
    else
    {
        if (MoveWorldObjectTo(data.npcOrGo))
            return true;
        // NPC pathing failed (random offset in a wall, mmap hiccup, etc).
        // Take a small random step so the next tick retries from a
        // different spot instead of staring at the NPC from afar.
        return MoveRandomNear(15.0f);
    }

    return true;
}

namespace
{
// The objects to use for a kill/object objective: the one it asks for (RequiredNpcOrGo < 0), or those whose use gives
// the kill credit it asks for. Empty when there is none.
std::vector<uint32> QuestObjectEntries(Quest const* quest, int32 objectiveIdx)
{
    if (!quest || objectiveIdx < 0 || objectiveIdx >= QUEST_OBJECTIVES_COUNT)
        return {};

    int32 const target = quest->RequiredNpcOrGo[objectiveIdx];
    if (target < 0)
        return {static_cast<uint32>(-target)};

    return target ? DCQuestTalk::GetCreditObjects(static_cast<uint32>(target)) : std::vector<uint32>{};
}

// How close to go for a kill credit a creature gives to whoever walks up to it, 0 for any other objective.
float WalkUpReach(Quest const* quest, int32 objectiveIdx)
{
    if (!quest || objectiveIdx < 0 || objectiveIdx >= QUEST_OBJECTIVES_COUNT)
        return 0.0f;

    int32 const target = quest->RequiredNpcOrGo[objectiveIdx];
    return target > 0 ? DCQuestTalk::GetWalkUpReach(static_cast<uint32>(target)) : 0.0f;
}

// The item's on-use spell, 0 when it has none.
uint32 OnUseSpell(uint32 itemEntry)
{
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemEntry);
    if (!proto)
        return 0;

    for (uint8 i = 0; i < MAX_ITEM_PROTO_SPELLS; ++i)
        if (proto->Spells[i].SpellId > 0 && proto->Spells[i].SpellTrigger == ITEM_SPELLTRIGGER_ON_USE)
            return static_cast<uint32>(proto->Spells[i].SpellId);

    return 0;
}
}  // namespace

bool NewRpgDoQuestAction::Execute(Event /*event*/)
{
    if (SearchQuestGiverAndAcceptOrReward())
        return true;

    NewRpgInfo& info = botAI->rpgInfo;
    auto* dataPtr = std::get_if<NewRpgInfo::DoQuest>(&info.data);
    if (!dataPtr)
        return false;
    auto& data = *dataPtr;
    uint32 questId = data.questId;
    uint8 questStatus = bot->GetQuestStatus(questId);
    if (data.pickUp)
    {
        if (questStatus == QUEST_STATUS_NONE)
            return PickUpQuest(data);

        // Taken: from here on it is done like any quest in the log.
        data.pickUp = false;
        data.pos = WorldPosition();
        data.objectiveIdx = 0;
        data.lastReachPOI = 0;
    }
    switch (questStatus)
    {
        case QUEST_STATUS_INCOMPLETE:
            return DoIncompleteQuest(data);
        case QUEST_STATUS_COMPLETE:
            return DoCompletedQuest(data);
        default:
            break;
    }
    info.ChangeToIdle();
    return true;
}

bool NewRpgDoQuestAction::DoIncompleteQuest(NewRpgInfo::DoQuest& data)
{
    uint32 questId = data.questId;
    if (data.pos != WorldPosition())
    {
        /// @TODO: extract to a new function
        int32 currentObjective = data.objectiveIdx;
        // check if the objective has completed
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        QuestStatusMap const& statusMap = bot->getQuestStatusMap();
        auto const status = statusMap.find(questId);
        if (!quest || status == statusMap.end())
        {
            botAI->rpgInfo.ChangeToIdle();
            return true;
        }

        QuestStatusData const& q_status = status->second;
        bool completed = true;
        if (currentObjective < QUEST_OBJECTIVES_COUNT)
        {
            if (q_status.CreatureOrGOCount[currentObjective] < quest->RequiredNpcOrGoCount[currentObjective])
                completed = false;
        }
        else if (currentObjective < QUEST_OBJECTIVES_COUNT + QUEST_ITEM_OBJECTIVES_COUNT)
        {
            if (q_status.ItemCount[currentObjective - QUEST_OBJECTIVES_COUNT] <
                quest->RequiredItemCount[currentObjective - QUEST_OBJECTIVES_COUNT])
                completed = false;
        }
        else if (currentObjective == DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX && !q_status.Explored)
            completed = false;
        // the current objective is completed, clear and find a new objective later
        if (completed)
        {
            data.lastReachPOI = 0;
            data.pos = WorldPosition();
            data.objectiveIdx = 0;
        }
    }
    if (data.pos == WorldPosition())
    {
        std::vector<POIInfo> poiInfo;
        if (!GetQuestPOIPosAndObjectiveIdx(questId, poiInfo))
        {
            // DarkChaos: a goal was put off and the others have no place to go to: that was the last one to try.
            if (goalsPutOff && goalsPutOffQuest == questId)
            {
                botAI->SetLowPriorityQuest(questId);
                botAI->RecordQuestAbandoned(questId, QuestAbandonReason::NoProgress);
                LOG_DEBUG("playerbots", "[New RPG] {} marked as abandoned quest {}", bot->GetName(), questId);
                botAI->rpgInfo.ChangeToIdle();
                return true;
            }

            // can't find a poi pos to go, stop doing quest for now
            botAI->RecordQuestStuck(questId, QuestStuckReason::NoPoi);
            botAI->rpgInfo.ChangeToIdle();
            return true;
        }
        uint32 rndIdx = urand(0, poiInfo.size() - 1);
        G3D::Vector2 nearestPoi = poiInfo[rndIdx].pos;
        int32 objectiveIdx = poiInfo[rndIdx].objectiveIdx;

        float dx = nearestPoi.x, dy = nearestPoi.y;

        // z = MAX_HEIGHT as we do not know accurate z, unless the position came from a spawn
        float dz = poiInfo[rndIdx].z ? *poiInfo[rndIdx].z
                                     : std::max(bot->GetMap()->GetHeight(dx, dy, MAX_HEIGHT),
                                                bot->GetMap()->GetWaterLevel(dx, dy));

        // double check for GetQuestPOIPosAndObjectiveIdx
        if (dz == INVALID_HEIGHT || dz == VMAP_INVALID_HEIGHT_VALUE)
            return false;

        // DarkChaos: that height is the top surface. When the targets near the point stand in a cave or a mine
        // below it (or on a platform or a ledge above), the bot never fights them: it only attacks within 5 yd of its
        // own height. Nor does it when they stand out of sight. Go to the nearest target spawn then, and always for an
        // object to use or a creature to talk to.
        if (!poiInfo[rndIdx].z)
        {
            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            bool const useObject =
                !QuestObjectEntries(quest, objectiveIdx).empty() ||
                !GetObjectiveTalks(quest, objectiveIdx).empty() || WalkUpReach(quest, objectiveIdx) > 0.0f;
            // Where the point itself gives the credit, a target out of sight is no reason to leave it.
            float const radius =
                useObject ? questObjectSpawnRadius
                : DCQuestSpawnIndex::IsPointGoal(questId, bot->GetMapId(), objectiveIdx) ? objectiveSightRange
                                                                                         : objectiveSpawnRadius;
            WorldPosition const* target = DCQuestSpawnIndex::FindObjectiveTargetNear(
                questId, objectiveIdx, bot->GetMapId(), DCQuestSpawnIndex::GetQuestPhaseMask(bot), dx, dy, radius);
            float const sightRange = DCQuestSpawnIndex::GetLootObjects(questId, objectiveIdx).empty()
                                         ? objectiveSightRange
                                         : sPlayerbotAIConfig.LootDistance;
            if (target && (useObject || std::fabs(target->GetPositionZ() - dz) > objectiveHeightGap ||
                           target->GetExactDist2d(dx, dy) > sightRange))
            {
                dx = target->GetPositionX();
                dy = target->GetPositionY();
                dz = target->GetPositionZ();
            }
        }

        WorldPosition pos(bot->GetMapId(), dx, dy, dz);
        data.lastReachPOI = 0;
        data.pos = pos;
        data.objectiveIdx = objectiveIdx;
        data.triggerId = poiInfo[rndIdx].triggerId;
    }

    // DarkChaos: a client reports entering an area trigger; a bot has none, so the trigger of its objective is
    // reported here, through the same handler, which also runs the trigger's SmartAI (the kill credits). At most
    // every few seconds: the trigger may also run a script.
    if (data.triggerId && bot->IsAlive() &&
        (!data.triggerReportedAt || GetMSTimeDiffToNow(data.triggerReportedAt) >= triggerReportGap))
    {
        for (DCQuestSpawnIndex::QuestTrigger const& questTrigger : DCQuestSpawnIndex::GetQuestTriggers(questId))
        {
            if (questTrigger.objectiveIdx != data.objectiveIdx)
                continue;

            AreaTrigger const* trigger = sObjectMgr->GetAreaTrigger(questTrigger.triggerId);
            if (!trigger || trigger->map != bot->GetMapId() || !bot->IsInAreaTriggerRadius(trigger))
                continue;

            data.triggerReportedAt = getMSTime();
            WorldPacket packet(CMSG_AREATRIGGER);
            packet << questTrigger.triggerId;
            packet.rpos(0);
            bot->GetSession()->HandleAreaTriggerOpcode(packet);
            return true;
        }
    }

    if (UseQuestObject(data) || TalkForQuest(data))
        return true;

    bool const pointGoal = DCQuestSpawnIndex::IsPointGoal(questId, bot->GetMapId(), data.objectiveIdx);
    if (pointGoal && !data.lastReachPOI &&
        bot->GetDistance2d(data.pos.GetPositionX(), data.pos.GetPositionY()) <= pointGoalReach)
        data.lastReachPOI = getMSTime();

    if (bot->GetDistance(data.pos) > 10.0f && !data.lastReachPOI)
    {
        if (MoveFarTo(data.pos))
            return true;
        // Long-range sampler couldn't land a candidate — nudge the
        // bot a short distance so the next tick retries from a
        // different position instead of sitting idle.
        return MoveRandomNear(10.0f);
    }
    // Now we are near the quest objective
    // kill mobs and looting quest should be done automatically by grind strategy

    if (!data.lastReachPOI)
    {
        data.lastReachPOI = getMSTime();
        return true;
    }

    if (pointGoal && GetMSTimeDiffToNow(data.lastReachPOI) >= GetPointGoalStay(questId))
        return CreditPointGoal(data);

    // stayed at this POI for more than 5 minutes
    if (GetMSTimeDiffToNow(data.lastReachPOI) >= poiStayTime)
    {
        bool hasProgression = false;
        int32 currentObjective = data.objectiveIdx;
        // check if the objective has progression
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        QuestStatusMap const& statusMap = bot->getQuestStatusMap();
        auto const status = statusMap.find(questId);
        if (!quest || status == statusMap.end())
        {
            botAI->rpgInfo.ChangeToIdle();
            return true;
        }

        QuestStatusData const& q_status = status->second;
        if (currentObjective < QUEST_OBJECTIVES_COUNT)
        {
            if (q_status.CreatureOrGOCount[currentObjective] != 0 && quest->RequiredNpcOrGoCount[currentObjective])
                hasProgression = true;
        }
        else if (currentObjective < QUEST_OBJECTIVES_COUNT + QUEST_ITEM_OBJECTIVES_COUNT)
        {
            if (q_status.ItemCount[currentObjective - QUEST_OBJECTIVES_COUNT] != 0 &&
                quest->RequiredItemCount[currentObjective - QUEST_OBJECTIVES_COUNT])
                hasProgression = true;
        }
        if (!hasProgression && !PutGoalOff(quest, q_status, currentObjective))
        {
            // we has reach the poi for more than 5 mins but no progession
            // may not be able to complete this quest, marked as abandoned
            /// @TODO: It may be better to make lowPriorityQuest a global set shared by all bots (or saved in db)
            botAI->SetLowPriorityQuest(questId);
            botAI->RecordQuestAbandoned(questId, QuestAbandonReason::NoProgress);
            LOG_DEBUG("playerbots", "[New RPG] {} marked as abandoned quest {}", bot->GetName(), questId);
            botAI->rpgInfo.ChangeToIdle();
            return true;
        }
        // clear and select another poi later
        data.lastReachPOI = 0;
        data.pos = WorldPosition();
        data.objectiveIdx = 0;
        return true;
    }

    // DarkChaos: at an area trigger, step onto its centre; some triggers are smaller than the 10 yd that counts as
    // arrived.
    if (data.triggerId)
        return MoveTo(data.pos.GetMapId(), data.pos.GetPositionX(), data.pos.GetPositionY(), data.pos.GetPositionZ(),
                      false, false, false, true);

    if (WalkToQuestLoot(data))
        return true;

    // At the POI: keep the bot actively placed but avoid large
    // random 20yd hops that look like pacing back and forth. A small
    // ~8yd wander reads as the bot looking around while grind/loot
    // strategies do their work.
    if (data.poiWanderAt && GetMSTimeDiffToNow(data.poiWanderAt) < data.poiWanderPause)
        return false;

    // DarkChaos: a creature that gives the credit for walking up to it may do so only within a few yards: go there
    // first, then wander from there. A walk without a path pauses too.
    float const walkUpReach = WalkUpReach(sObjectMgr->GetQuestTemplate(questId), data.objectiveIdx);
    if (walkUpReach > 0.0f && bot->GetDistance(data.pos) > walkUpReach)
    {
        data.poiWanderAt = getMSTime();
        data.poiWanderPause = urand(poiWanderPauseMin, poiWanderPauseMax);
        return MoveTo(data.pos.GetMapId(), data.pos.GetPositionX(), data.pos.GetPositionY(),
                      data.pos.GetPositionZ(), false, false, false, true);
    }

    if (!MoveRandomNear(8.0f))
        return false;

    data.poiWanderAt = getMSTime();
    data.poiWanderPause = urand(poiWanderPauseMin, poiWanderPauseMax);
    return true;
}

uint32 NewRpgDoQuestAction::GetPointGoalStay(uint32 questId) const
{
    // Always the same for a bot and a quest, so it needs no state; different from bot to bot.
    return pointGoalStayMin + (bot->GetGUID().GetCounter() * 7919 + questId * 131) % pointGoalStayMin;
}

bool NewRpgDoQuestAction::CreditPointGoal(NewRpgInfo::DoQuest& data)
{
    uint32 const questId = data.questId;
    int32 const objectiveIdx = data.objectiveIdx;
    Quest const* quest = sObjectMgr->GetQuestTemplate(questId);

    // The next objective, or the turn-in, gets its own point. Written before the credit: the end of the quest may give
    // the bot another task, whose state then lies where `data` was.
    data.pos = WorldPosition();
    data.lastReachPOI = 0;
    data.objectiveIdx = 0;

    if (quest && GivePointGoal(quest, objectiveIdx))
    {
        LOG_DEBUG("playerbots", "[New RPG] {} got objective {} of quest {} at its map point", bot->GetName(),
                  objectiveIdx, questId);
        return true;
    }

    // No room for the item, or the core refused the credit: it would do so again.
    botAI->SetLowPriorityQuest(questId);
    botAI->RecordQuestAbandoned(questId, QuestAbandonReason::NoProgress);
    LOG_DEBUG("playerbots", "[New RPG] {} got no credit for objective {} of quest {} at its map point", bot->GetName(),
              objectiveIdx, questId);
    botAI->rpgInfo.ChangeToIdle();
    return true;
}

bool NewRpgDoQuestAction::GivePointGoal(Quest const* quest, int32 objectiveIdx)
{
    // What is still missing; nothing once the quest is no longer open.
    auto const missing = [&]() -> uint32
    {
        QuestStatusMap const& statusMap = bot->getQuestStatusMap();
        auto const status = statusMap.find(quest->GetQuestId());
        if (status == statusMap.end() || status->second.Status != QUEST_STATUS_INCOMPLETE)
            return 0;

        bool const isItem = objectiveIdx >= QUEST_OBJECTIVES_COUNT;
        uint32 const i = isItem ? objectiveIdx - QUEST_OBJECTIVES_COUNT : objectiveIdx;
        uint32 const required = isItem ? quest->RequiredItemCount[i] : quest->RequiredNpcOrGoCount[i];
        uint32 const done = isItem ? status->second.ItemCount[i] : status->second.CreatureOrGOCount[i];
        return required > done ? required - done : 0;
    };

    uint32 left = missing();
    if (objectiveIdx >= QUEST_OBJECTIVES_COUNT)
    {
        if (left)
            bot->AddItem(quest->RequiredItemId[objectiveIdx - QUEST_OBJECTIVES_COUNT], left);
        return !missing();
    }

    int32 const target = quest->RequiredNpcOrGo[objectiveIdx];
    while (left)
    {
        if (target > 0)
            bot->KilledMonsterCredit(static_cast<uint32>(target));
        else
            bot->KillCreditGO(static_cast<uint32>(-target));

        uint32 const now = missing();
        if (now >= left)
            return false;
        left = now;
    }

    return true;
}

bool NewRpgDoQuestAction::UseQuestObject(NewRpgInfo::DoQuest& data)
{
    if (data.questObjectUsedAt && AwaitQuestObjectCredit(data))
        return true;

    int32 const objectiveIdx = data.objectiveIdx;
    std::vector<uint32> const entries =
        QuestObjectEntries(sObjectMgr->GetQuestTemplate(data.questId), objectiveIdx);
    if (entries.empty() || (data.questObjectNoCredit & (1u << objectiveIdx)) || !bot->IsAlive() || bot->IsInCombat() ||
        bot->GetDistance(data.pos) > questObjectSearchRadius)
        return false;

    GameObject* object = data.questObject ? botAI->GetGameObject(data.questObject) : nullptr;
    QuestObjectOpening opening = object ? GetQuestObjectOpening(object) : QuestObjectOpening();
    if (!opening.opens)
    {
        data.questObject.Clear();
        if (data.questObjectSearchedAt && GetMSTimeDiffToNow(data.questObjectSearchedAt) < questObjectSearchGap)
            return false;

        data.questObjectSearchedAt = getMSTime();
        object = FindQuestObject(data, entries, questObjectSearchRadius, false);
        if (!object)
            return false;

        opening = GetQuestObjectOpening(object);
        data.questObject = object->GetGUID();
        data.questObjectSince = getMSTime();
        data.questObjectApproachedAt = data.questObjectSince;
    }

    // A locked object without a key takes the lock's opening spell, whose range can be shorter than a click's.
    bool inReach = object->IsWithinDistInMap(bot, object->GetInteractionDistance());
    SpellInfo const* lockSpell = nullptr;
    if (inReach && !opening.keyItem && object->GetGOInfo()->GetLockId())
    {
        lockSpell = object->GetSpellForLock(bot);
        inReach = !lockSpell || object->IsAtInteractDistance(bot, lockSpell);
    }

    if (!inReach)
    {
        if (GiveUpQuestObject(data))
            return false;

        MoveWorldObjectTo(data.questObject, questObjectApproachDistance);
        return true;
    }

    // The bot's own cast runs out first, and a key's or a lock's spell is cast standing and on foot.
    if (bot->IsNonMeleeSpellCast(false))
        return true;

    if ((opening.keyItem || lockSpell) && (bot->isMoving() || bot->IsMounted()))
    {
        if (bot->isMoving())
            bot->StopMoving();
        if (bot->IsMounted())
            bot->RemoveAurasByType(SPELL_AURA_MOUNTED);
        return true;
    }

    Item* key = opening.keyItem ? bot->GetItemByEntry(opening.keyItem) : nullptr;
    if (opening.keyItem && !key)
        return false;

    // A use during the key's cooldown fails and gives no credit, which gives up the objective (the Blazing Torch:
    // 10 s, its remains a few yards apart).
    if (key && bot->GetSpellHistory()->HasCooldown(opening.keySpell, opening.keyItem))
        return true;

    QuestStatusMap const& statusMap = bot->getQuestStatusMap();
    auto const status = statusMap.find(data.questId);
    if (status == statusMap.end())
        return false;

    data.questObjectUsedAt = getMSTime();
    data.questObjectAwaitedAt = data.questObjectUsedAt;
    data.questObjectCastMs = 0;
    data.questObjectUsedIdx = objectiveIdx;
    data.questObjectCountBefore = status->second.CreatureOrGOCount[objectiveIdx];
    ObjectGuid const guid = data.questObject;
    data.questObject.Clear();

    auto const noteCastTime = [&]
    {
        if (Spell const* cast = bot->GetCurrentSpell(CURRENT_GENERIC_SPELL))
            data.questObjectCastMs = std::max(cast->GetCastTime(), 0);
    };

    constexpr uint8 castCount = 1;
    constexpr uint8 castFlags = 0;
    if (!key)
    {
        // The server refuses a plain use of a locked object; the client casts the lock's opening spell on it.
        if (!lockSpell)
        {
            WorldPacket packet(CMSG_GAMEOBJ_USE, 8);
            packet << guid;
            bot->GetSession()->HandleGameObjectUseOpcode(packet);
            return true;
        }

        WorldPacket packet(CMSG_CAST_SPELL, 16);
        packet << castCount << lockSpell->Id << castFlags << uint32(TARGET_FLAG_GAMEOBJECT) << guid.WriteAsPacked();
        bot->GetSession()->HandleCastSpellOpcode(packet);
        noteCastTime();
        return true;
    }

    // As the client sends it: the key used on the object, which its spell targets (an open-lock effect).
    constexpr uint32 glyphIndex = 0;
    WorldPacket packet(CMSG_USE_ITEM, 32);
    packet << key->GetBagSlot() << key->GetSlot() << castCount << opening.keySpell << key->GetGUID() << glyphIndex
           << castFlags;
    packet << uint32(TARGET_FLAG_GAMEOBJECT) << guid.WriteAsPacked();
    bot->GetSession()->HandleUseItemOpcode(packet);
    noteCastTime();
    return true;
}

bool NewRpgDoQuestAction::AwaitQuestObjectCredit(NewRpgInfo::DoQuest& data)
{
    int32 const idx = data.questObjectUsedIdx;
    QuestStatusMap const& statusMap = bot->getQuestStatusMap();
    auto const status = statusMap.find(data.questId);
    if (status != statusMap.end() && status->second.CreatureOrGOCount[idx] <= data.questObjectCountBefore)
    {
        // A fight broke off the cast: the object is tried again later. This action does not run in combat, so a fight
        // that is over by now shows only as a pause, longer than the one the cast itself makes.
        uint32 const now = getMSTime();
        bool const paused =
            getMSTimeDiff(data.questObjectAwaitedAt, now) > questObjectPause + data.questObjectCastMs;
        data.questObjectAwaitedAt = now;
        if (bot->IsInCombat() || paused)
        {
            data.questObjectUsedAt = 0;
            return false;
        }

        // A key's or a lock's spell gives the credit when its cast ends.
        if (bot->IsNonMeleeSpellCast(false))
            data.questObjectUsedAt = getMSTime();

        if (GetMSTimeDiffToNow(data.questObjectUsedAt) < questObjectCreditWait)
            return true;

        // No credit: a script handles the object (gossip, event) and its siblings would do no better, so the
        // objective is left to the POI timeout.
        data.questObjectUsedAt = 0;
        data.questObjectNoCredit |= static_cast<uint8>(1u << idx);
        return false;
    }

    data.questObjectUsedAt = 0;
    if (data.objectiveIdx != idx)
        return false;

    // Credited: choose the next point afresh, the objective may need more objects.
    data.pos = WorldPosition();
    data.lastReachPOI = 0;
    return true;
}

bool NewRpgDoQuestAction::GiveUpQuestObject(NewRpgInfo::DoQuest& data)
{
    // A fight or a rest on the way is no time spent on the object.
    uint32 const now = getMSTime();
    uint32 const pause = getMSTimeDiff(data.questObjectApproachedAt, now);
    data.questObjectApproachedAt = now;
    if (pause > questObjectPause)
        data.questObjectSince += pause;

    if (getMSTimeDiff(data.questObjectSince, now) < questObjectReachTime)
        return false;

    data.unreachableQuestObject = data.questObject;
    data.questObject.Clear();
    return true;
}

bool NewRpgDoQuestAction::WalkToQuestLoot(NewRpgInfo::DoQuest& data)
{
    std::vector<uint32> const entries = DCQuestSpawnIndex::GetLootObjects(data.questId, data.objectiveIdx);
    if (entries.empty() || !bot->IsAlive() || bot->IsInCombat())
        return false;

    GameObject* object = data.questObject ? botAI->GetGameObject(data.questObject) : nullptr;
    if (!object || std::find(entries.begin(), entries.end(), object->GetEntry()) == entries.end() ||
        !IsQuestLoot(object))
    {
        data.questObject.Clear();
        if (data.questObjectSearchedAt && GetMSTimeDiffToNow(data.questObjectSearchedAt) < questObjectSearchGap)
            return false;

        data.questObjectSearchedAt = getMSTime();
        object = FindQuestObject(data, entries, questLootSearchRadius, true);
        if (!object)
            return false;

        data.questObject = object->GetGUID();
        data.questObjectSince = getMSTime();
        data.questObjectApproachedAt = data.questObjectSince;
    }

    if (GiveUpQuestObject(data))
        return false;

    // Next to the object the bot stands still until the loot strategy has opened it.
    if (!object->IsWithinDistInMap(bot, questObjectApproachDistance + 1.0f))
        MoveWorldObjectTo(data.questObject, questObjectApproachDistance);

    return true;
}

bool NewRpgDoQuestAction::IsQuestLoot(GameObject* object)
{
    return object->GetGoType() == GAMEOBJECT_TYPE_CHEST && IsQuestObjectReady(object) &&
           bot->CanSeeOrDetect(object) && GetQuestLockOpening(object).opens;
}

GameObject* NewRpgDoQuestAction::FindQuestObject(NewRpgInfo::DoQuest const& data, std::vector<uint32> const& entries,
                                                 float radius, bool loot)
{
    std::list<GameObject*> objects;
    bot->GetGameObjectListWithEntryInGrid(objects, entries, radius);

    GameObject* nearest = nullptr;
    float nearestDist = radius;
    for (GameObject* object : objects)
    {
        if (object->GetGUID() == data.unreachableQuestObject ||
            !(loot ? IsQuestLoot(object) : GetQuestObjectOpening(object).opens))
            continue;

        float const dist = bot->GetExactDist(object);
        if (dist > nearestDist)
            continue;

        nearest = object;
        nearestDist = dist;
    }

    return nearest;
}

NewRpgDoQuestAction::QuestObjectOpening NewRpgDoQuestAction::GetQuestObjectOpening(GameObject* object)
{
    // Only a goober gives the credit of an object objective when used (GameObject::Use).
    if ((object->GetGoType() != GAMEOBJECT_TYPE_GOOBER && !DCQuestTalk::IsCreditObject(object->GetEntry())) ||
        !IsQuestObjectReady(object))
        return {};

    return GetQuestLockOpening(object);
}

bool NewRpgDoQuestAction::IsQuestObjectReady(GameObject* object)
{
    if (!object->isSpawned() || object->GetGoState() != GO_STATE_READY || !bot->InSamePhase(object) ||
        object->IsHostileTo(bot))
        return false;

    if (object->HasGameObjectFlag(GO_FLAG_IN_USE) || object->HasGameObjectFlag(GO_FLAG_LOCKED) ||
        object->HasGameObjectFlag(GO_FLAG_NOT_SELECTABLE))
        return false;

    // Quest objects are usable only by a player who still needs them.
    return !object->HasGameObjectFlag(GO_FLAG_INTERACT_COND) || object->ActivateToQuest(bot);
}

NewRpgDoQuestAction::QuestObjectOpening NewRpgDoQuestAction::GetQuestLockOpening(GameObject* object)
{
    QuestObjectOpening opening;
    uint32 const lockId = object->GetGOInfo()->GetLockId();
    if (!lockId)
    {
        opening.opens = true;
        return opening;
    }

    LockEntry const* lock = sLockStore.LookupEntry(lockId);
    if (!lock)
        return opening;

    // A skill-less lock type opens with its plain opening spell. An item lock opens with its key: the key's spell
    // used on the object, or a click while holding a key that has no spell.
    for (uint8 i = 0; i < MAX_LOCK_CASE; ++i)
    {
        uint32 const index = lock->Index[i];
        if (!index)
            continue;

        if (lock->Type[i] == LOCK_KEY_SKILL && SkillByLockType(LockType(index)) == SKILL_NONE)
            opening.opens = true;
        else if (lock->Type[i] == LOCK_KEY_ITEM && bot->HasItemCount(index))
        {
            opening.opens = true;
            if (uint32 const spell = OnUseSpell(index))
            {
                opening.keyItem = index;
                opening.keySpell = spell;
                return opening;
            }
        }
    }

    return opening;
}

bool NewRpgDoQuestAction::DoCompletedQuest(NewRpgInfo::DoQuest& data)
{
    uint32 questId = data.questId;
    Quest const* quest = data.quest;

    if (data.objectiveIdx != -1)
    {
        // if quest is completed, back to poi with -1 idx to reward
        BroadcastHelper::BroadcastQuestUpdateComplete(botAI, bot, quest);
        botAI->RecordQuestCompleted(questId);
        std::vector<POIInfo> poiInfo;
        if (!GetQuestPOIPosAndObjectiveIdx(questId, poiInfo, true))
        {
            // can't find a poi pos to reward, stop doing quest for now
            botAI->RecordQuestStuck(questId, QuestStuckReason::NoTurnInPoi);
            botAI->rpgInfo.ChangeToIdle();
            return false;
        }
        assert(poiInfo.size() > 0);
        // now we get the place to get rewarded
        float dx = poiInfo[0].pos.x, dy = poiInfo[0].pos.y;
        // z = MAX_HEIGHT as we do not know accurate z, unless the position came from a spawn
        float dz = poiInfo[0].z ? *poiInfo[0].z
                                : std::max(bot->GetMap()->GetHeight(dx, dy, MAX_HEIGHT),
                                           bot->GetMap()->GetWaterLevel(dx, dy));

        // double check for GetQuestPOIPosAndObjectiveIdx
        if (dz == INVALID_HEIGHT || dz == VMAP_INVALID_HEIGHT_VALUE)
            return false;

        WorldPosition pos(bot->GetMapId(), dx, dy, dz);
        data.lastReachPOI = 0;
        data.pos = pos;
        data.objectiveIdx = -1;
        data.triggerId = 0;
    }

    if (data.pos == WorldPosition())
        return false;

    if (bot->GetDistance(data.pos) > 10.0f && !data.lastReachPOI)
    {
        if (MoveFarTo(data.pos))
            return true;
        return MoveRandomNear(10.0f);
    }

    // Now we are near the qoi of reward
    // the quest should be rewarded by SearchQuestGiverAndAcceptOrReward
    if (!data.lastReachPOI)
    {
        data.lastReachPOI = getMSTime();
        return true;
    }
    // stayed at this POI for more than 5 minutes
    if (GetMSTimeDiffToNow(data.lastReachPOI) >= poiStayTime)
    {
        // e.g. Can not reward quest to gameobjects
        /// @TODO: It may be better to make lowPriorityQuest a global set shared by all bots (or saved in db)
        botAI->SetLowPriorityQuest(questId);
        botAI->rpgInfo.failedTurnIns.insert(questId);
        botAI->RecordQuestAbandoned(questId, QuestAbandonReason::CannotTurnIn);
        LOG_DEBUG("playerbots", "[New RPG] {} marked as abandoned quest {}", bot->GetName(), questId);
        botAI->rpgInfo.ChangeToIdle();
        return true;
    }
    return false;
}

// DarkChaos: walk to the quest giver of a crater questline quest. SearchQuestGiverAndAcceptOrReward, at the top of
// Execute, takes the quest once the giver is in range. See NewRpgBaseAction::FollowCraterQuestline.
bool NewRpgDoQuestAction::PickUpQuest(NewRpgInfo::DoQuest& data)
{
    if (bot->GetDistance(data.pos) > 10.0f && !data.lastReachPOI)
    {
        if (MoveFarTo(data.pos))
            return true;
        return MoveRandomNear(10.0f);
    }

    if (!data.lastReachPOI)
    {
        data.lastReachPOI = getMSTime();
        return true;
    }

    // At the quest giver and still without the quest: it will not give it to this bot.
    if (GetMSTimeDiffToNow(data.lastReachPOI) >= pickUpStayTime)
    {
        botAI->SetLowPriorityQuest(data.questId);
        botAI->RecordQuestStuck(data.questId, QuestStuckReason::GiverTimeout);
        LOG_DEBUG("playerbots", "[New RPG] {} could not pick up quest {} at its quest giver", bot->GetName(),
                  data.questId);
        botAI->rpgInfo.ChangeToIdle();
        return true;
    }
    return false;
}

bool NewRpgTravelFlightAction::Execute(Event /*event*/)
{
    NewRpgInfo& info = botAI->rpgInfo;
    auto* dataPtr = std::get_if<NewRpgInfo::TravelFlight>(&info.data);
    if (!dataPtr)
        return false;

    auto& data = *dataPtr;
    if (!bot->IsInFlight() && SearchQuestGiverAndAcceptOrReward())
        return true;

    if (bot->IsInFlight())
    {
        data.inFlight = true;
        ContinueCrossMapTaxi();
        return false;
    }

    // after landing, stop here and let the status update switch to idle
    if (data.inFlight)
        return false;

    if (bot->GetDistance(data.flightMasterPos) > INTERACTION_DISTANCE)
        return MoveFarTo(data.flightMasterPos);

    Creature* flightMaster = bot->FindNearestCreature(data.flightMasterEntry, INTERACTION_DISTANCE * 3);
    if (!flightMaster || !flightMaster->IsAlive())
    {
        // Dead, despawned or phased away. Without backing off, the next status change picks the same
        // flight master again, because it is still the nearest one.
        LOG_DEBUG("playerbots", "[New RPG] {} found no usable flight master {} at its spawn (phase {})", bot->GetName(),
                  data.flightMasterEntry, bot->GetPhaseMask());
        RememberSelectionFailure(info.flightSelectionFailure);
        info.ChangeToIdle();
        return true;
    }
    if (bot->GetDistance(flightMaster) > INTERACTION_DISTANCE)
        return MoveFarTo(flightMaster);

    std::vector<uint32> nodes = data.path;

    botAI->RemoveShapeshift();
    if (bot->IsMounted())
        bot->Dismount();

    bot->GetSession()->SendLearnNewTaxiNode(flightMaster);

    if (!bot->ActivateTaxiPathTo(nodes, flightMaster, 0))
    {
        LOG_DEBUG("playerbots", "[New RPG] {} active taxi path {} (from {} to {}) failed", bot->GetName(),
                  flightMaster->GetEntry(), nodes.empty() ? 0 : nodes.front(), nodes.empty() ? 0 : nodes.back());
        info.ChangeToIdle();
        return true;
    }
    return true;
}

void NewRpgTravelFlightAction::ContinueCrossMapTaxi()
{
    if (bot->IsBeingTeleported())
        return;

    if (!bot->movespline->Finalized())
        return;

    MotionMaster* mm = bot->GetMotionMaster();
    if (!mm || mm->GetCurrentMovementGeneratorType() != FLIGHT_MOTION_TYPE)
        return;

    // Check if we are at our destination.
    uint32 nextDest = bot->m_taxi.GetTaxiDestination();
    if (!nextDest)
        return;

    // Confirm next node needs different map.
    TaxiNodesEntry const* nextNode = sTaxiNodesStore.LookupEntry(nextDest);
    if (!nextNode || nextNode->map_id == bot->GetMapId())
        return;

    FlightPathMovementGenerator* flight = dynamic_cast<FlightPathMovementGenerator*>(mm->top());
    if (!flight)
        return;

    LOG_DEBUG("playerbots", "[New RPG] {} continuing taxi across map boundary (next node {} on map {})",
              bot->GetName(), nextDest, nextNode->map_id);

    flight->SetCurrentNodeAfterTeleport();

    if (flight->HasArrived())
        return;

    TaxiPathNodeEntry const* node = flight->GetPath()[flight->GetCurrentNode()];
    flight->SkipCurrentNode();

    bot->TeleportTo(nextNode->map_id, node->x, node->y, node->z, bot->GetOrientation(), TELE_TO_NOT_LEAVE_TAXI);
}
