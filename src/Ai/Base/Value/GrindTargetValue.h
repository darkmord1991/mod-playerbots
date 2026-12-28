/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_GRINDTARGETVALUE_H
#define PLAYERBOTS_GRINDTARGETVALUE_H

#include "PlayerbotAIConfig.h"
#include "TargetValue.h"

#include <algorithm>
#include <utility>
#include <vector>

class Creature;
class PlayerbotAI;
class Unit;

class GrindTargetValue : public TargetValue
{
public:
    // Several triggers and actions read the grind target in one tick: one search per reaction cycle. Adapted from
    // SquidBots (Zyth45/mod-playerbots 5af1ce9f, after bissakov 43d3482e).
    GrindTargetValue(PlayerbotAI* botAI, std::string const name = "grind target") : TargetValue(botAI, name)
    {
        checkInterval = std::max<uint32>(2, sPlayerbotAIConfig.ReactDelay);
    }

    Unit* Get() override;
    Unit* Calculate() override;

    // DarkChaos: a creature the bot could not get to (InvalidTargetValue) is no grind target for a while.
    void Refuse(ObjectGuid guid);

private:
    bool IsRefused(ObjectGuid guid) const;

    // DarkChaos: the bot is on its way to a quest, a camp, a grinding spot or a flight master.
    bool IsOnTheRoad() const;

    uint32 GetTargetingPlayerCount(Unit* unit);
    Unit* FindTargetForGrinding(uint32 assistCount);
    bool needForQuest(Unit* target);

    // DarkChaos: a neutral creature without loot that the quest the bot is out for wants destroyed: an egg, a crate, a
    // mushroom. Such a creature is no grind target otherwise.
    bool IsThingToDestroy(Creature* creature);

    // DarkChaos: what the items of the bot's open quests are used on (DCQuestTalk).
    enum class ItemTarget
    {
        None,
        Alive,  // the creature has to live: killing it takes the credit away
        Dead    // its body is needed
    };
    ItemTarget GetItemTarget(Creature* creature);

    std::vector<std::pair<ObjectGuid, uint32>> refused;  // the creature and when it was refused
};

#endif
