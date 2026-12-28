/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCPETBEFOREPULLMULTIPLIER_H
#define PLAYERBOTS_DCPETBEFOREPULLMULTIPLIER_H

#include "Multiplier.h"

// Holds the pulls of a bot while its pet is dead or not out (DCPetWait).
class DCPetBeforePullMultiplier : public Multiplier
{
public:
    DCPetBeforePullMultiplier(PlayerbotAI* botAI) : Multiplier(botAI, "dc pet before pull") {}

    float GetValue(Action* action) override;
};

#endif
