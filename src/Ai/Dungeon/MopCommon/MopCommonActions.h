/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPCOMMONACTIONS_H
#define PLAYERBOTS_MOPCOMMONACTIONS_H

#include "CataCommonActions.h"

// The encounter moves; the MoP multipliers let these through and stop other movement. EscapeFrom comes from the
// Cataclysm set.
class MopMovementAction : public CataMovementAction
{
public:
    MopMovementAction(PlayerbotAI* botAI, std::string const name) : CataMovementAction(botAI, name) {}

protected:
    // A forced walk to a spot of the encounter.
    bool WalkTo(Position const& spot);
    // A straight line through the air, for a bot that floats.
    bool FlyTo(Position const& spot);
    // Up to a creature with a spell click or a gameobject, and uses it.
    bool WalkToAndUse(WorldObject* target);
};

class MopAvoidHazardAction : public MopMovementAction
{
public:
    MopAvoidHazardAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop avoid hazard") {}
    bool Execute(Event event) override;
};

class MopRunOutAction : public MopMovementAction
{
public:
    MopRunOutAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop run out") {}
    bool Execute(Event event) override;
};

class MopLeaveConeAction : public MopMovementAction
{
public:
    MopLeaveConeAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop leave cone") {}
    bool Execute(Event event) override;
};

class MopEnterSafeZoneAction : public MopMovementAction
{
public:
    MopEnterSafeZoneAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop enter safe zone") {}
    bool Execute(Event event) override;
};

class MopSpreadAction : public MopMovementAction
{
public:
    MopSpreadAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop spread") {}
    bool Execute(Event event) override;
};

class MopLooseGroupAction : public MopMovementAction
{
public:
    MopLooseGroupAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop loose group") {}
    bool Execute(Event event) override;

private:
    uint32 _lastStep = 0;
};

class MopSpecialSpotAction : public MopMovementAction
{
public:
    MopSpecialSpotAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop special spot") {}
    bool Execute(Event event) override;
};

class MopTankSpotAction : public MopMovementAction
{
public:
    MopTankSpotAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop tank spot") {}
    bool Execute(Event event) override;
};

class MopUseObjectAction : public MopMovementAction
{
public:
    MopUseObjectAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop use object") {}
    bool Execute(Event event) override;
};

// Takes control of a creature of the encounter, and fights with it: see SteerRule.
class MopSteerAction : public MopMovementAction
{
public:
    MopSteerAction(PlayerbotAI* botAI) : MopMovementAction(botAI, "mop steer") {}
    bool Execute(Event event) override;
};

class MopAttackPriorityAddAction : public AttackAction
{
public:
    MopAttackPriorityAddAction(PlayerbotAI* botAI) : AttackAction(botAI, "mop attack priority add") {}
    bool Execute(Event event) override;
};

// The second tank takes the boss over: its taunt, with the boss as its target.
class MopTankSwapAction : public AttackAction
{
public:
    MopTankSwapAction(PlayerbotAI* botAI) : AttackAction(botAI, "mop tank swap") {}
    bool Execute(Event event) override;
};

// Holds an add with the control spell of the encounter.
class MopControlAddAction : public Action
{
public:
    MopControlAddAction(PlayerbotAI* botAI) : Action(botAI, "mop control add") {}
    bool Execute(Event event) override;
};

// Stops hitting the current target. It never claims the tick, so the bot still moves and heals.
class MopHoldFireAction : public Action
{
public:
    MopHoldFireAction(PlayerbotAI* botAI) : Action(botAI, "mop hold fire") {}
    bool Execute(Event event) override;
};

#endif
