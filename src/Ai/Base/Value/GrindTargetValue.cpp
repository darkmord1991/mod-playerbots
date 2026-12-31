/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "GrindTargetValue.h"
#include "DCQuestSpawnIndex.h"
#include "DCQuestTalk.h"
#include "NewRpgInfo.h"
#include "Playerbots.h"
#include "PlayerMovementMgr.h"
#include "ReputationMgr.h"
#include "ServerFacade.h"
#include "SharedDefines.h"

namespace
{
// Health times damage, in parts of a common creature of its level. Common creatures of levels 80-120 have 4.
constexpr float MAX_ELITE_STRENGTH_ALONE = 5.0f;

// How long a creature the bot could not get to is no grind target.
constexpr uint32 REFUSED_MS = 10 * MINUTE * IN_MILLISECONDS;

// DarkChaos: True when one bot can win against the creature. A rare is no elite (Creature::isElite).
bool IsBeatableAlone(Player* bot, Creature* creature)
{
    if (!creature->isElite())
        return true;

    CreatureTemplate const* proto = creature->GetCreatureTemplate();
    return proto->rank != CREATURE_ELITE_WORLDBOSS && creature->GetLevel() <= bot->GetLevel() + 1 &&
           proto->ModHealth * proto->DamageModifier <= MAX_ELITE_STRENGTH_ALONE;
}
}

Unit* GrindTargetValue::Get()
{
    Unit* target = TargetValue::Get();
    if (target && (target->IsDuringRemoveFromWorld() || !target->IsAlive()))
    {
        Reset();
        target = TargetValue::Get();
    }

    return target;
}

void GrindTargetValue::Refuse(ObjectGuid guid)
{
    std::erase_if(refused, [guid](auto const& entry)
                  { return entry.first == guid || GetMSTimeDiffToNow(entry.second) >= REFUSED_MS; });
    refused.emplace_back(guid, getMSTime());
    Reset();
}

bool GrindTargetValue::IsRefused(ObjectGuid guid) const
{
    return std::any_of(refused.begin(), refused.end(), [guid](auto const& entry)
                       { return entry.first == guid && GetMSTimeDiffToNow(entry.second) < REFUSED_MS; });
}

bool GrindTargetValue::IsOnTheRoad() const
{
    switch (botAI->rpgInfo.GetStatus())
    {
        case RPG_GO_GRIND:
        case RPG_GO_CAMP:
        case RPG_TRAVEL_FLIGHT:
            return true;
        case RPG_DO_QUEST:
        {
            auto const* quest = std::get_if<NewRpgInfo::DoQuest>(&botAI->rpgInfo.data);
            return quest && !quest->lastReachPOI;
        }
        default:
            return false;
    }
}

Unit* GrindTargetValue::Calculate()
{
    uint32 memberCount = 1;
    Group* group = bot->GetGroup();
    if (group)
        memberCount = group->GetMembersCount();

    Unit* target = nullptr;
    uint32 assistCount = 0;
    while (!target && assistCount < memberCount)
    {
        target = FindTargetForGrinding(assistCount++);
    }

    return target;
}

