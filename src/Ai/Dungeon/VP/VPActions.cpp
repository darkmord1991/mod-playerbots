/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#include "VPActions.h"

#include <algorithm>
#include <cmath>

#include "Creature.h"
#include "Map.h"
#include "Playerbots.h"
#include "VPShared.h"

using namespace VortexPinnacleBots;

namespace
{
constexpr float ALTAIRUS_ANGLE_STEP = float(M_PI) / 12.0f;
constexpr uint8 ALTAIRUS_ANGLE_SAMPLES = 24;
constexpr float SPOT_MAX_CLIMB = 6.0f;
constexpr float SPOT_MAX_SHORTFALL = 2.0f;

// The platforms float over the void: a spot counts only with ground near the bot's height and a
// complete path to it.
bool CanStandAt(Player* bot, float x, float y, float& z)
{
    z = bot->GetMapWaterOrGroundLevel(x, y, bot->GetPositionZ());
    if (z <= INVALID_HEIGHT || std::abs(z - bot->GetPositionZ()) > SPOT_MAX_CLIMB)
        return false;

    float reachX = x, reachY = y, reachZ = z;
    if (!bot->GetMap()->CanReachPositionAndGetValidCoords(bot, reachX, reachY, reachZ, true, false))
        return false;

    return std::hypot(reachX - x, reachY - y) <= SPOT_MAX_SHORTFALL;
}
}  // namespace

bool VPMovementAction::MoveToSpot(float x, float y, float z, MovementPriority priority)
{
    return MoveTo(bot->GetMapId(), x, y, z, false, false, false, false, priority, true, false);
}

bool VPErtanMoveInAction::Execute(Event /*event*/)
{
    Creature* ertan = GetEngagedBoss(bot, NPC_GRAND_VIZIER_ERTAN);
    if (!ertan)
        return false;

    float const angle = ertan->GetAngle(bot);
    float const x = ertan->GetPositionX() + std::cos(angle) * ERTAN_HOLD_DIST;
    float const y = ertan->GetPositionY() + std::sin(angle) * ERTAN_HOLD_DIST;
    return MoveToSpot(x, y, bot->GetPositionZ(), MovementPriority::MOVEMENT_COMBAT);
}

bool VPErtanStepOutAction::Execute(Event /*event*/)
{
    Position const ringCentre(ERTAN_RING_X, ERTAN_RING_Y, bot->GetPositionZ());
    float const angle = bot->GetExactDist2d(ERTAN_RING_X, ERTAN_RING_Y) < 0.5f
                            ? bot->GetOrientation() + float(M_PI)
                            : ringCentre.GetAngle(bot->GetPositionX(), bot->GetPositionY());
    float const x = ERTAN_RING_X + std::cos(angle) * ERTAN_STEP_OUT_DIST;
    float const y = ERTAN_RING_Y + std::sin(angle) * ERTAN_STEP_OUT_DIST;
    return MoveToSpot(x, y, bot->GetPositionZ(), MovementPriority::MOVEMENT_FORCED);
}

bool VPAltairusRepositionAction::Execute(Event /*event*/)
{
    Creature* altairus = GetEngagedBoss(bot, NPC_ALTAIRUS);
    if (!altairus)
        return false;

    bool const isTank = PlayerbotAI::IsTank(bot);
    float const wind = GetAltairusWind(bot, altairus);
    float const distance = PlayerbotAI::IsMelee(bot) ? std::max(altairus->GetCombatReach(), 1.5f) + 1.0f
                                                     : std::clamp(bot->GetExactDist2d(altairus), 12.0f, 28.0f);
    float const theta = altairus->GetAngle(bot);

    // Search outward from the current angle, so the bot takes the nearest good spot.
    for (uint8 i = 0; i < ALTAIRUS_ANGLE_SAMPLES; ++i)
    {
        float const steps = float((i + 1) / 2) * ((i % 2) ? 1.0f : -1.0f);
        float const candidate = Position::NormalizeOrientation(theta + steps * ALTAIRUS_ANGLE_STEP);

        if (wind >= 0.0f && !IsUpwindAt(wind, candidate, ALTAIRUS_WIND_PICK_MARGIN))
            continue;

        if (!isTank && IsInAltairusFront(bot, altairus, candidate, ALTAIRUS_FRONT_PICK_ARC))
            continue;

        float const x = altairus->GetPositionX() + std::cos(candidate) * distance;
        float const y = altairus->GetPositionY() + std::sin(candidate) * distance;
        if (std::hypot(x - ALTAIRUS_SAFE_AREA_X, y - ALTAIRUS_SAFE_AREA_Y) > ALTAIRUS_SAFE_AREA_KEEP)
            continue;

        float z = 0.0f;
        if (!CanStandAt(bot, x, y, z))
            continue;

        return MoveToSpot(x, y, z, MovementPriority::MOVEMENT_FORCED);
    }

    return false;
}

bool VPAsaadGroundingFieldAction::Execute(Event /*event*/)
{
    Creature* asaad = GetEngagedBoss(bot, NPC_ASAAD);
    if (!asaad)
        return false;

    float x = 0.0f, y = 0.0f, z = 0.0f;
    if (!GetAsaadFieldCentre(bot, asaad, x, y, z))
        return false;

    if (bot->GetExactDist2d(x, y) <= ASAAD_FIELD_ARRIVE)
        return false;

    return MoveToSpot(x, y, z, MovementPriority::MOVEMENT_FORCED);
}

bool VPAttackSkyfallStarAction::Execute(Event /*event*/)
{
    Unit* star = botAI->GetUnit(AI_VALUE(ObjectGuid, "vp skyfall star"));
    if (!star || AI_VALUE(Unit*, "current target") == star)
        return false;

    return Attack(star);
}
