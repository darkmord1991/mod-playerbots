/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCQUESTTALK_H
#define PLAYERBOTS_DCQUESTTALK_H

#include <utility>
#include <vector>

#include "Define.h"
#include "TravelMgr.h"

// DarkChaos: the quest credits a player gets by talking to a creature, clicking it ("speak to", "wake", "free") or
// using an item of the quest on it ("heal", "burn"): a kill credit, or the event of a quest without a counted
// objective (its Explored flag).
//
// The core gives them from the creature's script, so a bot at the objective finds nothing to kill and waits until its
// time there is over. Read from the creature SmartAI (a gossip hello, a gossip option, a spell click or a spell hit
// whose actions give the credit, directly, through linked events or through a timed action list) and from the C++
// scripted gossip creatures that are a quest objective themselves. Built once by Init(), read-only afterwards.
namespace DCQuestTalk
{
enum class Way : uint8
{
    Hello,   // opening the gossip gives the credit
    Option,  // choosing option `optionId` of menu `menuId` does
    Click,   // the spell click does
    Script,  // a C++ script: opening the gossip, or its only option
    Item     // using the quest's item with the spell `spellId` on it does
};

struct Talk
{
    uint32 creature;
    Way way;
    uint32 menuId;
    uint32 optionId;
    uint32 creditDelay;  // ms until a timed action list gives the credit, 0 when it comes at once
    uint32 spellId;      // the item's spell of Way::Item
    int32 onlyOnMap;     // it also teleports the player to this map: only for a bot already there. -1: no teleport
};

// Call once at startup, after the SmartAI scripts, gossip menus and quests are loaded.
void Init();

// The ways to get the kill credit of creature `credit`, empty when talking gives none.
std::vector<Talk> const& GetTalks(uint32 credit);

// The ways to get the event of the quest, empty when talking does not give it.
std::vector<Talk> const& GetQuestTalks(uint32 questId);

// Where the creatures of GetQuestTalks stand on the map, for a bot with this phase mask.
std::vector<WorldPosition> GetQuestTalkPositions(uint32 questId, uint32 mapId, uint32 phaseMask);

// (credit, creature) of every talk whose creature is not the credit itself, for the spawn index.
std::vector<std::pair<uint32, uint32>> GetOtherTalkers();
}  // namespace DCQuestTalk

#endif