Unit* GrindTargetValue::FindTargetForGrinding(uint32 assistCount)
{
    Group* group = bot->GetGroup();
    Player* master = GetMaster();

    if (master && (master == bot || master->GetMapId() != bot->GetMapId() ||
                   master->GetMovementMgr().IsBeingTeleported() ||
                   !GET_PLAYERBOT_AI(master)))
        master = nullptr;

    GuidVector attackers = context->GetValue<GuidVector>("attackers")->Get();
    for (ObjectGuid const guid : attackers)
    {
        Unit* unit = botAI->GetUnit(guid);
        if (!unit || !unit->IsAlive())
            continue;

        return unit;
    }

    GuidVector targets = *context->GetValue<GuidVector>("possible targets");
    if (targets.empty())
        return nullptr;

    float distance = 0;
    Unit* result = nullptr;
    bool const onTheRoad = IsOnTheRoad();
    // Casters keep the 10 yd on the road too: without them the creature is there before the first cast is out.
    float const headStart = !onTheRoad || PlayerbotAI::IsCaster(bot, true) ? 10.0f : 0.0f;
    std::unordered_map<uint32, bool> needForQuestMap;
    auto const isNeededForQuest = [&](Unit* unit)
    {
        auto const [needed, isNew] = needForQuestMap.try_emplace(unit->GetEntry(), false);
        if (isNew)
            needed->second = needForQuest(unit);

        return needed->second;
    };

    for (ObjectGuid const guid : targets)
    {
        Unit* unit = botAI->GetUnit(guid);
        if (!unit)
            continue;

        if (!unit->IsInWorld() || unit->IsDuringRemoveFromWorld() || IsRefused(guid))
            continue;

        // DarkChaos: unless the quest the bot is out for wants it destroyed.
        if (unit->ToCreature() && !unit->ToCreature()->GetCreatureTemplate()->lootid &&
            bot->GetReactionTo(unit) >= REP_NEUTRAL && !IsThingToDestroy(unit->ToCreature()))
            continue;

        if (!bot->IsHostileTo(unit) && unit->GetNpcFlags() != UNIT_NPC_FLAG_NONE)
            continue;

        // DarkChaos: a creature too low to give experience is fought when the quest the bot is out for asks for it.
        if (!bot->isHonorOrXPTarget(unit) &&
            (!unit->IsCreature() || botAI->rpgInfo.GetStatus() != RPG_DO_QUEST || !isNeededForQuest(unit)))
            continue;

        if (abs(bot->GetPositionZ() - unit->GetPositionZ()) > INTERACTION_DISTANCE)
            continue;

        if (!bot->InBattleground() && GetTargetingPlayerCount(unit) > assistCount)
            continue;

        // if (!bot->InBattleground() && master && master->GetDistance(unit) >= sPlayerbotAIConfig.GrindDistance &&
        // !sRandomPlayerbotMgr.IsRandomBot(bot)) continue;

        // Bots in bot-groups no have a more limited range to look for grind target
        if (!bot->InBattleground() && master && botAI->HasStrategy("follow", BotState::BOT_STATE_NON_COMBAT) &&
            ServerFacade::instance().GetDistance2d(master, unit) > sPlayerbotAIConfig.LootDistance)
        {
            if (botAI->HasStrategy("debug grind", BotState::BOT_STATE_NON_COMBAT))
                botAI->TellMaster(chat->FormatWorldobject(unit) + " ignored (far from master).");
            continue;
        }

        if (!bot->InBattleground() && (int)unit->GetLevel() - (int)bot->GetLevel() > 4 && !unit->GetGUID().IsPlayer())
            continue;

        // DarkChaos: "can fight elite" is true in a group only. A bot alone leaves rares and elites in peace, unless it
        // is out for a quest, one of its quests wants the creature dead and it can win.
        if (Creature* creature = unit->ToCreature())
            if (creature->GetCreatureTemplate()->rank > CREATURE_ELITE_NORMAL && !AI_VALUE(bool, "can fight elite") &&
                (botAI->rpgInfo.GetStatus() != RPG_DO_QUEST || !IsBeatableAlone(bot, creature) ||
                 !isNeededForQuest(unit)))
                continue;

        // DarkChaos: the item of an open quest is to be used on it while it lives, and no other quest wants it dead.
        if (unit->IsCreature() && GetItemTarget(unit->ToCreature()) == ItemTarget::Alive && !isNeededForQuest(unit))
            continue;

        // DarkChaos: a creature its script keeps alive, unless a quest wants it. Such a fight has no end.
        if (unit->IsCreature() && DCQuestTalk::CannotBeBeaten(unit->GetEntry()) && !isNeededForQuest(unit))
            continue;

        // DarkChaos: a bot on the road leaves creatures in peace that do not attack by themselves, unless a quest wants
        // them. It went from one to the next, often away from its goal, and in a dense zone never arrived.
        if (onTheRoad && unit->IsCreature() && unit->GetReactionTo(bot) > REP_HOSTILE && !isNeededForQuest(unit))
            continue;

        if (!bot->IsWithinLOSInMap(unit))
        {
            continue;
        }

        bool inactiveGrindStatus = botAI->rpgInfo.GetStatus() != RPG_WANDER_RANDOM && botAI->rpgInfo.GetStatus() != RPG_IDLE;

        // DarkChaos: on the road only what is about to attack the bot, without the 10 yd on top (casters keep them).
        float aggroRange = 30.0f;
        if (unit->ToCreature())
            aggroRange = std::min(30.0f, unit->ToCreature()->GetAggroRange(bot) + headStart);
        bool outOfAggro = unit->ToCreature() && bot->GetDistance(unit) > aggroRange;
        if (inactiveGrindStatus && outOfAggro)
        {
            if (!isNeededForQuest(unit))
                continue;
        }

        if (group)
        {
            Group::MemberSlotList const& groupSlot = group->GetMemberSlots();
            for (Group::member_citerator itr = groupSlot.begin(); itr != groupSlot.end(); itr++)
            {
                Player* member = ObjectAccessor::FindPlayer(itr->guid);
                if (!member || !member->IsAlive())
                    continue;

                float d = member->GetDistance(unit);
                if (!result || d < distance)
                {
                    distance = d;
                    result = unit;
                }
            }
        }
        else
        {
            float newdistance = bot->GetDistance(unit);
            if (!result || (newdistance < distance))
            {
                distance = newdistance;
                result = unit;
            }
        }
    }

    return result;
}

