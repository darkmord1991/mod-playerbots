/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCPETRULES_H
#define PLAYERBOTS_DCPETRULES_H

class Player;

namespace DCPetRules
{
// Every rule that brings a pet back sooner asks this. False only in the half/half test (DC.Perf.HalfTest, bit 256),
// for the half without the rules. It can change at each full hour.
bool IsRestoreOn(Player const* bot);

// Whether the pet may use its taunts. In a group with a tank they pull the enemies off that tank.
bool WantsTaunts(Player* bot);
}  // namespace DCPetRules

#endif
