/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCQuestTalk.h"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

#include "ConditionMgr.h"
#include "Creature.h"
#include "DBCStores.h"
#include "DCQuestSpawnIndex.h"
#include "DCSpawnEntries.h"
#include "DatabaseEnv.h"
#include "GameObject.h"
#include "ItemTemplate.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QueryResult.h"
#include "QuestDef.h"
#include "SmartScriptMgr.h"
#include "Spell.h"
#include "SpellInfo.h"
#include "SpellMgr.h"

namespace
{
using DCQuestTalk::ItemUse;
using DCQuestTalk::Talk;
using DCQuestTalk::Way;

struct Spawn
{
    WorldPosition pos;
    uint32 phaseMask;
};

std::unordered_map<uint32, std::vector<Talk>> Talks;       // kill credit -> how to get it
std::unordered_map<uint32, std::vector<Talk>> QuestTalks;  // quest -> how to get its event
std::unordered_map<uint32, std::vector<uint32>> QuestWalkUps;  // quest -> creatures whose sight gives its event
std::unordered_map<uint32, std::vector<Spawn>> Spawns;     // creature of QuestTalks and QuestWalkUps -> its spawns
std::unordered_map<uint32, std::vector<ItemUse>> ItemUses;  // creature -> the quests whose item is used on it
std::unordered_map<uint32, std::vector<uint32>> CreditObjects;  // kill credit -> the objects whose use gives it
std::unordered_set<uint32> CreditObjectEntries;                 // all of these objects
std::unordered_map<uint32, std::vector<uint32>> ScriptedSources;  // kill credit -> creatures, see GetScriptedSources
std::unordered_map<uint32, float> WalkUpReach;                    // those for walking up -> see GetWalkUpReach
std::unordered_set<uint32> Unbeatable;                            // see CannotBeBeaten

// A bot goes at least this close to a creature that gives a credit for walking up to it.
constexpr float WALK_UP_MIN_REACH = 2.0f;

// A timed action list gives an object's credit at most this late: the bot does not wait longer for it.
constexpr uint32 OBJECT_CREDIT_MAX_DELAY = 2 * IN_MILLISECONDS;

// Someone an event turns against the player: a creature it summons, or the script's own creature.
struct Foe
{
    uint32 entry;  // 0: the script's own creature
    uint32 delay;
};

bool IsHostileFaction(uint32 factionId)
{
    FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(factionId);
    return faction && faction->IsHostileToPlayers();
}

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
    std::vector<Foe> foes;
    int32 teleportMap{-1};  // it teleports the player to this map
    bool leaves{false};     // it puts the player on a flight or on several maps, which no quest step should do to a bot