GrindTargetValue::ItemTarget GrindTargetValue::GetItemTarget(Creature* creature)
{
    std::vector<DCQuestTalk::ItemUse> const& uses = DCQuestTalk::GetItemUses(creature->GetEntry());
    if (uses.empty())
        return ItemTarget::None;

    ItemTarget target = ItemTarget::None;
    QuestStatusMap const& questMap = bot->getQuestStatusMap();
    for (DCQuestTalk::ItemUse const& use : uses)
    {
        auto const status = questMap.find(use.questId);
        if (status == questMap.end() || status->second.Status != QUEST_STATUS_INCOMPLETE ||
            botAI->IsLowPriorityQuest(use.questId))
            continue;

        Quest const* quest = sObjectMgr->GetQuestTemplate(use.questId);
        if (!quest || !bot->HasItemCount(use.itemId))
            continue;

        bool const done = use.objectiveIdx == DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX
                              ? status->second.Explored
                              : status->second.CreatureOrGOCount[use.objectiveIdx] >=
                                    quest->RequiredNpcOrGoCount[use.objectiveIdx];
        if (done)
            continue;

        if (use.onDead)
        {
            target = ItemTarget::Dead;
            continue;
        }

        // An enemy the bot does not use the item on (NewRpgDoQuestAction::IsQuestTalker) is one like any other.
        if (creature->GetReactionTo(bot) <= REP_HOSTILE &&
            (use.range < DCQuestTalk::ITEM_FAR_RANGE || creature->isElite()))
            continue;

        return ItemTarget::Alive;
    }

    return target;
}

