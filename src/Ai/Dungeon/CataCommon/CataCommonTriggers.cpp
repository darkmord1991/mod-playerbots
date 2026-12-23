/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CataCommonTriggers.h"

#include "CataCommonShared.h"
#include "Creature.h"
#include "Playerbots.h"

using namespace CataDungeonBots;

bool CataHazardNearTrigger::IsActive() { return !AI_VALUE(ObjectGuid, "cata hazard").IsEmpty(); }

bool CataRunOutTrigger::IsActive()
{
    ObjectGuid const bossGuid = AI_VALUE(ObjectGuid, "cata run out boss");
    if (bossGuid.IsEmpty())
        return false;

    Creature* boss = botAI->GetCreature(bossGuid);
    if (!boss)
        return false;

    RunOutRule const* rule = FindRunOutRule(bot->GetMapId(), boss->GetEntry());
    return rule && bot->GetExactDist(boss) < rule->safeRadius;
}

bool CataSafeZoneTrigger::IsActive()
{
    ObjectGuid const anchorGuid = AI_VALUE(ObjectGuid, "cata safe zone anchor");
    if (anchorGuid.IsEmpty())
        return false;

    Creature* anchor = botAI->GetCreature(anchorGuid);
    if (!anchor)
        return false;

    SafeZoneRule const* rule = FindSafeZoneRule(bot->GetMapId(), anchor->GetEntry());
    return rule && bot->GetExactDist2d(anchor) > rule->leaveRadius;
}

bool CataPriorityAddTrigger::IsActive()
{
    ObjectGuid const add = AI_VALUE(ObjectGuid, "cata priority add");
    if (add.IsEmpty())
        return false;

    Unit* target = AI_VALUE(Unit*, "current target");
    return !target || target->GetGUID() != add;
}

bool CataBossDragTrigger::IsActive()
{
    ObjectGuid const bossGuid = AI_VALUE(ObjectGuid, "cata drag boss");
    if (bossGuid.IsEmpty())
        return false;

    Creature* boss = botAI->GetCreature(bossGuid);
    if (!boss)
        return false;

    BossDragRule const* rule = FindBossDragRule(bot->GetMapId(), boss->GetEntry());
    if (!rule)
        return false;

    Position const spot = GetDragSpot(boss, *rule);
    return bot->GetExactDist2d(&spot) > BOSS_DRAG_ARRIVE;
}
