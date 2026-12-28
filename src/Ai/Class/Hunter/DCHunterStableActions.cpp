/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCHunterStableActions.h"
#include "DCBotStable.h"
#include "Event.h"
#include "Player.h"
#include "PlayerbotFactory.h"

bool DCHunterChangePetAction::Execute(Event /*event*/) { return DCBotStable::ChangePet(bot); }

bool DCHunterPetTalentsAction::Execute(Event /*event*/)
{
    PlayerbotFactory factory(bot, bot->GetLevel());
    factory.InitPetTalents();
    return true;
}
