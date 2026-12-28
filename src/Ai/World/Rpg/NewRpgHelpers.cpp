/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "NewRpgHelpers.h"
#include "QuestLevelRules.h"
#include "Creature.h"
#include "DCCraterQuestline.h"
#include "DCQuestSpawnIndex.h"
#include "DCWorldQuests.h"
#include "GameObject.h"
#include "GossipDef.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "QuestDef.h"
#include "World.h"

#include <algorithm>

namespace NewRpgHelpers
{
bool CanInteractWithQuestGiver(Player* bot, Object* questGiver)
{
    // This is a variant of Player::CanInteractWithQuestGiver
    // that removes the distance check and keeps all other checks
    switch (questGiver->GetTypeId())
    {
        case TYPEID_UNIT:  // Player::GetNPCIfCanInteractWith
        {
            ObjectGuid guid = questGiver->GetGUID();

            // unit checks
            if (!guid)
                return false;

            if (!bot->IsInWorld() || bot->IsDuringRemoveFromWorld())
                return false;

            if (bot->IsInFlight())
                return false;

            // exist (we need look pets also for some interaction (quest/etc)
            Creature* creature = ObjectAccessor::GetCreatureOrPetOrVehicle(*bot, guid);
            if (!creature)
                return false;

            // Deathstate checks
            if (!bot->IsAlive() &&
                !(creature->GetCreatureTemplate()->type_flags & CREATURE_TYPE_FLAG_VISIBLE_TO_GHOSTS))
                return false;

            // alive or spirit healer
            if (!creature->IsAlive() &&
                !(creature->GetCreatureTemplate()->type_flags & CREATURE_TYPE_FLAG_INTERACT_WHILE_DEAD))
                return false;

            // appropriate npc type
            if (!creature->HasNpcFlag(UNIT_NPC_FLAG_QUESTGIVER))
                return false;

            // not allow interaction under control, but allow with own pets
            if (creature->GetCharmerGUID())
                return false;

            // xinef: perform better check
            if (creature->GetReactionTo(bot) <= REP_UNFRIENDLY)
                return false;

            return true;
        }
        case TYPEID_GAMEOBJECT:  // Player::GetGameObjectIfCanInteractWith
        {
            ObjectGuid guid = questGiver->GetGUID();

            if (GameObject* go = bot->GetMap()->GetGameObject(guid))
            {
                if (go->GetGoType() == GAMEOBJECT_TYPE_QUESTGIVER)
                {
                    // Players cannot interact with gameobjects that use the "Point" icon
                    if (go->GetGOInfo()->IconName == "Point")
                        return false;

                    return true;
                }
            }

            return false;
        }
        // unused for now
        // case TYPEID_PLAYER:
        //     return bot->IsAlive() && questGiver->ToPlayer()->IsAlive();
        // case TYPEID_ITEM:
        //     return bot->IsAlive();
        default:
            break;
    }
    return false;
}

bool HasQuestToAcceptOrReward(Player* bot, WorldObject* object)
{
    ObjectGuid guid = object->GetGUID();
    bot->PrepareQuestMenu(guid);
    QuestMenu const& menu = bot->PlayerTalkClass->GetQuestMenu();
    if (menu.Empty())
        return false;

    for (uint8 idx = 0; idx < menu.GetMenuItemCount(); idx++)
    {
        QuestMenuItem const& item = menu.GetItem(idx);
        Quest const* quest = sObjectMgr->GetQuestTemplate(item.QuestId);
        if (!quest)
            continue;
        QuestStatus const& status = bot->GetQuestStatus(item.QuestId);
        if (status == QUEST_STATUS_COMPLETE && bot->CanRewardQuest(quest, 0, false))
        {
            return true;
        }
    }
    for (uint8 idx = 0; idx < menu.GetMenuItemCount(); idx++)
    {
        QuestMenuItem const& item = menu.GetItem(idx);
        Quest const* quest = sObjectMgr->GetQuestTemplate(item.QuestId);
        if (!quest)
            continue;

        QuestStatus const& status = bot->GetQuestStatus(item.QuestId);

        // The accept menu refuses low-priority quests, so this giver has no offer. DarkChaos: a finished one can still
        // be handed in here.
        if (PlayerbotAI* botAI = GET_PLAYERBOT_AI(bot);
            status == QUEST_STATUS_NONE && botAI && botAI->lowPriorityQuest.count(item.QuestId))
            continue;

        if (status == QUEST_STATUS_NONE && bot->CanTakeQuest(quest, false) && bot->CanAddQuest(quest, false) &&
            IsQuestWorthDoing(bot, quest) && IsQuestCapableDoing(bot, quest))
        {
            return true;
        }
    }
    return false;
}

bool IsQuestWorthDoing(Player* bot, Quest const* quest)
{
    bool isLowLevelQuest =
        bot->GetLevel() > (bot->GetQuestLevel(quest) + sWorld->getIntConfig(CONFIG_QUEST_LOW_LEVEL_HIDE_DIFF));

    if (isLowLevelQuest)
        return false;

    // DarkChaos: world quests are the dailies a bot can do, those of the place it is in. A finished one it can still
    // hand in.
    if (DCWorldQuests::IsForBots(quest->GetQuestId()))
    {
        if (bot->GetQuestStatus(quest->GetQuestId()) != QUEST_STATUS_COMPLETE &&
            !DCWorldQuests::IsInReach(bot, quest->GetQuestId()))
            return false;
    }
    else if (quest->IsRepeatable())
        return false;

    if (quest->IsSeasonal())
        return false;

    // DarkChaos: a crater quest whose objective has no spawn there cannot be finished.
    if (!DCCraterQuestline::IsPlayable(quest->GetQuestId()))
        return false;

    // DarkChaos: same for the quests of the leveling continents, judged against the map the bot is on.
    if (!DCQuestSpawnIndex::IsPlayable(quest->GetQuestId(), bot->GetMapId()))
        return false;

    return true;
}

// The quest still needs leather, ore or herbs that only a gathering profession the bot lacks gives.
static bool NeedsMissingGatheringSkill(Player* bot, Quest const* quest)
{
    for (uint32 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
    {
        uint32 const itemId = quest->RequiredItemId[i];
        if (!itemId)
            continue;

        uint32 const skill = DCQuestSpawnIndex::GetGatheringSkill(itemId);
        if (skill && !bot->HasSkill(skill) && bot->GetItemCount(itemId) < quest->RequiredItemCount[i])
            return true;
    }
    return false;
}

bool IsQuestCapableDoing(Player* bot, Quest const* quest)
{
    bool highLevelQuest = bot->GetLevel() + QUEST_MAX_LEVELS_ABOVE_BOT < bot->GetQuestLevel(quest);
    if (highLevelQuest)
        return false;

    if (HasKillTargetAboveBot(bot, quest))
        return false;

    // Elite quest and dungeon quest etc
    if (quest->GetType() != 0)
        return false;

    // now we only capable of doing solo quests
    if (quest->GetSuggestedPlayers() >= 2)
        return false;

    return !NeedsMissingGatheringSkill(bot, quest);
}

uint32 GetHighestKillTargetLevel(Quest const* quest, FactionTemplateEntry const* playerFaction,
                                 QuestStatusData const* progress)
{
    uint32 highest = 0;
    for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
    {
        if (quest->RequiredNpcOrGo[i] <= 0)  // none, or a game object
            continue;

        if (progress && progress->CreatureOrGOCount[i] >= quest->RequiredNpcOrGoCount[i])
            continue;

        CreatureTemplate const* target = sObjectMgr->GetCreatureTemplate(uint32(quest->RequiredNpcOrGo[i]));
        if (!target || target->minlevel <= highest)
            continue;

        if ((target->flags_extra & CREATURE_FLAG_EXTRA_TRIGGER) ||
            (target->unit_flags & (UNIT_FLAG_NON_ATTACKABLE | UNIT_FLAG_NOT_SELECTABLE | UNIT_FLAG_IMMUNE_TO_PC)))
            continue;

        // An objective on a friendly NPC is to help or speak to it.
        FactionTemplateEntry const* targetFaction = sFactionTemplateStore.LookupEntry(target->faction);
        if (!targetFaction || (playerFaction && targetFaction->IsFriendlyTo(*playerFaction)))
            continue;

        // So is one on a neutral NPC with a gossip menu or quests, for example the tauren of Highmountain.
        if (target->npcflag && playerFaction && !targetFaction->IsHostileTo(*playerFaction))
            continue;

        highest = target->minlevel;
    }
    return highest;
}

bool HasKillTargetAboveBot(Player* bot, Quest const* quest)
{
    QuestStatusMap const& statusMap = bot->getQuestStatusMap();
    auto const status = statusMap.find(quest->GetQuestId());
    QuestStatusData const* progress = status != statusMap.end() ? &status->second : nullptr;
    // The quest names the stock creature; on a copied zone the index knows the level of what gives the credit there.
    uint32 const targetLevel =
        std::max(GetHighestKillTargetLevel(quest, bot->GetFactionTemplateEntry(), progress),
                 DCQuestSpawnIndex::GetFightLevel(quest, bot->GetMapId(), bot->GetTeamId(), progress));
    return int32(targetLevel) > int32(bot->GetLevel()) + QUEST_MAX_LEVELS_ABOVE_BOT;
}

ObjectGuid FindQuestGiver(PlayerbotAI* botAI, float distanceLimit)
{
    Player* bot = botAI->GetBot();
    GuidSet const& ignored = botAI->rpgInfo.ignoredQuestGivers;
    WorldObject* nearestObject = nullptr;

    for (char const* candidates : {"possible new rpg targets", "possible new rpg game objects"})
    {
        GuidVector const guids = botAI->GetAiObjectContext()->GetValue<GuidVector>(candidates)->Get();
        for (ObjectGuid const& guid : guids)
        {
            if (ignored.count(guid))
                continue;

            WorldObject* object = ObjectAccessor::GetWorldObject(*bot, guid);

            if (!object || !object->IsInWorld())
                continue;

            if (distanceLimit && bot->GetDistance(object) > distanceLimit)
                continue;

            if (CanInteractWithQuestGiver(bot, object) && HasQuestToAcceptOrReward(bot, object))
            {
                if (!nearestObject || bot->GetExactDist(nearestObject) > bot->GetExactDist(object))
                    nearestObject = object;
                break;
            }
        }
    }

    return nearestObject ? nearestObject->GetGUID() : ObjectGuid();
}
}  // namespace NewRpgHelpers
