/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// DarkChaos: the talk step of NewRpgDoQuestAction. A quest objective whose kill credit, or a quest whose event, comes
// from a gossip or a spell click is done by talking to the creature, see DCQuestTalk.

#include <algorithm>
#include <list>
#include <vector>

#include "Creature.h"
#include "DCQuestSpawnIndex.h"
#include "DCQuestTalk.h"
#include "GossipDef.h"
#include "NewRpgAction.h"
#include "NewRpgInfo.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "QuestDef.h"
#include "Timer.h"
#include "WorldPacket.h"

namespace
{
// True when an option of `menuId` opens `target`, directly or through at most `depth` further menus.
bool LeadsToMenu(uint32 menuId, uint32 target, uint32 depth)
{
    if (!menuId)
        return false;

    GossipMenuItemsMapBounds const bounds = sObjectMgr->GetGossipMenuItemsMapBounds(menuId);
    for (auto itr = bounds.first; itr != bounds.second; ++itr)
    {
        uint32 const next = itr->second.ActionMenuID;
        if (next && next != menuId && (next == target || (depth && LeadsToMenu(next, target, depth - 1))))
            return true;
    }

    return false;
}

// An option a bot may choose: no code to type in and nothing to pay.
bool IsFreeOption(GossipMenuItem const& item) { return !item.IsCoded && !item.BoxMoney; }
}  // namespace

std::vector<DCQuestTalk::Talk> const& NewRpgDoQuestAction::GetObjectiveTalks(Quest const* quest, int32 objectiveIdx)
{
    // Nothing is entry 0's kill credit: the empty list.
    if (!quest)
        return DCQuestTalk::GetTalks(0);

    if (objectiveIdx == DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX)
        return DCQuestTalk::GetQuestTalks(quest->GetQuestId());

    bool const counted = objectiveIdx >= 0 && objectiveIdx < QUEST_OBJECTIVES_COUNT;
    int32 const target = counted ? quest->RequiredNpcOrGo[objectiveIdx] : 0;
    return DCQuestTalk::GetTalks(target > 0 ? static_cast<uint32>(target) : 0);
}

bool NewRpgDoQuestAction::TalkForQuest(NewRpgInfo::DoQuest& data)
{
    if (data.questTalkedAt && AwaitQuestTalkCredit(data))
        return true;

    int32 const objectiveIdx = data.objectiveIdx;
    std::vector<DCQuestTalk::Talk> const& talks =
        GetObjectiveTalks(sObjectMgr->GetQuestTemplate(data.questId), objectiveIdx);
    if (talks.empty() || (data.questTalkNoCredit & (1u << objectiveIdx)) || !bot->IsAlive() || bot->IsInCombat() ||
        bot->GetDistance(data.pos) > questObjectSearchRadius)
        return false;

    Creature* talker = data.questTalker ? botAI->GetCreature(data.questTalker) : nullptr;
    if (!talker || !IsQuestTalker(talker))
    {
        data.questTalker.Clear();
        if (data.questTalkSearchedAt && GetMSTimeDiffToNow(data.questTalkSearchedAt) < questObjectSearchGap)
            return false;

        data.questTalkSearchedAt = getMSTime();
        talker = FindQuestTalker(data, talks);
        if (!talker)
            return false;

        data.questTalker = talker->GetGUID();
        data.questTalkerSince = getMSTime();
        data.questTalkerApproachedAt = data.questTalkerSince;
    }

    if (!talker->IsWithinDistInMap(bot, INTERACTION_DISTANCE))
    {
        // A fight or a rest on the way is no time spent walking to the creature.
        uint32 const now = getMSTime();
        uint32 const pause = getMSTimeDiff(data.questTalkerApproachedAt, now);
        data.questTalkerApproachedAt = now;
        if (pause > questObjectPause)
            data.questTalkerSince += pause;

        if (getMSTimeDiff(data.questTalkerSince, now) >= questObjectReachTime)
        {
            // Out of reach: another one may stand better.
            data.questTalkedTo.push_back(data.questTalker);
            data.questTalker.Clear();
            return false;
        }

        MoveWorldObjectTo(data.questTalker, questObjectApproachDistance);
        return true;
    }

    if (bot->IsNonMeleeSpellCast(false))
        return true;

    QuestStatusMap const& statusMap = bot->getQuestStatusMap();
    auto const status = statusMap.find(data.questId);
    if (status == statusMap.end())
        return false;

    if (bot->isMoving())
        bot->StopMoving();

    data.questTalkedAt = getMSTime();
    data.questTalkIdx = objectiveIdx;
    bool const counted = objectiveIdx < QUEST_OBJECTIVES_COUNT;
    data.questTalkCountBefore = counted ? status->second.CreatureOrGOCount[objectiveIdx] : 0;
    data.questTalkWait = questObjectCreditWait;
    ObjectGuid const guid = data.questTalker;
    data.questTalker.Clear();
    data.questTalkedTo.push_back(guid);

    for (DCQuestTalk::Talk const& talk : talks)
    {
        // An earlier way may have sent the creature away or given the credit.
        talker = botAI->GetCreature(guid);
        if (!talker || !IsQuestTalker(talker) || HasQuestTalkCredit(data))
            break;

        if (talk.creature != talker->GetEntry() ||
            (talk.onlyOnMap >= 0 && static_cast<uint32>(talk.onlyOnMap) != bot->GetMapId()))
            continue;

        data.questTalkWait = std::max(data.questTalkWait, talk.creditDelay + questObjectCreditWait);
        TalkTo(talker, talk);
    }

    return true;
}

