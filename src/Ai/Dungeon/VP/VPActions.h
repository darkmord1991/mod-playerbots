/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_VPACTIONS_H
#define PLAYERBOTS_VPACTIONS_H

#include "AttackAction.h"
#include "MovementActions.h"

// The base of the encounter moves; the VP multipliers let these through and stop other movement.
class VPMovementAction : public MovementAction
{
public:
    VPMovementAction(PlayerbotAI* botAI, std::string const name) : MovementAction(botAI, name) {}

protected:
    bool MoveToSpot(float x, float y, float z, MovementPriority priority);
};

class VPErtanMoveInAction : public VPMovementAction
{
public:
    VPErtanMoveInAction(PlayerbotAI* botAI) : VPMovementAction(botAI, "vp ertan move in") {}
    bool Execute(Event event) override;
};

class VPErtanStepOutAction : public VPMovementAction
{
public:
    VPErtanStepOutAction(PlayerbotAI* botAI) : VPMovementAction(botAI, "vp ertan step out") {}
    bool Execute(Event event) override;
};

class VPAltairusRepositionAction : public VPMovementAction
{
public:
    VPAltairusRepositionAction(PlayerbotAI* botAI) : VPMovementAction(botAI, "vp altairus reposition") {}
    bool Execute(Event event) override;
};

class VPAsaadGroundingFieldAction : public VPMovementAction
{
public:
    VPAsaadGroundingFieldAction(PlayerbotAI* botAI) : VPMovementAction(botAI, "vp asaad grounding field") {}
    bool Execute(Event event) override;
};

class VPAttackSkyfallStarAction : public AttackAction
{
public:
    VPAttackSkyfallStarAction(PlayerbotAI* botAI) : AttackAction(botAI, "vp attack skyfall star") {}
    bool Execute(Event event) override;
};

#endif
