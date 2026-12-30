/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

// DarkChaos: the talk step of NewRpgDoQuestAction. A quest objective whose kill credit, or a quest whose event, comes
// from a gossip, a spell click or the quest's item used on a creature is done at that creature, see DCQuestTalk.

#include <algorithm>
#include <list>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

#include "Creature.h"
#include "DCQuestSpawnIndex.h"
#include "DCQuestTalk.h"
#include "GossipDef.h"
#include "Item.h"
#include "NewRpgDoQuest.h"
#include "NewRpgInfo.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "Playerbots.h"
#include "QuestDef.h"
#include "Spell.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Timer.h"
#include "WorldPacket.h"

namespace
{
// How many options lie between `menuId` and `target`, nothing when it takes more than `limit`.
std::optional<uint32> StepsToMenu(uint32 menuId, uint32 target, uint32 limit)
{
    std::unordered_set<uint32> seen{menuId};
    std::vector<uint32> menus{menuId};
    for (uint32 steps = 0; steps <= limit && !menus.empty(); ++steps)
    {
        std::vector<uint32> next;
        for (uint32 const menu : menus)
        {
            if (menu == target)
                return steps;

            GossipMenuItemsMapBounds const bounds = sObjectMgr->GetGossipMenuItemsMapBounds(menu);
            for (auto itr = bounds.first; itr != bounds.second; ++itr)
                if (itr->second.ActionMenuID && seen.insert(itr->second.ActionMenuID).second)
                    next.push_back(itr->second.ActionMenuID);
        }

        menus = std::move(next);
    }

    return std::nullopt;
}

// An option a bot may choose: no code to type in and nothing to pay.
bool IsFreeOption(GossipMenuItem const& item) { return !item.IsCoded && !item.BoxMoney; }

// True when an item of the quest is to be used on creature `entry`.
bool TakesItem(std::vector<DCQuestTalk::Talk> const& talks, uint32 entry)
{
    return std::any_of(talks.begin(), talks.end(), [entry](DCQuestTalk::Talk const& talk)
                       { return talk.way == DCQuestTalk::Way::Item && talk.creature == entry; });
}

// True when the talk is one with this creature as it is now: some items work on a dead creature only.
bool IsWith(DCQuestTalk::Talk const& talk, Creature const* creature)
{
    return talk.creature == creature->GetEntry() && talk.onDead != creature->IsAlive();
}

// The use of an item on this creature as it is now, null when there is none.
DCQuestTalk::Talk const* FindItemUse(std::vector<DCQuestTalk::Talk> const& talks, Creature const* creature)
{
    auto const use = std::find_if(talks.begin(), talks.end(), [creature](DCQuestTalk::Talk const& talk)
                                  { return talk.way == DCQuestTalk::Way::Item && IsWith(talk, creature); });
    return use != talks.end() ? &*use : nullptr;
}

// The click on this creature, null when there is none.
DCQuestTalk::Talk const* FindClick(std::vector<DCQuestTalk::Talk> const& talks, Creature const* creature)
{
    auto const click = std::find_if(talks.begin(), talks.end(), [creature](DCQuestTalk::Talk const& talk)
                                    { return talk.way == DCQuestTalk::Way::Click && IsWith(talk, creature); });
    return click != talks.end() ? &*click : nullptr;
}
}  // namespace

std::vector<DCQuestTalk::Talk> NewRpgDoQuestAction::GetObjectiveTalks(Quest const* quest, int32 objectiveIdx)
{
    std::vector<DCQuestTalk::Talk> talks;
    if (!quest)
        return talks;

    if (objectiveIdx == DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX)
        talks = DCQuestTalk::GetQuestTalks(quest->GetQuestId());
    else if (objectiveIdx >= 0 && objectiveIdx < QUEST_OBJECTIVES_COUNT && quest->RequiredNpcOrGo[objectiveIdx] > 0)
        talks = DCQuestTalk::GetTalks(static_cast<uint32>(quest->RequiredNpcOrGo[objectiveIdx]));

    // The spell may be another quest's item, or the bot has used its item up.
    std::erase_if(talks, [&](DCQuestTalk::Talk const& talk)
                  { return talk.way == DCQuestTalk::Way::Item && !FindQuestItem(quest, talk.spellId); });
    return talks;
}

