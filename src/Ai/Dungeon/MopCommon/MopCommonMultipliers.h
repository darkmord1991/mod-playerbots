/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPCOMMONMULTIPLIERS_H
#define PLAYERBOTS_MOPCOMMONMULTIPLIERS_H

#include "Multiplier.h"

// Keeps other movement from undoing the encounter moves.
class MopMovementMultiplier : public Multiplier
{
public:
    MopMovementMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "mop movement") {}
    float GetValue(Action* action) override;
};

// Keeps the generic target choice from taking the bot off the add of a rule, and stops the attack on a unit that
// nobody may hit.
class MopTargetMultiplier : public Multiplier
{
public:
    MopTargetMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "mop target") {}
    float GetValue(Action* action) override;
};

#endif
