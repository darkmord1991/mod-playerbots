/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCHUNTERPETTRIGGERS_H
#define PLAYERBOTS_DCHUNTERPETTRIGGERS_H

#include "ObjectGuid.h"
#include "Trigger.h"

// In a fight: the pet lives but is not out. Call Pet is instant and free.
class DCHunterPetNotOutTrigger : public Trigger
{
public:
    DCHunterPetNotOutTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc pet not out", IN_MILLISECONDS) {}

    bool IsActive() override;
};

// In a fight: the pet is dead and nothing hits the bot, so it has the 10 seconds for Revive Pet.
class DCHunterPetDeadTrigger : public Trigger
{
public:
    DCHunterPetDeadTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc pet dead", 10 * IN_MILLISECONDS) {}

    bool IsActive() override;
};

// Now and then a random bot that has nothing to do takes another pet from its stable.
class DCHunterChangePetTrigger : public Trigger
{
public:
    DCHunterChangePetTrigger(PlayerbotAI* botAI);

    bool IsActive() override;

private:
    uint32 _waitMs;
    uint32 _startMs;
};

// The pet that is out has talent points left: it comes from the stable for the first time, or it has a new level.
class DCHunterPetTalentsTrigger : public Trigger
{
public:
    DCHunterPetTalentsTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc pet talents", 5 * IN_MILLISECONDS) {}

    bool IsActive() override;

private:
    ObjectGuid _lastPet;  // one try for each pet
    uint8 _lastLevel = 0;
};

#endif
