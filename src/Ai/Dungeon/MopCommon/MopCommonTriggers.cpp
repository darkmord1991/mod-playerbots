/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "MopCommonTriggers.h"

#include "Creature.h"
#include "MopCommonShared.h"
#include "Playerbots.h"

using namespace MopDungeonBots;

namespace
{
// The bot counts as on its special spot this near.
constexpr float SPECIAL_SPOT_ARRIVED = 0.8f;
}  // namespace

bool MopGuidTrigger::IsActive() { return !AI_VALUE(ObjectGuid, _value).IsEmpty(); }

bool MopRunOutTrigger::IsActive()
{
    ObjectGuid const guid = AI_VALUE(ObjectGuid, "mop run out caster");
    Creature* caster = guid.IsEmpty() ? nullptr : botAI->GetCreature(guid);
    RunOutRule const* rule = caster ? FindRunOutRule(bot, caster) : nullptr;
    return rule && bot->GetExactDist(caster) < rule->safeRadius;
}

bool MopSafeZoneTrigger::IsActive()
{
    ObjectGuid const guid = AI_VALUE(ObjectGuid, "mop safe zone anchor");
    Creature* anchor = guid.IsEmpty() ? nullptr : botAI->GetCreature(guid);
    SafeZoneRule const* rule = anchor ? FindSafeZoneRule(bot, anchor) : nullptr;
    return rule && bot->GetExactDist2d(anchor) > rule->leaveRadius;
}

bool MopTankSpotTrigger::IsActive()
{
    ObjectGuid const guid = AI_VALUE(ObjectGuid, "mop tank spot boss");
    Creature* boss = guid.IsEmpty() ? nullptr : botAI->GetCreature(guid);
    TankSpotRule const* rule = boss ? FindTankSpotRule(bot, boss) : nullptr;
    return rule && bot->GetExactDist2d(rule->x, rule->y) > rule->radius;
}

bool MopSpecialSpotTrigger::IsActive()
{
    SpecialSpot const special = AI_VALUE(SpecialSpot, "mop special spot");
    if (!special.active || special.hold)
        return false;

    return (special.straight ? bot->GetExactDist(&special.spot) : bot->GetExactDist2d(&special.spot)) >
           SPECIAL_SPOT_ARRIVED;
}

bool MopPriorityAddTrigger::IsActive()
{
    ObjectGuid const add = AI_VALUE(ObjectGuid, "mop priority add");
    if (add.IsEmpty())
        return false;

    Unit* target = AI_VALUE(Unit*, "current target");
    return !target || target->GetGUID() != add;
}
