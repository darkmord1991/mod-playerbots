/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_DCHUNTERSTABLEACTIONS_H
#define PLAYERBOTS_DCHUNTERSTABLEACTIONS_H

#include "Action.h"

class DCHunterChangePetAction : public Action
{
public:
    DCHunterChangePetAction(PlayerbotAI* botAI) : Action(botAI, "dc change pet") {}

    bool Execute(Event event) override;
};

class DCHunterPetTalentsAction : public Action
{
public:
    DCHunterPetTalentsAction(PlayerbotAI* botAI) : Action(botAI, "dc pet talents") {}

    bool Execute(Event event) override;
};

#endif
