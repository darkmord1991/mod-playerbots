/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPCOMMONACTIONCONTEXT_H
#define PLAYERBOTS_MOPCOMMONACTIONCONTEXT_H

#include "MopCommonActions.h"
#include "NamedObjectContext.h"

class MopDungeonCommonActionContext : public NamedObjectContext<Action>
{
public:
    MopDungeonCommonActionContext()
    {
        creators["mop avoid hazard"] = &MopDungeonCommonActionContext::avoid_hazard;
        creators["mop run out"] = &MopDungeonCommonActionContext::run_out;
        creators["mop leave cone"] = &MopDungeonCommonActionContext::leave_cone;
        creators["mop enter safe zone"] = &MopDungeonCommonActionContext::enter_safe_zone;
        creators["mop spread"] = &MopDungeonCommonActionContext::spread;
        creators["mop loose group"] = &MopDungeonCommonActionContext::loose_group;
        creators["mop special spot"] = &MopDungeonCommonActionContext::special_spot;
        creators["mop tank spot"] = &MopDungeonCommonActionContext::tank_spot;
        creators["mop use object"] = &MopDungeonCommonActionContext::use_object;
        creators["mop attack priority add"] = &MopDungeonCommonActionContext::attack_priority_add;
        creators["mop tank swap"] = &MopDungeonCommonActionContext::tank_swap;
        creators["mop control add"] = &MopDungeonCommonActionContext::control_add;
        creators["mop hold fire"] = &MopDungeonCommonActionContext::hold_fire;
        creators["mop steer"] = &MopDungeonCommonActionContext::steer;
    }

private:
    static Action* avoid_hazard(PlayerbotAI* botAI) { return new MopAvoidHazardAction(botAI); }
    static Action* run_out(PlayerbotAI* botAI) { return new MopRunOutAction(botAI); }
    static Action* leave_cone(PlayerbotAI* botAI) { return new MopLeaveConeAction(botAI); }
    static Action* enter_safe_zone(PlayerbotAI* botAI) { return new MopEnterSafeZoneAction(botAI); }
    static Action* spread(PlayerbotAI* botAI) { return new MopSpreadAction(botAI); }
    static Action* loose_group(PlayerbotAI* botAI) { return new MopLooseGroupAction(botAI); }
    static Action* special_spot(PlayerbotAI* botAI) { return new MopSpecialSpotAction(botAI); }
    static Action* tank_spot(PlayerbotAI* botAI) { return new MopTankSpotAction(botAI); }
    static Action* use_object(PlayerbotAI* botAI) { return new MopUseObjectAction(botAI); }
    static Action* attack_priority_add(PlayerbotAI* botAI) { return new MopAttackPriorityAddAction(botAI); }
    static Action* tank_swap(PlayerbotAI* botAI) { return new MopTankSwapAction(botAI); }
    static Action* control_add(PlayerbotAI* botAI) { return new MopControlAddAction(botAI); }
    static Action* hold_fire(PlayerbotAI* botAI) { return new MopHoldFireAction(botAI); }
    static Action* steer(PlayerbotAI* botAI) { return new MopSteerAction(botAI); }
};

#endif