    // Notes the credit, the foe or the journey of one action.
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
            case SMART_ACTION_SET_FACTION:
                if (e.GetTargetType() == SMART_TARGET_SELF && IsHostileFaction(e.action.faction.factionID))
                    foes.push_back({0, delay});
                break;
            case SMART_ACTION_SUMMON_CREATURE:
                foes.push_back({e.action.summonCreature.creature, delay});
                break;
            case SMART_ACTION_TELEPORT:
                AddTeleport(e.action.teleport.mapID);
                break;
            case SMART_ACTION_ACTIVATE_TAXI:
                leaves = true;
                break;
            case SMART_ACTION_CAST:
            case SMART_ACTION_SELF_CAST:
            case SMART_ACTION_INVOKER_CAST:
                AddSpell(e, delay);
                break;
            default:
                break;
        }
    }

    // Some options have a spell give the credit. The spell has to reach the player: the player casts it, or the
    // creature casts it on the player.
    void AddSpell(SmartScriptHolder const& e, uint32 delay)
    {
        bool const onPlayer = e.GetTargetType() == SMART_TARGET_ACTION_INVOKER;
        bool const playerCasts = e.GetActionType() == SMART_ACTION_INVOKER_CAST ||
                                 (e.GetActionType() == SMART_ACTION_SELF_CAST && onPlayer);
        if (SpellInfo const* info = sSpellMgr->GetSpellInfo(e.action.cast.spell))
            AddSpell(info, onPlayer, playerCasts, delay);
    }

    void AddSpell(SpellInfo const* info, bool onPlayer, bool playerCasts, uint32 delay)
    {
        // A pet or a guardian would fight for the player.
        for (SpellEffectInfo const& effect : info->Effects)
        {
            SummonPropertiesEntry const* summon = effect.Effect == SPELL_EFFECT_SUMMON && effect.MiscValue > 0
                                                      ? sSummonPropertiesStore.LookupEntry(effect.MiscValueB)
                                                      : nullptr;
            if (summon && summon->Category == SUMMON_CATEGORY_WILD)
                foes.push_back({static_cast<uint32>(effect.MiscValue), delay});
        }

        if (!onPlayer && !playerCasts)
            return;

        for (SpellEffectInfo const& effect : info->Effects)
        {
            bool const hitsCaster = effect.TargetA.GetTarget() == TARGET_UNIT_CASTER;
            if (effect.MiscValue <= 0 || !(hitsCaster ? playerCasts : onPlayer))
                continue;

            if (effect.Effect == SPELL_EFFECT_KILL_CREDIT || effect.Effect == SPELL_EFFECT_KILL_CREDIT2)
                credits.push_back({false, static_cast<uint32>(effect.MiscValue), delay});
            else if (effect.Effect == SPELL_EFFECT_QUEST_COMPLETE)
                credits.push_back({true, static_cast<uint32>(effect.MiscValue), delay});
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

// True when a bot can beat the creature alone once it is an enemy. `turned`: the script makes it one.
bool IsBeatableFoe(CreatureTemplate const& proto, bool turned)
{
    if (proto.rank != CREATURE_ELITE_NORMAL && proto.rank != CREATURE_ELITE_RARE)
        return false;

    return turned || (IsHostileFaction(proto.faction) &&
                      !(proto.unit_flags & (UNIT_FLAG_NON_ATTACKABLE | UNIT_FLAG_IMMUNE_TO_PC |
                                            UNIT_FLAG_NOT_SELECTABLE)));
}

// True when bots attack the creature by themselves. GrindTargetValue leaves out what is not hostile when it is
// friendly, has a gossip or another service, or drops nothing.
bool IsAttackedAnyway(CreatureTemplate const& proto)
{
    if (proto.unit_flags & (UNIT_FLAG_NON_ATTACKABLE | UNIT_FLAG_IMMUNE_TO_PC | UNIT_FLAG_NOT_SELECTABLE))
        return false;

    FactionTemplateEntry const* faction = sFactionTemplateStore.LookupEntry(proto.faction);
    return faction && (faction->IsHostileToPlayers() || (!proto.npcflag && proto.lootid &&
                                                         !(faction->friendlyMask & FACTION_MASK_PLAYER)));
}

// The kill credits a player gets for beating the creature: from its death, or from its script when it dies or gives up.
std::unordered_set<uint32> GetFightCredits(CreatureTemplate const& proto)
{
    std::unordered_set<uint32> credits{proto.Entry};
    for (uint32 credit : proto.KillCredit)
        if (credit)
            credits.insert(credit);

    if (proto.AIName != "SmartAI")
        return credits;

    SmartAIEventList const events =
        sSmartScriptMgr->GetScript(static_cast<int32>(proto.Entry), SMART_SCRIPT_TYPE_CREATURE);
    for (SmartScriptHolder const& e : events)
        if (e.GetEventType() == SMART_EVENT_DEATH || e.GetEventType() == SMART_EVENT_HEALTH_PCT)
            for (Credit const& credit : FollowEvent(events, e).credits)
                if (!credit.isQuest)
                    credits.insert(credit.id);

    return credits;
}

using SpellsByCredit = std::unordered_map<uint32, std::unordered_set<uint32>>;

// The on-use spells of the items the quest gives or asks for, each with its item.
std::unordered_map<uint32, uint32> QuestItemSpells(Quest const* quest)
{
    std::unordered_map<uint32, uint32> spells;
    auto const add = [&spells](uint32 itemId)
    {
        ItemTemplate const* proto = itemId ? sObjectMgr->GetItemTemplate(itemId) : nullptr;
        if (!proto)
            return;

        for (_Spell const& spell : proto->Spells)
            if (spell.SpellId > 0 && spell.SpellTrigger == ITEM_SPELLTRIGGER_ON_USE)
                spells.emplace(static_cast<uint32>(spell.SpellId), itemId);
    };

    add(quest->GetSrcItemId());
    for (uint32 itemId : quest->RequiredItemId)
        add(itemId);
    for (uint32 itemId : quest->ItemDrop)
        add(itemId);

    return spells;
}

void InsertSpells(std::unordered_set<uint32>& to, std::unordered_map<uint32, uint32> const& spells)
{
    for (auto const& [spellId, itemId] : spells)
        to.insert(spellId);
}

// True when the script sets a floor for the creature's own health, never takes it away and has no end for the fight.
bool KeepsItselfAlive(SmartAIEventList const& events)
{
    bool floor = false;
    for (SmartScriptHolder const& e : events)
    {
        switch (e.GetActionType())
        {
            case SMART_ACTION_SET_INVINCIBILITY_HP_LEVEL:
                if (!e.action.invincHP.minHP && !e.action.invincHP.percent)
                    return false;
                floor = floor || e.GetTargetType() == SMART_TARGET_SELF;
                break;
            case SMART_ACTION_SET_FACTION:
            case SMART_ACTION_EVADE:
            case SMART_ACTION_DIE:
            case SMART_ACTION_FORCE_DESPAWN:
            case SMART_ACTION_KILL_UNIT:
                return false;
            default:
                break;
        }
    }

    return floor;
}

void LoadUnbeatable()
{
    QueryResult result = WorldDatabase.Query("SELECT DISTINCT entryorguid FROM smart_scripts "
                                             "WHERE source_type = 0 AND entryorguid > 0 AND action_type = 42");
    if (!result)
        return;

    do
    {
        int32 const entry = (*result)[0].Get<int32>();
        CreatureTemplate const* proto = sObjectMgr->GetCreatureTemplate(static_cast<uint32>(entry));
        if (proto && proto->AIName == "SmartAI" &&
            KeepsItselfAlive(sSmartScriptMgr->GetScript(entry, SMART_SCRIPT_TYPE_CREATURE)))
            Unbeatable.insert(proto->Entry);
    } while (result->NextRow());
}

// Fills ItemUses from the talks of every quest's objectives and event.
void LoadItemUses()
{
    for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
    {
        std::unordered_map<uint32, uint32> const spells = QuestItemSpells(quest);
        if (spells.empty())
            continue;

        auto const add = [&](std::vector<Talk> const& talks, int32 objectiveIdx)
        {
            for (Talk const& talk : talks)
            {
                auto const spell = talk.way == Way::Item ? spells.find(talk.spellId) : spells.end();
                if (spell != spells.end())
                    ItemUses[talk.creature].push_back({questId, objectiveIdx, spell->second, talk.onDead, talk.range});
            }
        };

        for (int32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
            if (quest->RequiredNpcOrGo[i] > 0)
                add(DCQuestTalk::GetTalks(static_cast<uint32>(quest->RequiredNpcOrGo[i])), i);
        add(DCQuestTalk::GetQuestTalks(questId), DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX);
    }
}

// True when a condition asks for a dead creature. The creature is the condition's target `creatureTarget`.
template <typename Conditions>
bool AsksForDead(Conditions const& conditions, uint8 creatureTarget)
{
    return std::any_of(conditions.begin(), conditions.end(),
                       [creatureTarget](Condition const* condition)
                       {
                           return condition->ConditionType == CONDITION_ALIVE && condition->NegativeCondition &&
                                  condition->ConditionTarget == creatureTarget;
                       });
}

// True when the item's spell, or the creature's script for it, works on the dead creature only.
bool WorksOnDeadOnly(uint32 entry, uint32 eventId, SpellInfo const* info)
{
    // The creature is target 1 of the script event and of the spell, and target 0 of a spell effect.
    if (AsksForDead(sConditionMgr->GetConditionsForSmartEvent(static_cast<int32>(entry), eventId,
                                                              SMART_SCRIPT_TYPE_CREATURE), 1) ||
        AsksForDead(sConditionMgr->GetConditionsForNotGroupedEntry(CONDITION_SOURCE_TYPE_SPELL, info->Id), 1))
        return true;

    return std::any_of(info->Effects.begin(), info->Effects.end(),
                       [](SpellEffectInfo const& effect)
                       {
                           return effect.ImplicitTargetConditions &&
                                  AsksForDead(*effect.ImplicitTargetConditions, 0);
                       });
}

// How far from the creature the item's spell works. 0 when that is not known: a spell around the player.
float ItemRange(SpellInfo const* info)
{
    bool const aimed = (info->GetExplicitTargetMask() & (TARGET_FLAG_UNIT_MASK | TARGET_FLAG_DEST_LOCATION)) ||
                       std::any_of(info->Effects.begin(), info->Effects.end(),
                                   [](SpellEffectInfo const& effect)
                                   {
                                       return effect.TargetA.GetSelectionCategory() == TARGET_SELECT_CATEGORY_NEARBY;
                                   });
    return aimed ? info->GetMaxRange(info->IsPositive()) : 0.0f;
}

// How far from the creature a player may stand when they cast the spell of a click, from body to body as
// WorldObject::IsWithinDistInMap measures it. 0 when the distance does not matter.
float ClickRange(SpellInfo const* info)
{
    // Unit::IsWithinMeleeRange as Spell::CheckRange asks at the end of the cast.
    constexpr float meleeRange = 3.0f;
    float range = ItemRange(info);
    if (range > 0.0f && info->RangeEntry && (info->RangeEntry->Flags & SPELL_RANGE_MELEE))
        range = std::min(range, meleeRange);

    // An area is measured from the middle of the player.
    for (SpellEffectInfo const& effect : info->Effects)
    {
        if (!effect.IsEffect() || !effect.IsTargetingArea() || !effect.HasRadius())
            continue;

        float const reach = std::max(effect.CalcRadius() - DEFAULT_COMBAT_REACH, 1.0f);
        range = range > 0.0f ? std::min(range, reach) : reach;
    }

    return range;
}

// Notes the item without which a gossip option is not shown. Left open when the conditions offer a choice.
void SetNeededItem(Talk& talk)
{
    GossipMenuItemsMapBounds const bounds = sObjectMgr->GetGossipMenuItemsMapBounds(talk.menuId);
    for (auto itr = bounds.first; itr != bounds.second; ++itr)
    {
        if (itr->second.OptionID != talk.optionId)
            continue;

        ConditionList const& conditions = itr->second.Conditions;
        for (Condition const* condition : conditions)
        {
            if (condition->ElseGroup != conditions.front()->ElseGroup)
            {
                talk.needsItem = 0;
                return;
            }

            if (condition->ConditionType != CONDITION_ITEM || condition->NegativeCondition || talk.needsItem)
                continue;

            talk.needsItem = condition->ConditionValue1;
            talk.needsCount = std::max<uint32>(condition->ConditionValue2, 1);
        }
    }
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

// Adds the talks that start the fight for a credit. They are the last choice: only for a credit no talk gives and no
// spawned creature gives that bots attack anyway.
size_t AddFights(std::vector<std::pair<uint32, Talk>> const& fights)
{
    std::unordered_set<uint32> open;
    for (auto const& [credit, talk] : fights)
        if (!Talks.count(credit))
            open.insert(credit);

    std::unordered_set<uint32> seen;
    if (!open.empty())
        for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
            for (uint32 entry : DCCreatureSpawnEntries(data))
            {
                CreatureTemplate const* proto =
                    seen.insert(entry).second ? sObjectMgr->GetCreatureTemplate(entry) : nullptr;
                if (!proto || !IsAttackedAnyway(*proto))
                    continue;

                open.erase(entry);
                for (uint32 credit : proto->KillCredit)
                    open.erase(credit);
            }

    for (auto const& [credit, talk] : fights)
        if (open.count(credit))
            AddTalk(Talks[credit], talk);

    return open.size();
}

// True for an object a player uses with a plain click or its lock's opening spell. Chests are left to the loot
// strategy, the other kinds do nothing when clicked or keep the player (chairs, transports, mailboxes).
bool IsUsable(GameObjectTemplate const& proto)
{
    return proto.type == GAMEOBJECT_TYPE_DOOR || proto.type == GAMEOBJECT_TYPE_BUTTON ||
           proto.type == GAMEOBJECT_TYPE_QUESTGIVER || proto.type == GAMEOBJECT_TYPE_GOOBER ||
           proto.type == GAMEOBJECT_TYPE_SPELLCASTER;
}

// True for a SmartAI event of an object that runs when a player uses it.
bool IsUseEvent(SmartScriptHolder const& e)
{
    // Filter 2 waits for the client's own report of the use, which a bot does not send.
    if (e.GetEventType() == SMART_EVENT_GOSSIP_HELLO)
        return e.event.gossipHello.filter != 2;

    return e.GetEventType() == SMART_EVENT_GO_STATE_CHANGED && e.event.goStateChanged.state == GO_ACTIVATED;
}

// Adds the kill credits a creature gives to the players near it when an object sends it this data ("open the cage").
void AddDataCredits(SmartScriptHolder const& sent, std::unordered_set<uint32>& credits)
{
    if (sent.GetActionType() != SMART_ACTION_SET_DATA)
        return;

    uint32 entry = 0;
    if (sent.GetTargetType() == SMART_TARGET_CREATURE_DISTANCE)
        entry = sent.target.unitDistance.creature;
    else if (sent.GetTargetType() == SMART_TARGET_CLOSEST_CREATURE)
        entry = sent.target.unitClosest.entry;

    CreatureTemplate const* proto = entry ? sObjectMgr->GetCreatureTemplate(entry) : nullptr;
    if (!proto || proto->AIName != "SmartAI")
        return;

    // The one who sets the data is the object, so the credit has to look for the player.
    for (SmartScriptHolder const& e : sSmartScriptMgr->GetScript(static_cast<int32>(entry), SMART_SCRIPT_TYPE_CREATURE))
        if (e.GetEventType() == SMART_EVENT_DATA_SET && e.event.dataSet.id == sent.action.setData.field &&
            e.event.dataSet.value == sent.action.setData.data &&
            e.GetActionType() == SMART_ACTION_CALL_KILLEDMONSTER && e.action.killedMonster.creature &&
            (e.GetTargetType() == SMART_TARGET_CLOSEST_PLAYER || e.GetTargetType() == SMART_TARGET_PLAYER_RANGE ||
             e.GetTargetType() == SMART_TARGET_PLAYER_DISTANCE))
            credits.insert(e.action.killedMonster.creature);
}

// The kill credits a player gets from using the object.
std::unordered_set<uint32> GetObjectCredits(uint32 entry, GameObjectTemplate const& proto)
{
    std::unordered_set<uint32> credits;

    // The spell a goober or a spell caster has the player cast on themselves.
    uint32 const spellId = proto.type == GAMEOBJECT_TYPE_GOOBER        ? proto.goober.spellId
                           : proto.type == GAMEOBJECT_TYPE_SPELLCASTER ? proto.spellcaster.spellId
                                                                       : 0;
    SpellInfo const* info = spellId ? sSpellMgr->GetSpellInfo(spellId) : nullptr;
    if (info && !info->HasEffect(SPELL_EFFECT_TELEPORT_UNITS))
        for (SpellEffectInfo const& effect : info->Effects)
            if (effect.MiscValue > 0 &&
                (effect.Effect == SPELL_EFFECT_KILL_CREDIT || effect.Effect == SPELL_EFFECT_KILL_CREDIT2))
                credits.insert(static_cast<uint32>(effect.MiscValue));

    if (proto.AIName != "SmartGameObjectAI")
        return credits;

    SmartAIEventList const events =
        sSmartScriptMgr->GetScript(static_cast<int32>(entry), SMART_SCRIPT_TYPE_GAMEOBJECT);
    for (SmartScriptHolder const& e : events)
    {
        if (!IsUseEvent(e))
            continue;

        Outcome const outcome = FollowEvent(events, e);
        if (outcome.leaves || outcome.teleportMap >= 0)
            continue;

        AddDataCredits(e, credits);
        for (Credit const& credit : outcome.credits)
            if (!credit.isQuest && credit.delay <= OBJECT_CREDIT_MAX_DELAY)
                credits.insert(credit.id);
    }

    return credits;
}

// Fills CreditObjects for the kill credits some quest asks for.
void LoadCreditObjects(std::unordered_set<uint32> const& wanted)
{
    for (auto const& [entry, proto] : *sObjectMgr->GetGameObjectTemplates())
    {
        if (!IsUsable(proto))
            continue;

        for (uint32 credit : GetObjectCredits(entry, proto))
        {
            if (!wanted.count(credit))
                continue;

            CreditObjects[credit].push_back(entry);
            CreditObjectEntries.insert(entry);
        }
    }
}

// Fills ScriptedSources and WalkUpReach for the kill credits some quest asks for: what a creature's SmartAI gives
// when it dies or gives up, and what it gives to a player who comes near. Fills QuestWalkUps with the latter's quest
// events.
void LoadScriptedSources(std::unordered_set<uint32> const& wanted, std::unordered_set<uint32> const& eventQuests)
{
    // 2 health percent, 6 death, 10 a unit in sight out of combat
    QueryResult result = WorldDatabase.Query("SELECT DISTINCT entryorguid FROM smart_scripts WHERE source_type = 0 "
                                             "AND entryorguid > 0 AND event_type IN (2, 6, 10)");
    if (!result)
        return;

    auto const addTo = [](std::vector<uint32>& sources, uint32 entry)
    {
        if (std::find(sources.begin(), sources.end(), entry) == sources.end())
            sources.push_back(entry);
    };
    auto const add = [&addTo](uint32 credit, uint32 entry) { addTo(ScriptedSources[credit], entry); };

    do
    {
        uint32 const entry = static_cast<uint32>((*result)[0].Get<int32>());
        CreatureTemplate const* proto = sObjectMgr->GetCreatureTemplate(entry);
        if (!proto || proto->AIName != "SmartAI")
            continue;

        // The credits of the template itself (its own entry, KillCredit) are known without the script.
        bool const isWeak = proto->rank == CREATURE_ELITE_NORMAL || proto->rank == CREATURE_ELITE_RARE;
        if (isWeak && IsAttackedAnyway(*proto))
            for (uint32 credit : GetFightCredits(*proto))
                if (wanted.count(credit) && credit != entry && credit != proto->KillCredit[0] &&
                    credit != proto->KillCredit[1])
                    add(credit, entry);

        // No bot walks up to an elite enemy.
        if (!isWeak && IsHostileFaction(proto->faction))
            continue;

        SmartAIEventList const events =
            sSmartScriptMgr->GetScript(static_cast<int32>(entry), SMART_SCRIPT_TYPE_CREATURE);
        for (SmartScriptHolder const& e : events)
        {
            if (e.GetEventType() != SMART_EVENT_OOC_LOS)
                continue;

            Outcome const outcome = FollowEvent(events, e);
            if (outcome.leaves || outcome.teleportMap >= 0)
                continue;

            for (Credit const& credit : outcome.credits)
            {
                if (credit.isQuest)
                {
                    // A delivery: the one who waits for it says so as the player comes near.
                    if (eventQuests.count(credit.id))
                    {
                        addTo(QuestWalkUps[credit.id], entry);
                        Spawns[entry];
                    }
                    continue;
                }

                if (!wanted.count(credit.id))
                    continue;

                add(credit.id, entry);
                // Half the way in: the script measures to the creature, the bot walks to where it was placed.
                float const reach = std::max(static_cast<float>(e.event.los.maxDist) / 2.0f, WALK_UP_MIN_REACH);
                float& known = WalkUpReach.try_emplace(credit.id, reach).first->second;
                known = std::min(known, reach);
            }
        }
    } while (result->NextRow());
}

// Adds what a spell click gives by its spell: the spell itself holds the credit, or the clicked creature's SmartAI
// answers to being hit by it. Returns the number of credits and events known only from this.
size_t LoadClicks(std::unordered_set<uint32> const& wanted, std::unordered_set<uint32> const& eventQuests)
{
    QueryResult result = WorldDatabase.Query("SELECT DISTINCT npc_entry FROM npc_spellclick_spells");
    if (!result)
        return 0;

    size_t const before = Talks.size() + QuestTalks.size();
    do
    {
        uint32 const entry = (*result)[0].Get<uint32>();
        CreatureTemplate const* proto = sObjectMgr->GetCreatureTemplate(entry);
        // A vehicle's click seats the bot, which would not get off again.
        if (!proto || proto->VehicleId)
            continue;

        SpellClickInfoMapBounds const clicks = sObjectMgr->GetSpellClickInfoMapBounds(entry);
        for (auto click = clicks.first; click != clicks.second; ++click)
        {
            SpellInfo const* info = sSpellMgr->GetSpellInfo(click->second.spellId);
            if (!info)
                continue;

            // As Unit::HandleSpellClick reads the flags. The script knows the player only when the player casts.
            bool const playerCasts = click->second.castFlags & NPC_CLICK_CAST_CASTER_CLICKER;
            bool const onPlayer = click->second.castFlags & NPC_CLICK_CAST_TARGET_CLICKER;
            std::vector<Outcome> outcomes(1);
            outcomes[0].AddSpell(info, onPlayer, playerCasts, 0);
            if (proto->AIName == "SmartAI" && playerCasts && !onPlayer)
            {
                SmartAIEventList const events =
                    sSmartScriptMgr->GetScript(static_cast<int32>(entry), SMART_SCRIPT_TYPE_CREATURE);
                for (SmartScriptHolder const& e : events)
                    if (e.GetEventType() == SMART_EVENT_SPELLHIT && e.event.spellHit.spell == info->Id)
                        outcomes.push_back(FollowEvent(events, e));
            }

            // The player's spell has its own range and may ask for an item: a bot that clicked from where it could
            // just talk was out of range at the end of the cast.
            float const range = playerCasts ? ClickRange(info) : 0.0f;
            uint32 const needsItem = playerCasts && info->Reagent[0] > 0 ? static_cast<uint32>(info->Reagent[0]) : 0;
            uint32 const needsCount = needsItem ? std::max<uint32>(info->ReagentCount[0], 1) : 0;

            for (Outcome const& outcome : outcomes)
            {
                if (outcome.leaves)
                    continue;

                for (Credit const& credit : outcome.credits)
                {
                    if (!(credit.isQuest ? eventQuests : wanted).count(credit.id))
                        continue;

                    AddTalk((credit.isQuest ? QuestTalks : Talks)[credit.id],
                            {entry, Way::Click, 0, 0, credit.delay, 0, outcome.teleportMap, false, range, needsItem,
                             needsCount});
                    if (credit.isQuest)
                        Spawns[entry];
                }
            }
        }
    } while (result->NextRow());

    return Talks.size() + QuestTalks.size() - before;
}
}  // namespace

void DCQuestTalk::Init()
{
    Talks.clear();
    QuestTalks.clear();
    QuestWalkUps.clear();
    Spawns.clear();
    ItemUses.clear();
    CreditObjects.clear();
    CreditObjectEntries.clear();
    ScriptedSources.clear();
    WalkUpReach.clear();

    // Only the credits and events some quest asks for are kept.
    std::unordered_set<uint32> wanted;
    std::unordered_set<uint32> eventQuests;
    SpellsByCredit creditSpells;  // the item spells of the quests that ask for the kill credit
    SpellsByCredit eventSpells;   // the item spells of the quest
    for (auto const& [questId, quest] : sObjectMgr->GetQuestTemplates())
    {
        std::unordered_map<uint32, uint32> const spells = QuestItemSpells(quest);
        if (quest->HasSpecialFlag(QUEST_SPECIAL_FLAGS_EXPLORATION_OR_EVENT))
        {
            eventQuests.insert(questId);
            InsertSpells(eventSpells[questId], spells);
        }

        for (uint32 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
        {
            if (quest->RequiredNpcOrGo[i] <= 0)
                continue;

            uint32 const credit = static_cast<uint32>(quest->RequiredNpcOrGo[i]);
            wanted.insert(credit);
            InsertSpells(creditSpells[credit], spells);
        }
    }

    uint32 leaving = 0;
    std::vector<std::pair<uint32, Talk>> fights;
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
                        SetNeededItem(talk);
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

                // Sets how the item of the credit's quest is used. False when the spell is none of its items'.
                auto const fitsItem = [&](bool isQuest, uint32 credit)
                {
                    if (talk.way != Way::Item)
                        return true;

                    // Any other spell is a player's own or another creature's.
                    SpellInfo const* info = sSpellMgr->GetSpellInfo(talk.spellId);
                    if (!info || !(isQuest ? eventSpells : creditSpells)[credit].count(talk.spellId))
                        return false;

                    talk.onDead = WorksOnDeadOnly(entry, e.event_id, info);
                    talk.range = ItemRange(info);
                    return true;
                };

                Outcome const outcome = FollowEvent(events, e);
                for (Credit const& credit : outcome.credits)
                {
                    if (!(credit.isQuest ? eventQuests : wanted).count(credit.id) ||
                        !fitsItem(credit.isQuest, credit.id))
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

                if (outcome.leaves)
                    continue;

                for (Foe const& foe : outcome.foes)
                {
                    CreatureTemplate const* foeProto = foe.entry ? sObjectMgr->GetCreatureTemplate(foe.entry) : proto;
                    if (!foeProto || !IsBeatableFoe(*foeProto, !foe.entry))
                        continue;

                    talk.creditDelay = foe.delay;
                    talk.onlyOnMap = outcome.teleportMap;
                    for (uint32 credit : GetFightCredits(*foeProto))
                        if (wanted.count(credit) && fitsItem(false, credit))
                            fights.emplace_back(credit, talk);
                }
            }
        } while (result->NextRow());
    }
    size_t const smart = Talks.size();
    size_t const clicked = LoadClicks(wanted, eventQuests);
    size_t const talked = Talks.size();
    size_t const fought = AddFights(fights);

    // A C++ script cannot be read; its creature is tried when it is the objective itself and has a gossip.
    for (uint32 credit : wanted)
    {
        CreatureTemplate const* proto = sObjectMgr->GetCreatureTemplate(credit);
        if (proto && proto->ScriptID && (proto->npcflag & UNIT_NPC_FLAG_GOSSIP) && !Talks.count(credit))
            AddTalk(Talks[credit], {credit, Way::Script, 0, 0, 0, 0, -1});
    }

    size_t const scripted = Talks.size() - talked - fought;
    LoadItemUses();
    LoadCreditObjects(wanted);
    LoadScriptedSources(wanted, eventQuests);
    LoadUnbeatable();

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
             "from SmartAI, {} from scripted gossip and {} from a fight this starts, and the events of {} quests; {} "
             "left out because they put the player on a flight. Quest items are used on {} creatures",
             Talks.size(), smart, scripted, fought, QuestTalks.size(), leaving, ItemUses.size());
    LOG_INFO("playerbots", "Quest objects: {} kill credits come from using one of {} objects", CreditObjects.size(),
             CreditObjectEntries.size());
    LOG_INFO("playerbots",
             "Quest scripts: {} kill credits come from a creature's script, {} of them from walking up to it, {} quest "
             "events from walking up to a creature, and {} credits and events from the spell of a click",
             ScriptedSources.size(), WalkUpReach.size(), QuestWalkUps.size(), clicked);
    LOG_INFO("playerbots", "Bots leave {} creatures alone that their script keeps alive", Unbeatable.size());
}

std::vector<DCQuestTalk::ItemUse> const& DCQuestTalk::GetItemUses(uint32 creature)
{
    static std::vector<ItemUse> const none;
    auto const uses = ItemUses.find(creature);
    return uses != ItemUses.end() ? uses->second : none;
}

bool DCQuestTalk::CannotBeBeaten(uint32 creature) { return Unbeatable.count(creature) != 0; }

bool DCQuestTalk::WaitsForItems(Player const* player, uint32 credit)
{
    std::vector<Talk> const& talks = GetTalks(credit);
    return !talks.empty() &&
           std::all_of(talks.begin(), talks.end(), [player](Talk const& talk)
                       { return talk.needsItem && player->GetItemCount(talk.needsItem) < talk.needsCount; });
}

std::vector<uint32> const& DCQuestTalk::GetCreditObjects(uint32 credit)
{
    static std::vector<uint32> const none;
    auto const objects = CreditObjects.find(credit);
    return objects != CreditObjects.end() ? objects->second : none;
}

bool DCQuestTalk::IsCreditObject(uint32 entry) { return CreditObjectEntries.count(entry) != 0; }

std::vector<uint32> const& DCQuestTalk::GetScriptedSources(uint32 credit)
{
    static std::vector<uint32> const none;
    auto const sources = ScriptedSources.find(credit);
    return sources != ScriptedSources.end() ? sources->second : none;
}

float DCQuestTalk::GetWalkUpReach(uint32 credit)
{
    auto const reach = WalkUpReach.find(credit);
    return reach != WalkUpReach.end() ? reach->second : 0.0f;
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
    auto const addSpawns = [&](uint32 creature)
    {
        auto const spawns = Spawns.find(creature);
        if (spawns == Spawns.end())
            return;

        // Phase 1 always counts, as in DCQuestSpawnIndex.
        for (Spawn const& spawn : spawns->second)
            if (spawn.pos.GetMapId() == mapId && (spawn.phaseMask & (phaseMask | PHASEMASK_NORMAL)))
                positions.push_back(spawn.pos);
    };

    for (Talk const& talk : GetQuestTalks(questId))
        addSpawns(talk.creature);

    if (auto const walkUps = QuestWalkUps.find(questId); walkUps != QuestWalkUps.end())
        for (uint32 creature : walkUps->second)
            addSpawns(creature);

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