void NewRpgDoQuestAction::TalkTo(Creature* talker, DCQuestTalk::Talk const& talk)
{
    ObjectGuid const guid = talker->GetGUID();
    if (talk.way == DCQuestTalk::Way::Click)
    {
        WorldPacket packet(CMSG_SPELLCLICK, 8);
        packet << guid;
        bot->GetSession()->HandleSpellClick(packet);
        return;
    }

    WorldPacket hello(CMSG_GOSSIP_HELLO, 8);
    hello << guid;
    bot->GetSession()->HandleGossipHelloOpcode(hello);
    if (talk.way == DCQuestTalk::Way::Hello)
        return;

    // The gossip menu as the server just built it for this bot, with the conditions of its options applied.
    GossipMenu const& menu = bot->PlayerTalkClass->GetGossipMenu();
    auto const choose = [&](uint32 optionId)
    {
        uint32 const menuId = menu.GetMenuId();
        WorldPacket select(CMSG_GOSSIP_SELECT_OPTION, 16);
        select << guid << menuId << optionId;
        bot->GetSession()->HandleGossipSelectOptionOpcode(select);
    };

    if (talk.way == DCQuestTalk::Way::Script)
    {
        if (menu.GetSenderGUID() != guid || menu.GetMenuItemCount() != 1)
            return;

        auto const& [optionId, item] = *menu.GetMenuItems().begin();
        if (IsFreeOption(item))
            choose(optionId);
        return;
    }

    // The option may stand in a further menu: follow the options that lead there.
    for (uint32 step = 0; step <= questTalkMenuDepth; ++step)
    {
        if (menu.GetSenderGUID() != guid)
            return;

        if (menu.GetMenuId() == talk.menuId)
        {
            GossipMenuItem const* item = menu.GetItem(talk.optionId);
            if (item && IsFreeOption(*item))
                choose(talk.optionId);
            return;
        }

        bool found = false;
        uint32 next = 0;
        for (auto const& [optionId, item] : menu.GetMenuItems())
        {
            GossipMenuItemData const* itemData = menu.GetItemData(optionId);
            if (!itemData || !IsFreeOption(item) || itemData->GossipActionMenuId == menu.GetMenuId())
                continue;

            if (itemData->GossipActionMenuId != talk.menuId &&
                !LeadsToMenu(itemData->GossipActionMenuId, talk.menuId, questTalkMenuDepth))
                continue;

            next = optionId;
            found = true;
            break;
        }

        if (!found)
            return;

        choose(next);
    }
}

