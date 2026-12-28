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

class Player;

// DarkChaos: the quest credits a player gets by talking to a creature, clicking it ("speak to", "wake", "free") or
// using an item of the quest on it, alive or dead ("heal", "burn"): a kill credit, or the event of a quest without a
// counted objective (its Explored flag).
//
// The core gives them from the creature's script, so a bot at the objective finds nothing to kill and waits until its
// time there is over. Read from the creature SmartAI (a gossip hello, a gossip option, a spell click or a spell hit
// whose actions give the credit, directly, through linked events or through a timed action list) and from the C++
// scripted gossip creatures that are a quest objective themselves. Where nothing gives a credit directly, the talks
// that start a fight for it count too: the creature turns hostile, or an enemy appears, and beating it gives the
// credit. The bot then only has to begin the fight. Built once by Init(), read-only afterwards.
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
    uint32 creditDelay;  // ms until a timed action list gives the credit or starts the fight, 0 when at once
    uint32 spellId;      // the item's spell of Way::Item
    int32 onlyOnMap;     // it also teleports the player to this map: only for a bot already there. -1: no teleport
    bool onDead{false};  // the item works on the dead creature only
    float range{0.0f};   // how far from the creature the item or the click's spell works, 0 when only beside it
    uint32 needsItem{0};   // the option is only there, the click's spell only works, for a player who carries
                           // `needsCount` of this item
    uint32 needsCount{0};
};

// An item that reaches at least this far is used on a creature that would fight back.
constexpr float ITEM_FAR_RANGE = 15.0f;

// A quest that asks for the use of its item on a creature.
struct ItemUse
{
    uint32 questId;
    int32 objectiveIdx;  // DCQuestSpawnIndex::EXPLORE_OBJECTIVE_IDX for the event of the quest
    uint32 itemId;
    bool onDead;
    float range;
};

// Call once at startup, after the SmartAI scripts, gossip menus and quests are loaded.
void Init();

// The ways to get the kill credit of creature `credit`, empty when talking gives none.
std::vector<Talk> const& GetTalks(uint32 credit);

// True when every way to get the kill credit by talking is closed to the player until they carry an item: the cores for
// the pool, the notes for the lecture.
bool WaitsForItems(Player const* player, uint32 credit);

// The ways to get the event of the quest, empty when talking does not give it.
std::vector<Talk> const& GetQuestTalks(uint32 questId);

// The quests whose item is used on this creature, alive or dead. Empty for most creatures.
std::vector<ItemUse> const& GetItemUses(uint32 creature);

// The objects whose use gives the kill credit of creature `credit`, by their SmartAI or by the spell they cast on the
// player ("open the cage", "sketch the statue"). Empty when none does.
std::vector<uint32> const& GetCreditObjects(uint32 credit);

// True for an object that GetCreditObjects gives for some credit.
bool IsCreditObject(uint32 entry);

// The creatures whose SmartAI gives the kill credit of creature `credit` when they die or give up (none a bot does not
// attack by itself, no elites), or when a player walks up to them. Empty when none does.
std::vector<uint32> const& GetScriptedSources(uint32 credit);

// How close to go for a kill credit a creature gives to whoever walks up to it, in yards. 0 when none does.
float GetWalkUpReach(uint32 credit);

// Where the creatures of GetQuestTalks stand on the map, and those that give the event of the quest to whoever walks
// up to them, for a bot with this phase mask.
std::vector<WorldPosition> GetQuestTalkPositions(uint32 questId, uint32 mapId, uint32 phaseMask);

// True for a creature whose script never lets its health fall below a floor and ends no fight by itself: nobody wins
// against it by fighting alone (the bound servants in the Blasted Lands).
bool CannotBeBeaten(uint32 creature);

// (credit, creature) of every talk whose creature is not the credit itself, for the spawn index.
std::vector<std::pair<uint32, uint32>> GetOtherTalkers();
}  // namespace DCQuestTalk

#endif
