/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCQuestTalk.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

#include "Creature.h"
#include "DCSpawnEntries.h"
#include "DatabaseEnv.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "QueryResult.h"
#include "QuestDef.h"
#include "SmartScriptMgr.h"

namespace
{
using DCQuestTalk::Talk;
using DCQuestTalk::Way;

struct Spawn
{
    WorldPosition pos;
    uint32 phaseMask;
};

std::unordered_map<uint32, std::vector<Talk>> Talks;       // kill credit -> how to get it
std::unordered_map<uint32, std::vector<Talk>> QuestTalks;  // quest -> how to get its event
std::unordered_map<uint32, std::vector<Spawn>> Spawns;     // creature of QuestTalks -> its spawns

struct Credit
{
    bool isQuest;  // the event of quest `id`, else the kill credit of creature `id`
    uint32 id;
    uint32 delay;
};

// What one SmartAI event leads to for the player who set it off.
struct Outcome
{
    std::vector<Credit> credits;
    int32 teleportMap{-1};  // it teleports the player to this map
    bool leaves{false};     // it puts the player on a flight or on several maps, which no quest step should do to a bot

    // Notes the credit or the journey of one action.
    void AddAction(SmartScriptHolder const& e, uint32 delay)
    {
        switch (e.GetActionType())
        {
            case SMART_ACTION_CALL_KILLEDMONSTER:
                if (e.action.killedMonster.creature)
                    credits.push_back({false, e.action.killedMonster.creature, delay});
                break;
            case SMART_ACTION_CALL_AREAEXPLOREDOREVENTHAPPENS:
            case SMART_ACTION_CALL_GROUPEVENTHAPPENS:
                if (e.action.quest.quest)
                    credits.push_back({true, e.action.quest.quest, delay});
                break;
            case SMART_ACTION_TELEPORT:
                AddTeleport(e.action.teleport.mapID);
                break;
            case SMART_ACTION_ACTIVATE_TAXI:
                leaves = true;
                break;
            default:
                break;
        }
    }

    void AddTeleport(uint32 mapId)
    {
        leaves |= teleportMap >= 0 && teleportMap != static_cast<int32>(mapId);
        teleportMap = static_cast<int32>(mapId);
    }
};

void FollowActionList(uint32 listId, Outcome& outcome)
{
    uint32 delay = 0;
    for (SmartScriptHolder const& e : sSmartScriptMgr->GetScript(static_cast<int32>(listId),
                                                                 SMART_SCRIPT_TYPE_TIMED_ACTIONLIST))
    {
        delay += e.event.minMaxRepeat.max;
        outcome.AddAction(e, delay);
    }
}

Outcome FollowEvent(SmartAIEventList const& events, SmartScriptHolder const& first)
{
    Outcome outcome;
    SmartScriptHolder const* e = &first;
    for (size_t step = 0; step <= events.size(); ++step)
    {
        if (e->GetActionType() == SMART_ACTION_CALL_TIMED_ACTIONLIST)
            FollowActionList(e->action.timedActionList.id, outcome);
        else
            outcome.AddAction(*e, 0);

        // link 0 means no link
        if (!e->link)
            break;

        uint32 const link = e->link;
        auto const next = std::find_if(events.begin(), events.end(),
                                       [link](SmartScriptHolder const& other) { return other.event_id == link; });
        if (next == events.end())
            break;

        e = &*next;
    }

    return outcome;
}

using SpellsByCredit = std::unordered_map<uint32, std::unordered_set<uint32>>;

// The on-use spells of the items the quest gives or asks for.
std::unordered_set<uint32> QuestItemSpells(Quest const* quest)
{
    std::unordered_set<uint32> spells;
    auto const add = [&spells](uint32 itemId)
    {
        ItemTemplate const* proto = itemId ? sObjectMgr->GetItemTemplate(itemId) : nullptr;
        if (!proto)
            return;

        for (_Spell const& spell : proto->Spells)
            if (spell.SpellId > 0 && spell.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE)
                spells.insert(static_cast<uint32>(spell.SpellId));
    };

    add(quest->GetSrcItemId());
    for (uint32 itemId : quest->RequiredItemId)
        add(itemId);
    for (uint32 itemId : quest->ItemDrop)
        add(itemId);

    return spells;
}

void AddTalk(std::vector<Talk>& talks, Talk const& talk)
{
    auto const same = [&talk](Talk const& other)
    {
        return other.creature == talk.creature && other.way == talk.way && other.menuId == talk.menuId &&
               other.optionId == talk.optionId && other.spellId == talk.spellId;
    };
    if (std::none_of(talks.begin(), talks.end(), same))
        talks.push_back(talk);
}
}  // namespace

