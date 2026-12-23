/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VPMultipliers.h"

#include "ChooseTargetActions.h"
#include "MovementActions.h"
#include "Playerbots.h"
#include "ReachTargetActions.h"
#include "VPActions.h"

namespace
{
// Movement that is not one of the encounter moves. An AttackAction is a MovementAction that only picks the target: the
// bot still needs one, for its spells and for the time after the move.
bool IsOtherMovement(Action* action)
{
    if (dynamic_cast<VPMovementAction*>(action) || dynamic_cast<AttackAction*>(action))
        return false;

    return dynamic_cast<MovementAction*>(action) || dynamic_cast<CastReachTargetSpellAction*>(action);
}
}  // namespace

// Melee that runs back to Ertan during the contraction stands in the vortex ring.
float VPErtanContractionMultiplier::GetValue(Action* action)
{
    if (!IsOtherMovement(action))
        return 1.0f;

    return AI_VALUE(bool, "vp ertan contracted") ? 0.0f : 1.0f;
}

// Asaad goes up over the field; a bot that chases him leaves the triangle.
float VPAsaadGroundingMultiplier::GetValue(Action* action)
{
    if (!IsOtherMovement(action))
        return 1.0f;

    return AI_VALUE(bool, "vp asaad grounding") ? 0.0f : 1.0f;
}

float VPSkyfallStarMultiplier::GetValue(Action* action)
{
    if (!dynamic_cast<DpsAssistAction*>(action) || !PlayerbotAI::IsRangedDps(bot))
        return 1.0f;

    return AI_VALUE(ObjectGuid, "vp skyfall star").IsEmpty() ? 1.0f : 0.0f;
}
