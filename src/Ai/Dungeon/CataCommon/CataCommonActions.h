/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_CATACOMMONACTIONS_H
#define PLAYERBOTS_CATACOMMONACTIONS_H

#include <vector>

#include "AttackAction.h"
#include "MovementActions.h"

// The encounter moves; the Cata multipliers let these through and stop other movement.
class CataMovementAction : public MovementAction
{
public:
    CataMovementAction(PlayerbotAI* botAI, std::string const name) : MovementAction(botAI, name) {}

protected:
    // Move to a spot out of the circle, away from the centre, and not into one of the other circles.
    bool EscapeFrom(Position const& centre, float radius, std::vector<Position> const& otherAreas);
};

class CataAvoidHazardAction : public CataMovementAction
{
public:
    CataAvoidHazardAction(PlayerbotAI* botAI) : CataMovementAction(botAI, "cata avoid hazard") {}
    bool Execute(Event event) override;
};

class CataRunOutAction : public CataMovementAction
{
public:
    CataRunOutAction(PlayerbotAI* botAI) : CataMovementAction(botAI, "cata run out") {}
    bool Execute(Event event) override;
};

class CataEnterSafeZoneAction : public CataMovementAction
{
public:
    CataEnterSafeZoneAction(PlayerbotAI* botAI) : CataMovementAction(botAI, "cata enter safe zone") {}
    bool Execute(Event event) override;
};

class CataDragBossAction : public CataMovementAction
{
public:
    CataDragBossAction(PlayerbotAI* botAI) : CataMovementAction(botAI, "cata drag boss") {}
    bool Execute(Event event) override;
};

class CataAttackPriorityAddAction : public AttackAction
{
public:
    CataAttackPriorityAddAction(PlayerbotAI* botAI) : AttackAction(botAI, "cata attack priority add") {}
    bool Execute(Event event) override;
};

#endif