Item* NewRpgDoQuestAction::FindQuestItem(Quest const* quest, uint32 spellId)
{
    auto const carried = [&](uint32 itemId) -> Item*
    {
        ItemTemplate const* proto = itemId ? sObjectMgr->GetItemTemplate(itemId) : nullptr;
        if (!proto)
            return nullptr;

        for (_Spell const& spell : proto->Spells)
            if (spell.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE && spell.SpellId == static_cast<int32>(spellId))
                return bot->GetItemByEntry(itemId);

        return nullptr;
    };

    if (Item* item = carried(quest->GetSrcItemId()))
        return item;
    for (uint32 itemId : quest->RequiredItemId)
        if (Item* item = carried(itemId))
            return item;
    for (uint32 itemId : quest->ItemDrop)
        if (Item* item = carried(itemId))
            return item;

    return nullptr;
}

bool NewRpgDoQuestAction::TalkForQuest(NewRpgInfo::DoQuest& data)
{
    if (data.questTalkedAt && AwaitQuestTalkCredit(data))
        return true;

    int32 const objectiveIdx = data.objectiveIdx;
    Quest const* quest = sObjectMgr->GetQuestTemplate(data.questId);
    std::vector<DCQuestTalk::Talk> const talks = GetObjectiveTalks(quest, objectiveIdx);
    data.questTalkTakesItem = false;
    if (talks.empty() || (data.questTalkNoCredit & (1u << objectiveIdx)) || !bot->IsAlive() || bot->IsInCombat() ||
        bot->GetDistance(data.pos) > questObjectSearchRadius)
        return false;

    data.questTalkTakesItem = std::any_of(talks.begin(), talks.end(), [](DCQuestTalk::Talk const& talk)
                                          { return talk.way == DCQuestTalk::Way::Item; });
    Creature* talker = data.questTalker ? botAI->GetCreature(data.questTalker) : nullptr;
    if (!talker || !IsQuestTalker(talker, talks))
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
        data.questTalkerIsPrey = !talker->IsAlive() || bot->IsValidAttackTarget(talker);
    }

    float const distance = GetQuestTalkDistance(talker, talks);
    if (!talker->IsWithinDistInMap(bot, distance) ||
        (distance > INTERACTION_DISTANCE && !bot->IsWithinLOSInMap(talker)))
    {
        // A fight or a rest on the way is no time spent walking to the creature.
        uint32 const now = getMSTime();
        uint32 const pause = getMSTimeDiff(data.questTalkerApproachedAt, now);
        data.questTalkerApproachedAt = now;
        if (pause > questObjectPause)
            data.questTalkerSince += pause;

        // A click is tried from where the bot got to when it gets no closer.
        bool const late = getMSTimeDiff(data.questTalkerSince, now) >= questObjectReachTime;
        if (late && (!FindClick(talks, talker) || !talker->IsWithinDistInMap(bot, INTERACTION_DISTANCE)))
        {
            // Out of reach: another one may stand better.
            data.questTalkedTo.push_back(data.questTalker);
            data.questTalker.Clear();
            return false;
        }

        if (!late)
        {
            MoveToQuestTalker(talker, distance);
            return true;
        }
    }

    if (bot->IsNonMeleeSpellCast(false))
        return true;

    QuestStatusMap const& statusMap = bot->getQuestStatusMap();
    auto const status = statusMap.find(data.questId);
    if (status == statusMap.end())
        return false;

    // An item is used standing and on foot, and not before its cooldown is over: the bot goes on with its other work
    // until then, or waits a moment beside a creature it would else kill. The spell of a click asks for the same.
    if ((TakesItem(talks, talker->GetEntry()) || FindClick(talks, talker)) && (bot->isMoving() || bot->IsMounted()))
    {
        if (bot->isMoving())
            bot->StopMoving();
        if (bot->IsMounted())
            bot->RemoveAurasByType(SPELL_AURA_MOUNTED);
        return true;
    }

    if (bot->isMoving())
        bot->StopMoving();

    for (DCQuestTalk::Talk const& talk : talks)
    {
        if (talk.way != DCQuestTalk::Way::Item || !IsWith(talk, talker))
            continue;

        Item* item = FindQuestItem(quest, talk.spellId);
        if (item && bot->GetSpellHistory()->HasCooldown(talk.spellId, item->GetEntry()))
            return data.IsSparingPrey();
    }

    std::vector<DCQuestTalk::Talk> ways;
    uint32 wait = questObjectCreditWait;
    for (DCQuestTalk::Talk const& talk : talks)
    {
        if (!IsWith(talk, talker) ||
            (talk.onlyOnMap >= 0 && static_cast<uint32>(talk.onlyOnMap) != bot->GetMapId()))
            continue;

        ways.push_back(talk);
        wait = std::max(wait, talk.creditDelay + questObjectCreditWait);
    }

    bool const counted = objectiveIdx < QUEST_OBJECTIVES_COUNT;
    uint32 const questId = data.questId;
    uint16 const countBefore = counted ? status->second.CreatureOrGOCount[objectiveIdx] : 0;
    ObjectGuid const guid = data.questTalker;
    data.questTalkedAt = getMSTime();
    data.questTalkIdx = objectiveIdx;
    data.questTalkCountBefore = countBefore;
    data.questTalkWait = wait;
    data.questTalker.Clear();
    data.questTalkedTo.push_back(guid);

    // From here on `data` and `status` are not touched: what the talk sets off (a teleport, the quest's end) may give
    // the bot another task, whose state then lies where `data` was.
    for (DCQuestTalk::Talk const& talk : ways)
    {
        // An earlier way may have sent the creature away or given the credit.
        talker = botAI->GetCreature(guid);
        if (!talker || !IsQuestTalker(talker, talks) || HasQuestTalkCredit(questId, objectiveIdx, countBefore) ||
            bot->IsNonMeleeSpellCast(false))
            break;

        if (talk.way == DCQuestTalk::Way::Item)
            UseQuestItemOn(talker, quest, talk.spellId);
        else
            TalkTo(talker, talk);
    }

    return true;
}

