/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "DCPetBeforePullMultiplier.h"
#include "Action.h"
#include "DCPetWaitValue.h"
#include "Playerbots.h"

float DCPetBeforePullMultiplier::GetValue(Action* action)
{
    if (!action)
        return 1.0f;

    bool const isGrind = action->getName() == "attack anything";
    if (!isGrind && action->getName() != "dc help nearby bot")
        return 1.0f;

    // A target that already fights is no pull. It can be the attacker of an escort.
    if (Unit* target = isGrind ? action->GetTarget() : nullptr; target && target->IsInCombat())
        return 1.0f;

    return AI_VALUE(DCPetWait&, "dc pet wait").HoldPull(bot) ? 0.0f : 1.0f;
}
