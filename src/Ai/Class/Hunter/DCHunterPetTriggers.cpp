/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCHunterPetTriggers.h"
#include "DCBotStable.h"
#include "DCPetRules.h"
#include "Pet.h"
#include "PetState.h"
#include "Playerbots.h"
#include "RandomPlayerbotMgr.h"

namespace
{
bool IsPetLost(PlayerbotAI* botAI, Player* bot, DarkChaos::PetState state)
{
    return DarkChaos::GetPetState(bot) == state && !bot->IsMounted() && DCPetRules::IsRestoreOn(bot) &&
           botAI->HasStrategy("pet", BOT_STATE_NON_COMBAT);
}
}  // namespace

bool DCHunterPetNotOutTrigger::IsActive() { return IsPetLost(botAI, bot, DarkChaos::PetState::NotOut); }

bool DCHunterPetDeadTrigger::IsActive()
{
    return bot->getAttackers().empty() && IsPetLost(botAI, bot, DarkChaos::PetState::Dead);
}

// The first change comes at a random time, or all bots change their pets together after a restart.
DCHunterChangePetTrigger::DCHunterChangePetTrigger(PlayerbotAI* botAI)
    : Trigger(botAI, "dc change pet", 10 * IN_MILLISECONDS),
      _waitMs(urand(0, DCBotStable::GetChangeInterval())),
      _startMs(getMSTime())
{
}

bool DCHunterChangePetTrigger::IsActive()
{
    uint32 const interval = DCBotStable::GetChangeInterval();
    if (!interval || GetMSTimeDiffToNow(_startMs) < _waitMs)
        return false;

    Pet const* pet = bot->GetPet();
    if (!pet || !pet->IsAlive() || pet->IsInCombat() || bot->IsMounted() || bot->isMoving() || bot->GetGroup() ||
        bot->GetMap()->Instanceable() || !sRandomPlayerbotMgr.IsRandomBot(bot))
        return false;

    _startMs = getMSTime();
    _waitMs = urand(interval / 2, interval + interval / 2);
    return true;
}

bool DCHunterPetTalentsTrigger::IsActive()
{
    Pet* pet = bot->GetPet();
    if (!pet || pet->isBeingLoaded() || !pet->GetFreeTalentPoints() ||
        (pet->GetGUID() == _lastPet && pet->GetLevel() == _lastLevel) || !sRandomPlayerbotMgr.IsRandomBot(bot))
        return false;

    _lastPet = pet->GetGUID();
    _lastLevel = pet->GetLevel();
    return true;
}