void NewRpgDoQuestAction::TalkTo(Creature* talker, DCQuestTalk::Talk const& talk)
{
    ObjectGuid const guid = talker->GetGUID();
    if (talk.way == DCQuestTalk::Way::Click)
    {
        bot->SetFacingToObject(talker);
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

        // The shortest way: a talk can lead back to where it began.
        std::optional<uint32> next;
        uint32 fewest = 0;
        for (auto const& [optionId, item] : menu.GetMenuItems())
        {
            GossipMenuItemData const* itemData = menu.GetItemData(optionId);
            if (!itemData || !itemData->GossipActionMenuId || !IsFreeOption(item))
                continue;

            std::optional<uint32> const steps =
                StepsToMenu(itemData->GossipActionMenuId, talk.menuId, questTalkMenuDepth);
            if (!steps || (next && *steps >= fewest))
                continue;

            next = optionId;
            fewest = *steps;
        }

        if (!next)
            return;

        choose(*next);
    }
}

void NewRpgDoQuestAction::UseQuestItemOn(Creature* target, Quest const* quest, uint32 spellId)
{
    SpellInfo const* spellInfo = sSpellMgr->GetSpellInfo(spellId);
    Item* item = FindQuestItem(quest, spellId);
    if (!spellInfo || !item)
        return;

    bot->SetFacingToObject(target);

    // As the client sends it: a spell that asks for a creature or a place gets this one, any other finds its own.
    constexpr uint8 castCount = 1;
    constexpr uint8 castFlags = 0;
    constexpr uint32 glyphIndex = 0;
    WorldPacket packet(CMSG_USE_ITEM, 64);
    packet << item->GetBagSlot() << item->GetSlot() << castCount << spellId << item->GetGUID() << glyphIndex
           << castFlags;
    if (spellInfo->GetExplicitTargetMask() & TARGET_FLAG_UNIT_MASK)
        packet << uint32(TARGET_FLAG_UNIT) << target->GetGUID().WriteAsPacked();
    else if (spellInfo->GetExplicitTargetMask() & TARGET_FLAG_DEST_LOCATION)
        packet << uint32(TARGET_FLAG_DEST_LOCATION) << uint8(0) << target->GetPositionX() << target->GetPositionY()
               << target->GetPositionZ();
    else
        packet << uint32(TARGET_FLAG_NONE);

    // The use can consume and delete the item: it is not read after this.
    bot->GetSession()->HandleUseItemOpcode(packet);
}

