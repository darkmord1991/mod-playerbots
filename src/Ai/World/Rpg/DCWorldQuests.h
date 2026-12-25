/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCWORLDQUESTS_H
#define PLAYERBOTS_DCWORLDQUESTS_H

#include <vector>

#include "Define.h"

class Player;
class WorldLocation;

// DarkChaos: the world quests a bot can do, and the scouts who give them. Both are read from the table dc_world_quest
// and the quest givers of the world DB, so a new continent with world quests needs nothing here.
//
// Bots do the field quests and the WANTED ones: their enemies stand there as long as the quest is offered and a day
// longer. Left to players: DANGER quests (a group), those of an assault, and those of a profession, which ask for
// fishing, skinning or crafted goods. Built once by Init(), read-only afterwards.
namespace DCWorldQuests
{
// World thread, at startup, after the quests and spawns of the core are loaded.
void Init();

bool IsForBots(uint32 questId);

// True when the bot can get to the field of the world quest: it is near, or somewhere in the bot's zone. A quest it
// already has may also lie a bit beyond the border of the zone. The scouts of a capital offer the quests of every zone,
// 2,000 to 5,000 yards away; bots took them all, filled their logs with them and hardly finished any.
bool IsInReach(Player const* bot, uint32 questId);

// Spots in front of the scouts on the map who have a quest for this bot today; empty when there is none. The game
// events decide which quests that are, the bot's level and its dailies do the rest.
std::vector<WorldLocation> GetScouts(Player* bot, uint32 mapId);
}  // namespace DCWorldQuests

#endif
