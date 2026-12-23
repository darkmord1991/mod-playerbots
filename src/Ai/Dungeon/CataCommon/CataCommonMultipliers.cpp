/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CataCommonMultipliers.h"

#include "CataCommonActions.h"
#include "ChooseTargetActions.h"
#include "MovementActions.h"
#include "Playerbots.h"
#include "ReachTargetActions.h"

namespace
{
// Movement that is not one of the encounter moves. An AttackAction is a MovementAction that only picks the target: the
// bot still needs one, for its spells and for the time after the move.
bool IsOtherMovement(Action* action)
{
    if (dynamic_cast<CataMovementAction*>(action) || dynamic_cast<AttackAction*>(action))
        return false;

    return dynamic_cast<MovementAction*>(action) || dynamic_cast<CastReachTargetSpellAction*>(action);
}
}  // namespace

// Melee that chase the boss walk back into Shatter. The generic AoE avoidance still moves.
float CataRunOutMultiplier::GetValue(Action* action)
{
    if (!IsOtherMovement(action) || dynamic_cast<AvoidAoeAction*>(action))
        return 1.0f;

    return AI_VALUE(ObjectGuid, "cata run out boss").IsEmpty() ? 1.0f : 0.0f;
}

// Shadow Gale hits everyone out of the safe spot; no other move takes the bot out of it.
float CataSafeZoneMultiplier::GetValue(Action* action)
{
    if (!IsOtherMovement(action))
        return 1.0f;

    return AI_VALUE(ObjectGuid, "cata safe zone anchor").IsEmpty() ? 1.0f : 0.0f;
}

float CataPriorityAddMultiplier::GetValue(Action* action)
{
    if (!dynamic_cast<DpsAssistAction*>(action))
        return 1.0f;

    return AI_VALUE(ObjectGuid, "cata priority add").IsEmpty() ? 1.0f : 0.0f;
}

// The dragging tank goes where the drag says; tank repositioning would walk the boss back out of the fountain.
// The generic AoE avoidance still moves.
float CataBossDragMultiplier::GetValue(Action* action)
{
    if (!IsOtherMovement(action) || dynamic_cast<AvoidAoeAction*>(action))
        return 1.0f;

    return AI_VALUE(ObjectGuid, "cata drag boss").IsEmpty() ? 1.0f : 0.0f;
}