bool NewRpgDoQuestAction::HasQuestTalkCredit(uint32 questId, int32 objectiveIdx, uint16 countBefore)
{
    QuestStatusMap const& statusMap = bot->getQuestStatusMap();
    auto const status = statusMap.find(questId);
    if (status == statusMap.end())
        return true;

    if (objectiveIdx >= QUEST_OBJECTIVES_COUNT)
        return status->second.Explored;

    return status->second.CreatureOrGOCount[objectiveIdx] > countBefore;
}

bool NewRpgDoQuestAction::AwaitQuestTalkCredit(NewRpgInfo::DoQuest& data)
{
    if (!HasQuestTalkCredit(data.questId, data.questTalkIdx, data.questTalkCountBefore))
    {
        // The talk can start a fight; the creature is tried again when nobody else is left.
        if (bot->IsInCombat())
        {
            data.questTalkedAt = 0;
            return false;
        }

        // An item's spell gives the credit when its cast ends.
        if (bot->IsNonMeleeSpellCast(false))
            data.questTalkedAt = getMSTime();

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

bool NewRpgDoQuestAction::IsQuestTalker(Creature* creature, std::vector<DCQuestTalk::Talk> const& talks)
{
    if (!creature->IsInWorld() || !bot->CanSeeOrDetect(creature) || creature->GetCharmerGUID() ||
        creature->IsInCombat())
        return false;

    if (TakesItem(talks, creature->GetEntry()))
    {
        DCQuestTalk::Talk const* use = FindItemUse(talks, creature);
        if (!use)
            return false;

        // An item works on markers nobody can select too.
        if (use->onDead || creature->GetReactionTo(bot) > REP_HOSTILE || !bot->IsValidAttackTarget(creature) ||
            creature->GetCreatureType() == CREATURE_TYPE_NOT_SPECIFIED)
            return true;

        // One that would fight back needs an item that reaches it from a distance; else, and when it is an elite, it is
        // left to the grind strategy.
        return use->range >= DCQuestTalk::ITEM_FAR_RANGE && !creature->isElite() && !creature->IsInEvadeMode();
    }

    // The checks of Player::GetNPCIfCanInteractWith a walk to the creature does not change.
    return creature->IsAlive() && creature->GetReactionTo(bot) > REP_UNFRIENDLY &&
           !creature->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE);
}

float NewRpgDoQuestAction::GetQuestTalkDistance(Creature* talker, std::vector<DCQuestTalk::Talk> const& talks)
{
    DCQuestTalk::Talk const* use = FindItemUse(talks, talker);
    DCQuestTalk::Talk const* click = use ? nullptr : FindClick(talks, talker);
    if (click && click->range > 0.0f)
        return std::clamp(click->range - 1.0f, 1.0f, INTERACTION_DISTANCE);

    if (!use || use->range <= 0.0f)
        return INTERACTION_DISTANCE;

    if (use->range >= DCQuestTalk::ITEM_FAR_RANGE && talker->IsAlive() && bot->IsValidAttackTarget(talker))
        return std::min(use->range - questItemRangeMargin, questItemMaxDistance);

    return std::clamp(use->range - 1.0f, 1.0f, INTERACTION_DISTANCE);
}

void NewRpgDoQuestAction::MoveToQuestTalker(Creature* talker, float distance)
{
    // Close by, or behind something: up to the creature.
    if (distance <= INTERACTION_DISTANCE || talker->IsWithinDistInMap(bot, distance))
    {
        MoveWorldObjectTo(talker->GetGUID(), questObjectApproachDistance);
        return;
    }

    // Straight towards the creature, but not closer than the item asks for.
    if (IsWaitingForLastMove(MovementPriority::MOVEMENT_NORMAL))
        return;

    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    talker->GetNearPoint(bot, x, y, z, bot->GetObjectSize(), distance - questItemRangeMargin, talker->GetAngle(bot));
    MoveTo(talker->GetMapId(), x, y, z, false, false, false, true);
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
            if (known != talkedTo || dist > bestDist || !IsQuestTalker(creature, talks))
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
