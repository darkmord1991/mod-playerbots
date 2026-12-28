/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCBOTSTABLE_H
#define PLAYERBOTS_DCBOTSTABLE_H

#include <vector>
#include "Define.h"

class Player;
struct CreatureTemplate;

// The hunter pets of a bot: which animal it gets, and the ones that it keeps in the stable.
namespace DCBotStable
{
// An animal that this bot can tame. The family comes first and then one of its beasts, so a family with many beasts is
// not more frequent than the others. nullptr if there is none.
CreatureTemplate const* PickBeast(Player* bot);

// Makes room for a new pet. A random bot releases the pet that is out or dismissed. The bot of a player puts it into
// the stable, and keeps it if that is not possible.
void ClearPetSlot(Player* bot);

// Gives a random bot its stabled pets: all of different families, the first one with another talent tree than the
// active pet.
void Fill(Player* bot);

// Changes the active pet for a random one from the stable.
bool ChangePet(Player* bot);

// Playerbots.DCPets.ChangeHours in milliseconds, 0: never
uint32 GetChangeInterval();
}  // namespace DCBotStable

#endif
