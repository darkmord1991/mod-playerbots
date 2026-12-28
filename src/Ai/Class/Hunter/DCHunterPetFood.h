/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCHUNTERPETFOOD_H
#define PLAYERBOTS_DCHUNTERPETFOOD_H

#include "Action.h"
#include "Trigger.h"

// Out of combat: the pet of a random bot does not have the bonus of its food. The bot needs no food in its bags.
class DCHunterPetNotFedTrigger : public Trigger
{
public:
    DCHunterPetNotFedTrigger(PlayerbotAI* botAI) : Trigger(botAI, "dc pet not fed", 10 * IN_MILLISECONDS) {}

    bool IsActive() override;
};

class DCHunterFeedPetAction : public Action
{
public:
    DCHunterFeedPetAction(PlayerbotAI* botAI) : Action(botAI, "dc feed pet") {}

    bool Execute(Event event) override;
};

#endif