void DCQuestTalk::Init()
{
    Talks.clear();
    QuestTalks.clear();
    Spawns.clear();

    // Only the credits and events some quest asks for are kept.
    std::unordered_set<uint32> wanted;
    std::unordered_set<uint32> eventQuests;
    SpellsByCredit creditSpells;  // the item spells of the quests that ask for the kill credit
    SpellsByCredit eventSpells;   // the item spells of the quest
    for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
    {
        std::unordered_set<uint32> const spells = QuestItemSpells(quest);
        if (quest->HasSpecialFlag(QUEST_SPECIAL_FLAGS_EXPLORATION_OR_EVENT))
        {
            eventQuests.insert(questId);
            eventSpells[questId] = spells;
        }

        for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
        {
            if (quest->RequiredNpcOrGo[i] <= 0)
                continue;

            uint32 const credit = static_cast<uint32>(quest->RequiredNpcOrGo[i]);
            wanted.insert(credit);
            creditSpells[credit].insert(spells.begin(), spells.end());
        }
    }

    uint32 leaving = 0;
    // 8 spell hit, 62 gossip select, 64 gossip hello, 73 spell click
    if (QueryResult result = WorldDatabase.Query("SELECT DISTINCT entryorguid FROM smart_scripts "
                                                 "WHERE source_type = 0 AND entryorguid > 0 "
                                                 "AND event_type IN (8, 62, 64, 73)"))
    {
        do
        {
            uint32 const entry = static_cast<uint32>((*result)[0].Get<int32>());
            CreatureTemplate const* proto = sObjectMgr->GetCreatureTemplate(entry);
            if (!proto || proto->AIName != "SmartAI")
                continue;

            SmartAIEventList const events =
                sSmartScriptMgr->GetScript(static_cast<int32>(entry), SMART_SCRIPT_TYPE_CREATURE);
            for (SmartScriptHolder const& e : events)
            {
                Talk talk{entry, Way::Hello, 0, 0, 0, 0, -1};
                switch (e.GetEventType())
                {
                    case SMART_EVENT_GOSSIP_HELLO:
                        break;
                    case SMART_EVENT_SPELLHIT:
                        if (!e.event.spellHit.spell)
                            continue;
                        talk.way = Way::Item;
                        talk.spellId = e.event.spellHit.spell;
                        break;
                    case SMART_EVENT_GOSSIP_SELECT:
                        talk.way = Way::Option;
                        talk.menuId = e.event.gossip.sender;
                        talk.optionId = e.event.gossip.action;
                        break;
                    case SMART_EVENT_ON_SPELLCLICK:
                        // A vehicle's click seats the bot, which would not get off again.
                        if (proto->VehicleId)
                            continue;
                        talk.way = Way::Click;
                        break;
                    default:
                        continue;
                }

                Outcome const outcome = FollowEvent(events, e);
                for (Credit const& credit : outcome.credits)
                {
                    if (!(credit.isQuest ? eventQuests : wanted).count(credit.id))
                        continue;

                    // Any other spell is a player's own or another creature's.
                    if (talk.way == Way::Item &&
                        !(credit.isQuest ? eventSpells : creditSpells)[credit.id].count(talk.spellId))
                        continue;

                    if (outcome.leaves)
                    {
                        ++leaving;
                        continue;
                    }

                    talk.creditDelay = credit.delay;
                    talk.onlyOnMap = outcome.teleportMap;
                    AddTalk((credit.isQuest ? QuestTalks : Talks)[credit.id], talk);
                    if (credit.isQuest)
                        Spawns[entry];
                }
            }
        } while (result->NextRow());
    }
    size_t const smart = Talks.size();

    // A C++ script cannot be read; its creature is tried when it is the objective itself and has a gossip.
    for (uint32 credit : wanted)
    {
        CreatureTemplate const* proto = sObjectMgr->GetCreatureTemplate(credit);
        if (proto && proto->ScriptID && (proto->npcflag & UNIT_NPC_FLAG_GOSSIP) && !Talks.count(credit))
            AddTalk(Talks[credit], {credit, Way::Script, 0, 0, 0, 0, -1});
    }

    if (!Spawns.empty())
        for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
            for (uint32 entry : DCCreatureSpawnEntries(data))
            {
                auto const spawns = Spawns.find(entry);
                if (spawns != Spawns.end())
                    spawns->second.push_back(
                        {WorldPosition(data.mapid, data.posX, data.posY, data.posZ, data.orientation), data.phaseMask});
            }

    LOG_INFO("playerbots",
             "Quest talks: {} kill credits come from talking to a creature, clicking it or using an item on it, {} "
             "from SmartAI and {} from scripted gossip, and the events of {} quests; {} left out because they put the "
             "player on a flight",
             Talks.size(), smart, Talks.size() - smart, QuestTalks.size(), leaving);
}

std::vector<DCQuestTalk::Talk> const& DCQuestTalk::GetTalks(uint32 credit)
{
    static std::vector<Talk> const none;
    auto const talks = Talks.find(credit);
    return talks != Talks.end() ? talks->second : none;
}

std::vector<DCQuestTalk::Talk> const& DCQuestTalk::GetQuestTalks(uint32 questId)
{
    static std::vector<Talk> const none;
    auto const talks = QuestTalks.find(questId);
    return talks != QuestTalks.end() ? talks->second : none;
}

std::vector<WorldPosition> DCQuestTalk::GetQuestTalkPositions(uint32 questId, uint32 mapId, uint32 phaseMask)
{
    std::vector<WorldPosition> positions;
    for (Talk const& talk : GetQuestTalks(questId))
    {
        auto const spawns = Spawns.find(talk.creature);
        if (spawns == Spawns.end())
            continue;

        // Phase 1 always counts, as in DCQuestSpawnIndex.
        for (Spawn const& spawn : spawns->second)
            if (spawn.pos.GetMapId() == mapId && (spawn.phaseMask & (phaseMask | PHASEMASK_NORMAL)))
                positions.push_back(spawn.pos);
    }

    return positions;
}

std::vector<std::pair<uint32, uint32>> DCQuestTalk::GetOtherTalkers()
{
    std::vector<std::pair<uint32, uint32>> others;
    for (auto const& [credit, talks] : Talks)
        for (Talk const& talk : talks)
            if (talk.creature != credit)
                others.emplace_back(credit, talk.creature);

    return others;
}
