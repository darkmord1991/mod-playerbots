/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCPETTRIGGERS_H
#define PLAYERBOTS_DCPETTRIGGERS_H

#include "Trigger.h"

class DCStandByForPetTrigger : public Trigger
{
public:
    DCStandByForPetTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc stand by for pet") {}

    bool IsActive() override;
};

// A death knight or mage whose ghoul or elemental stays until it dies summons it before the next fight, not in it.
class DCPetBeforeFightTrigger : public Trigger
{
public:
    DCPetBeforeFightTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc pet before fight", 2 * IN_MILLISECONDS) {}

    bool IsActive() override;
};

// The two triggers that set up a pet, for the fight: a pet can also arrive or be called back during one.
class DCNewPetInFightTrigger : public Trigger
{
public:
    DCNewPetInFightTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc new pet in fight") {}

    bool IsActive() override;
};

class DCHasPetInFightTrigger : public Trigger
{
public:
    DCHasPetInFightTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc has pet in fight", 5 * IN_MILLISECONDS) {}

    bool IsActive() override;
};

#endif
