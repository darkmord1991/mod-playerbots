/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "InvalidTargetValue.h"
#include "AttackersValue.h"
#include "GrindTargetValue.h"
#include "Playerbots.h"
#include "PvpValues.h"
#include "Unit.h"

#include <algorithm>

// DarkChaos: a bird in the air, a creature on a ledge: a bot that could not get to its target stood there for hours,
// because its combat engine knows no time limit. It gives such a creature up and looks for something else.
bool InvalidTargetValue::IsOutOfReach(Unit* target)
{
    // The time a bot needs to walk to a target in sight, twice over. A bot called seldom counts WAIT_STEP_MS a call.
    constexpr uint32 WAIT_LIMIT_MS = 45 * IN_MILLISECONDS;
    constexpr uint32 WAIT_STEP_MS = 5 * IN_MILLISECONDS;

    uint32 const now = getMSTime();
    if (!target->IsCreature() || bot->IsInCombat() || bot->GetGroup() || target->GetGUID() != waitedFor)
    {
        waitedFor = target->GetGUID();
        waitedMs = 0;
        waitedAt = now;
        return false;
    }

    waitedMs += std::min(getMSTimeDiff(waitedAt, now), WAIT_STEP_MS);
    waitedAt = now;
    if (waitedMs < WAIT_LIMIT_MS)
        return false;

    LOG_DEBUG("playerbots", "[New RPG] {} gives up target {} ({}) out of reach at {:.1f} yd, height {:.1f}",
              bot->GetName(), target->GetName(), target->GetEntry(), bot->GetExactDist2d(target),
              target->GetPositionZ() - bot->GetPositionZ());
    waitedFor.Clear();
    if (auto* grindTarget = dynamic_cast<GrindTargetValue*>(context->GetValue<Unit*>("grind target")))
        grindTarget->Refuse(target->GetGUID());

    return true;
}

bool InvalidTargetValue::Calculate()
{
    Unit* target = AI_VALUE(Unit*, qualifier);
    if (IsUnavailableCombatTarget(bot, target))
        return true;

    // Only a player can be the enemy player target: asking that value for anything else ran its search every tick.
    // Ported from SquidBots (Zyth45/mod-playerbots 9696dbe3).
    if (target->IsPlayer())
    {
        Unit* enemy = AI_VALUE(Unit*, "enemy player target");
        if (enemy && target == enemy)
            return false;
    }

    if (qualifier == "current target" && IsOutOfReach(target))
        return true;

    if (target && qualifier == "current target")
    {
        return target->GetMapId() != bot->GetMapId() || target->HasUnitFlag(UNIT_FLAG_NOT_SELECTABLE) ||
               target->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE) || target->HasUnitFlag(UNIT_FLAG_NON_ATTACKABLE_2) ||
               !target->IsVisible() || !target->IsAlive() || target->IsPolymorphed() ||
               (target->IsCharmed() && target->IsPlayer() &&  // only a mind-controlled teammate is off limits
                target->ToPlayer()->GetTeamId(true) == bot->GetTeamId(true)) ||
               target->HasFearAura() || target->HasUnitState(UNIT_STATE_ISOLATED) || target->IsFriendlyTo(bot) ||
               !AttackersValue::IsValidTarget(target, bot);
    }

    return !target;
}