bool NewRpgDoQuestAction::HasQuestTalkCredit(NewRpgInfo::DoQuest const& data)
{
    QuestStatusMap const& statusMap = bot->getQuestStatusMap();
    auto const status = statusMap.find(data.questId);
    if (status == statusMap.end())
        return true;

    if (data.questTalkIdx >= QUEST_OBJECTIVES_COUNT)
        return status->second.Explored;

    return status->second.CreatureOrGOCount[data.questTalkIdx] > data.questTalkCountBefore;
}

bool NewRpgDoQuestAction::AwaitQuestTalkCredit(NewRpgInfo::DoQuest& data)
{
    if (!HasQuestTalkCredit(data))
    {
        // The talk can start a fight; the creature is tried again when nobody else is left.
        if (bot->IsInCombat())
        {
            data.questTalkedAt = 0;
            return false;
        }

        if (GetMSTimeDiffToNow(data.questTalkedAt) < data.questTalkWait)
            return true;

        data.questTalkedAt = 0;
        if (++data.questTalkFailures >= questTalkMaxFailures)
        {
            data.questTalkFailures = 0;
            data.questTalkNoCredit |= static_cast<uint16>(1u << data.questTalkIdx);
        }
        return false;
    }

    data.questTalkedAt = 0;
    data.questTalkFailures = 0;
    if (data.objectiveIdx != data.questTalkIdx)
        return false;

    // Credited: choose the next point afresh, the objective may need more creatures.
    data.pos = WorldPosition();
    data.lastReachPOI = 0;
    return true;
}

bool NewRpgDoQuestAction::IsQuestTalker(Creature* creature)
{
    // The checks of Player::GetNPCIfCanInteractWith a walk to the creature does not change.
    return creature->IsAlive() && creature->IsInWorld() && bot->CanSeeOrDetect(creature) &&
           !creature->GetCharmerGUID() && !creature->IsInCombat() &&
           creature->GetReactionTo(bot) > REP_UNFRIENDLY && !creature->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE);
}

Creature* NewRpgDoQuestAction::FindQuestTalker(NewRpgInfo::DoQuest& data,
                                               std::vector<DCQuestTalk::Talk> const& talks)
{
    std::vector<uint32> entries;
    for (DCQuestTalk::Talk const& talk : talks)
        if (std::find(entries.begin(), entries.end(), talk.creature) == entries.end())
            entries.push_back(talk.creature);

    std::list<Creature*> creatures;
    for (uint32 entry : entries)
    {
        std::list<Creature*> found;
        bot->GetCreatureListWithEntryInGrid(found, entry, questObjectSearchRadius);
        creatures.splice(creatures.end(), found);
    }

    auto const nearest = [&](bool talkedTo)
    {
        Creature* best = nullptr;
        float bestDist = questObjectSearchRadius;
        for (Creature* creature : creatures)
        {
            bool const known = std::find(data.questTalkedTo.begin(), data.questTalkedTo.end(),
                                         creature->GetGUID()) != data.questTalkedTo.end();
            float const dist = bot->GetExactDist(creature);
            if (known != talkedTo || dist > bestDist || !IsQuestTalker(creature))
                continue;

            best = creature;
            bestDist = dist;
        }
        return best;
    };

    if (Creature* creature = nearest(false))
        return creature;

    // Everyone here was asked before: start over, once in a while.
    if (data.questTalkRestartedAt && GetMSTimeDiffToNow(data.questTalkRestartedAt) < questTalkRestartGap)
        return nullptr;

    Creature* creature = nearest(true);
    if (creature)
    {
        data.questTalkRestartedAt = getMSTime();
        data.questTalkedTo.clear();
    }

    return creature;
}