bool GrindTargetValue::IsThingToDestroy(Creature* creature)
{
    auto const* task = std::get_if<NewRpgInfo::DoQuest>(&botAI->rpgInfo.data);
    if (!task || task->pickUp)
        return false;

    // People and dragons a quest names are to be spoken to, led or freed.
    CreatureTemplate const* proto = creature->GetCreatureTemplate();
    if ((proto->type != CREATURE_TYPE_NOT_SPECIFIED && proto->type != CREATURE_TYPE_MECHANICAL &&
         proto->type != CREATURE_TYPE_BEAST) ||
        creature->IsTrigger() || bot->GetReactionTo(creature) != REP_NEUTRAL)
        return false;

    QuestStatusMap const& questMap = bot->getQuestStatusMap();
    auto const status = questMap.find(task->questId);
    Quest const* quest = sObjectMgr->GetQuestTemplate(task->questId);
    if (!quest || status == questMap.end() || status->second.Status != QUEST_STATUS_INCOMPLETE)
        return false;

    uint32 const entry = creature->GetEntry();
    for (uint8 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
    {
        if (quest->RequiredNpcOrGo[i] != static_cast<int32>(entry) ||
            status->second.CreatureOrGOCount[i] >= quest->RequiredNpcOrGoCount[i])
            continue;

        // Where a talk, an object, an item, another creature or the map point gives the credit, it is no thing to kill.
        return DCQuestTalk::GetTalks(entry).empty() && DCQuestTalk::GetCreditObjects(entry).empty() &&
               DCQuestTalk::GetItemUses(entry).empty() && DCQuestTalk::GetScriptedSources(entry).empty() &&
               DCQuestTalk::GetWalkUpReach(entry) == 0.0f &&
               !DCQuestSpawnIndex::IsPointGoal(task->questId, bot->GetMapId(), i);
    }

    return false;
}

bool GrindTargetValue::needForQuest(Unit* target)
{
    if (target->IsCreature() && GetItemTarget(target->ToCreature()) == ItemTarget::Dead)
        return true;

    CreatureTemplate const* proto = target->IsCreature() ? target->ToCreature()->GetCreatureTemplate() : nullptr;
    auto const givesCredit = [&](uint32 credit)
    {
        return target->GetEntry() == credit ||
               (proto && std::find(std::begin(proto->KillCredit), std::end(proto->KillCredit), credit) !=
                             std::end(proto->KillCredit));
    };

    QuestStatusMap& questMap = bot->getQuestStatusMap();
    for (auto& quest : questMap)
    {
        Quest const* questTemplate = sObjectMgr->GetQuestTemplate(quest.first);
        if (!questTemplate)
            continue;

        uint32 questId = questTemplate->GetQuestId();
        if (!questId)
            continue;

        QuestStatus status = bot->GetQuestStatus(questId);

        if (status == QUEST_STATUS_INCOMPLETE)
        {
            QuestStatusData const* questStatus = &bot->getQuestStatusMap()[questId];

            if (questTemplate->GetQuestLevel() > bot->GetLevel() + 5)
                continue;

            for (int j = 0; j < QUEST_OBJECTIVES_COUNT; j++)
            {
                int32 entry = questTemplate->RequiredNpcOrGo[j];

                if (entry && entry > 0)
                {
                    int required = questTemplate->RequiredNpcOrGoCount[j];
                    int available = questStatus->CreatureOrGOCount[j];

                    if (required && available < required && givesCredit(uint32(entry)))
                        return true;
                }
            }
        }
    }

    if (CreatureTemplate const* data = sObjectMgr->GetCreatureTemplate(target->GetEntry()))
    {
        if (uint32 lootId = data->lootid)
        {
            if (LootTemplates_Creature.HaveQuestLootForPlayer(lootId, bot))
            {
                return true;
            }
        }
    }

    return false;
}

uint32 GrindTargetValue::GetTargetingPlayerCount(Unit* unit)
{
    Group* group = bot->GetGroup();
    if (!group)
        return 0;

    uint32 count = 0;
    Group::MemberSlotList const& groupSlot = group->GetMemberSlots();
    for (Group::member_citerator itr = groupSlot.begin(); itr != groupSlot.end(); itr++)
    {
        Player* member = ObjectAccessor::FindPlayer(itr->guid);
        if (!member || !member->IsAlive() || member == bot)
            continue;

        PlayerbotAI* botAI = GET_PLAYERBOT_AI(member);
        if ((botAI && *botAI->GetAiObjectContext()->GetValue<Unit*>("current target") == unit) ||
            (!botAI && member->GetTarget() == unit->GetGUID()))
            ++count;
    }

    return count;
}
