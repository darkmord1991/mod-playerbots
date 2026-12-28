/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCSTANDBYFORPETACTION_H
#define PLAYERBOTS_DCSTANDBYFORPETACTION_H

#include "Action.h"

// Gets off the mount, stops, and keeps the tick, so that no quest or travel action walks the bot on before the cast
// that brings its pet back.
class DCStandByForPetAction : public Action
{
public:
    DCStandByForPetAction(PlayerbotAI* botAI) : Action(botAI, "dc stand by for pet") {}

    bool Execute(Event event) override;
};

#endif
