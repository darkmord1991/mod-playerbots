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
#include "ReputationMgr.h"
#include "ServerFacade.h"
#include "SharedDefines.h"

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

    if (master && (master == bot || master->GetMapId() != bot->GetMapId() || master->IsBeingTeleported() ||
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

        if (!unit->IsInWorld() || unit->IsDuringRemoveFromWorld())
            continue;

        if (unit->ToCreature() && !unit->ToCreature()->GetCreatureTemplate()->lootid &&
            bot->GetReactionTo(unit) >= REP_NEUTRAL)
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

        if (Creature* creature = unit->ToCreature())
            if (CreatureTemplate const* CreatureTemplate = creature->GetCreatureTemplate())
                if (CreatureTemplate->rank > CREATURE_ELITE_NORMAL && !AI_VALUE(bool, "can fight elite"))
                    continue;

        // DarkChaos: the item of an open quest is to be used on it while it lives, and no other quest wants it dead.
        if (unit->IsCreature() && GetItemTarget(unit->ToCreature()) == ItemTarget::Alive && !isNeededForQuest(unit))
            continue;

        if (!bot->IsWithinLOSInMap(unit))
        {
            continue;
        }

        bool inactiveGrindStatus = botAI->rpgInfo.GetStatus() != RPG_WANDER_RANDOM && botAI->rpgInfo.GetStatus() != RPG_IDLE;

        float aggroRange = 30.0f;
        if (unit->ToCreature())
            aggroRange = std::min(30.0f, unit->ToCreature()->GetAggroRange(bot) + 10.0f);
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
            botAI->lowPriorityQuest.count(use.questId))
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
