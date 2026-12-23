/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "CataCommonActions.h"

#include <algorithm>
#include <cmath>

#include "CataCommonShared.h"
#include "Creature.h"
#include "Map.h"
#include "Playerbots.h"

using namespace CataDungeonBots;

namespace
{
constexpr float ESCAPE_MARGIN = 1.5f;
constexpr float ESCAPE_ANGLES[] = {0.0f,
                                   float(M_PI) / 4.0f,
                                   -float(M_PI) / 4.0f,
                                   float(M_PI) / 2.0f,
                                   -float(M_PI) / 2.0f,
                                   3.0f * float(M_PI) / 4.0f,
                                   -3.0f * float(M_PI) / 4.0f,
                                   float(M_PI)};
// Bots stand round the anchor at this distance, not all on one point.
constexpr float SAFE_ZONE_SPOT = 1.5f;
}  // namespace

bool CataMovementAction::EscapeFrom(Position const& centre, float radius, std::vector<Position> const& otherAreas)
{
    // MoveTo refuses every spot while the last escape runs; skip the collision checks then.
    if (!IsMovingAllowed() || IsWaitingForLastMove(MovementPriority::MOVEMENT_FORCED))
        return false;

    float const exitDistance = radius + ESCAPE_MARGIN;
    float const base = centre.GetExactDist2d(bot) < 0.5f ? bot->GetOrientation() + float(M_PI)
                                                         : centre.GetAngle(bot->GetPositionX(), bot->GetPositionY());

    for (float offset : ESCAPE_ANGLES)
    {
        float x = centre.GetPositionX() + std::cos(base + offset) * exitDistance;
        float y = centre.GetPositionY() + std::sin(base + offset) * exitDistance;
        float z = bot->GetPositionZ();
        if (!bot->GetMap()->CheckCollisionAndGetValidCoords(bot, bot->GetPositionX(), bot->GetPositionY(),
                                                            bot->GetPositionZ(), x, y, z))
            continue;

        // The path mesh can run down past a ledge; keep to the same floor.
        if (std::abs(z - bot->GetPositionZ()) > std::max(bot->GetExactDist2d(x, y), 1.0f))
            continue;

        // A wall can cut the spot short, so check it again where it ended up.
        Position const spot(x, y, z);
        if (spot.GetExactDist2d(&centre) < radius ||
            std::any_of(otherAreas.begin(), otherAreas.end(),
                        [&spot, radius](Position const& other) { return other.GetExactDist2d(&spot) < radius; }))
            continue;

        if (MoveTo(bot->GetMapId(), x, y, z, false, false, false, false, MovementPriority::MOVEMENT_FORCED, true,
                   false))
            return true;
    }

    return false;
}

bool CataAvoidHazardAction::Execute(Event /*event*/)
{
    Creature* hazard = botAI->GetCreature(AI_VALUE(ObjectGuid, "cata hazard"));
    if (!hazard)
        return false;

    HazardRule const* rule = FindHazardRule(bot->GetMapId(), hazard->GetEntry());
    if (!rule)
        return false;

    Position const centre = hazard->GetPosition();
    std::vector<Position> const others = CollectOtherHazards(bot, hazard, rule->keepRadius);
    // StepOutOfArea keeps melee in reach of their target. If no such spot exists, leave the hazard anyway.
    return StepOutOfArea(centre, rule->keepRadius, others) || EscapeFrom(centre, rule->keepRadius, others);
}

bool CataRunOutAction::Execute(Event /*event*/)
{
    Creature* boss = botAI->GetCreature(AI_VALUE(ObjectGuid, "cata run out boss"));
    if (!boss)
        return false;

    RunOutRule const* rule = FindRunOutRule(bot->GetMapId(), boss->GetEntry());
    if (!rule)
        return false;

    return EscapeFrom(boss->GetPosition(), rule->safeRadius, {});
}

bool CataEnterSafeZoneAction::Execute(Event /*event*/)
{
    Creature* anchor = botAI->GetCreature(AI_VALUE(ObjectGuid, "cata safe zone anchor"));
    if (!anchor)
        return false;

    SafeZoneRule const* rule = FindSafeZoneRule(bot->GetMapId(), anchor->GetEntry());
    if (!rule || bot->GetExactDist2d(anchor) <= rule->holdRadius)
        return false;

    float const angle = anchor->GetAngle(bot);
    float const spotDistance = std::min(SAFE_ZONE_SPOT, rule->holdRadius);
    float const x = anchor->GetPositionX() + std::cos(angle) * spotDistance;
    float const y = anchor->GetPositionY() + std::sin(angle) * spotDistance;
    return MoveTo(bot->GetMapId(), x, y, anchor->GetPositionZ(), false, false, false, false,
                  MovementPriority::MOVEMENT_FORCED, true, false);
}

bool CataDragBossAction::Execute(Event /*event*/)
{
    Creature* boss = botAI->GetCreature(AI_VALUE(ObjectGuid, "cata drag boss"));
    if (!boss)
        return false;

    BossDragRule const* rule = FindBossDragRule(bot->GetMapId(), boss->GetEntry());
    if (!rule)
        return false;

    Position const spot = GetDragSpot(boss, *rule);
    if (bot->GetExactDist2d(&spot) <= BOSS_DRAG_ARRIVE)
        return false;

    return MoveTo(bot->GetMapId(), spot.GetPositionX(), spot.GetPositionY(), spot.GetPositionZ(), false, false, false,
                  false, MovementPriority::MOVEMENT_FORCED, true, false);
}

bool CataAttackPriorityAddAction::Execute(Event /*event*/)
{
    Unit* add = botAI->GetUnit(AI_VALUE(ObjectGuid, "cata priority add"));
    if (!add || AI_VALUE(Unit*, "current target") == add)
        return false;

    return Attack(add);
}
