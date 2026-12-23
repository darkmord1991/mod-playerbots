/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VPTriggers.h"

#include "Creature.h"
#include "Playerbots.h"
#include "VPShared.h"

using namespace VortexPinnacleBots;

bool VPErtanTooFarTrigger::IsActive()
{
    Creature* ertan = GetEngagedBoss(bot, NPC_GRAND_VIZIER_ERTAN);
    return ertan && bot->GetExactDist2d(ertan) > ERTAN_MAX_DIST;
}

bool VPErtanContractionTrigger::IsActive()
{
    if (!AI_VALUE(bool, "vp ertan contracted"))
        return false;

    return bot->GetExactDist2d(ERTAN_RING_X, ERTAN_RING_Y) < ERTAN_INNER_DANGER;
}

bool VPAltairusRepositionTrigger::IsActive() { return AI_VALUE(bool, "vp altairus bad spot"); }

bool VPAsaadGroundingFieldTrigger::IsActive() { return AI_VALUE(bool, "vp asaad outside field"); }

bool VPSkyfallStarTrigger::IsActive()
{
    if (!PlayerbotAI::IsRangedDps(bot))
        return false;

    ObjectGuid const star = AI_VALUE(ObjectGuid, "vp skyfall star");
    if (star.IsEmpty())
        return false;

    Unit* target = AI_VALUE(Unit*, "current target");
    return !target || target->GetGUID() != star;
}
