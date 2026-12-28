/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCStandByForPetAction.h"
#include "CheckMountStateAction.h"
#include "DCPetWaitValue.h"
#include "Event.h"
#include "MotionMaster.h"
#include "Player.h"
#include "PlayerbotAI.h"

bool DCStandByForPetAction::Execute(Event /*event*/)
{
    if (bot->IsMounted())
    {
        CheckMountStateAction::Dismount(bot);
        return true;
    }

    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
        bot->GetMotionMaster()->Clear();

    if (bot->isMoving())
        bot->StopMoving();

    if (DCPetWait::NeedsDrink(bot))
        botAI->DoSpecificAction("drink", Event(), true);

    return true;
}
