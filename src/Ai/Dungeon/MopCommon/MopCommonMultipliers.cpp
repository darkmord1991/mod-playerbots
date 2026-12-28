/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonMultipliers.h"

#include "AttackAction.h"
#include "ChooseTargetActions.h"
#include "Creature.h"
#include "GenericSpellActions.h"
#include "MopCommonActions.h"
#include "MopCommonShared.h"
#include "MovementActions.h"
#include "Playerbots.h"
#include "PriestActions.h"
#include "ReachTargetActions.h"

using namespace MopDungeonBots;

namespace
{
// Movement that is not one of the encounter moves.
bool IsOtherMovement(Action* action)
{
    if (dynamic_cast<MopMovementAction*>(action) || dynamic_cast<AttackAction*>(action))
        return false;

    return dynamic_cast<MovementAction*>(action) || dynamic_cast<CastReachTargetSpellAction*>(action);
}

// A shield works also where heals do nothing.
bool IsShield(Action* action)
{
    return dynamic_cast<CastPowerWordShieldOnPartyAction*>(action) ||
           dynamic_cast<CastPowerWordShieldOnNotFullAction*>(action);
}

// Would the action take back the boss that the other tank has to keep for now? Taunts at adds stay allowed.
bool IsUnwantedTaunt(Player* bot, Action* action)
{
    std::string const name = action->getName();
    bool const area = name == "righteous defense" || name == "challenging shout" || name == "challenging roar";
    if (!area && name != "taunt" && name != "hand of reckoning" && name != "growl" && name != "dark command" &&
        name != "death grip")
        return false;

    ObjectGuid const boss = FindTankSwapHeldBossGuid(bot);
    if (boss.IsEmpty())
        return false;

    Unit* target = area ? nullptr : action->GetTarget();
    return !target || target->GetGUID() == boss;
}
}  // namespace

float MopMovementMultiplier::GetValue(Action* action)
{
    // The spell that steers a creature of the encounter ends with the first step.
    if (IsSteering(bot))
        return dynamic_cast<MopSteerAction*>(action) ? 1.0f : 0.0f;

    // Keeping apart from the others is the least of the encounter moves.
    if (!IsOtherMovement(action) && !dynamic_cast<MopLooseGroupAction*>(action))
        return 1.0f;

    // Nothing takes the bot out of the safe spot.
    if (!AI_VALUE(ObjectGuid, "mop safe zone anchor").IsEmpty() || AI_VALUE(SpecialSpot, "mop special spot").active)
        return 0.0f;

    // Nor out of the spot where everybody has to stand.
    Creature* spotBoss = botAI->GetCreature(AI_VALUE(ObjectGuid, "mop tank spot boss"));
    TankSpotRule const* spotRule = spotBoss ? FindTankSpotRule(bot, spotBoss) : nullptr;
    if (spotRule && spotRule->roles)
        return 0.0f;

    // The generic AoE avoidance and the loose group still move in the other cases.
    if (dynamic_cast<AvoidAoeAction*>(action) || dynamic_cast<MopLooseGroupAction*>(action))
        return 1.0f;

    // Melee that chase the boss would walk back into the blast, into the cone or back to the group.
    if (!AI_VALUE(ObjectGuid, "mop run out caster").IsEmpty() || !AI_VALUE(ObjectGuid, "mop cone caster").IsEmpty() ||
        !AI_VALUE(ObjectGuid, "mop spread partner").IsEmpty() || !AI_VALUE(ObjectGuid, "mop use object").IsEmpty() ||
        !AI_VALUE(ObjectGuid, "mop tank spot boss").IsEmpty() || IsTargetHazard(bot))
        return 0.0f;

    return 1.0f;
}

float MopTargetMultiplier::GetValue(Action* action)
{
    if (IsHealingHeld(bot) && dynamic_cast<CastHealingSpellAction*>(action) && !IsShield(action))
        return 0.0f;

    if (dynamic_cast<CurePartyMemberAction*>(action) || dynamic_cast<CastCureSpellAction*>(action))
        return IsDispelForbidden(bot) ? 0.0f : 1.0f;

    if (dynamic_cast<DpsAssistAction*>(action) || dynamic_cast<TankAssistAction*>(action))
        return AI_VALUE(ObjectGuid, "mop priority add").IsEmpty() ? 1.0f : 0.0f;

    if (dynamic_cast<MopAttackPriorityAddAction*>(action))
        return 1.0f;

    if (IsUnwantedTaunt(bot, action))
        return 0.0f;

    Action::ActionThreatType const threat = action->getThreatType();
    if (threat == Action::ActionThreatType::None && !dynamic_cast<MeleeAction*>(action))
        return 1.0f;

    if (!AI_VALUE(ObjectGuid, "mop hold fire").IsEmpty())
        return 0.0f;

    return threat == Action::ActionThreatType::Aoe && IsHoldFireUnitNear(bot) ? 0.0f : 1.0f;
}
