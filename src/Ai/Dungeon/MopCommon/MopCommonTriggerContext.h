/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_MOPCOMMONTRIGGERCONTEXT_H
#define PLAYERBOTS_MOPCOMMONTRIGGERCONTEXT_H

#include "MopCommonTriggers.h"
#include "NamedObjectContext.h"

class MopDungeonCommonTriggerContext : public NamedObjectContext<Trigger>
{
public:
    MopDungeonCommonTriggerContext()
    {
        creators["mop hazard near"] = &MopDungeonCommonTriggerContext::hazard_near;
        creators["mop run out"] = &MopDungeonCommonTriggerContext::run_out;
        creators["mop cone"] = &MopDungeonCommonTriggerContext::cone;
        creators["mop safe zone"] = &MopDungeonCommonTriggerContext::safe_zone;
        creators["mop spread"] = &MopDungeonCommonTriggerContext::spread;
        creators["mop loose group"] = &MopDungeonCommonTriggerContext::loose_group;
        creators["mop special spot"] = &MopDungeonCommonTriggerContext::special_spot;
        creators["mop tank spot"] = &MopDungeonCommonTriggerContext::tank_spot;
        creators["mop use object"] = &MopDungeonCommonTriggerContext::use_object;
        creators["mop priority add"] = &MopDungeonCommonTriggerContext::priority_add;
        creators["mop tank swap"] = &MopDungeonCommonTriggerContext::tank_swap;
        creators["mop control add"] = &MopDungeonCommonTriggerContext::control_add;
        creators["mop hold fire"] = &MopDungeonCommonTriggerContext::hold_fire;
        creators["mop steer"] = &MopDungeonCommonTriggerContext::steer;
    }

private:
    static Trigger* hazard_near(PlayerbotAI* ai) { return new MopGuidTrigger(ai, "mop hazard near", "mop hazard"); }
    static Trigger* run_out(PlayerbotAI* ai) { return new MopRunOutTrigger(ai); }
    static Trigger* cone(PlayerbotAI* ai) { return new MopGuidTrigger(ai, "mop cone", "mop cone caster"); }
    static Trigger* safe_zone(PlayerbotAI* ai) { return new MopSafeZoneTrigger(ai); }
    static Trigger* spread(PlayerbotAI* ai) { return new MopGuidTrigger(ai, "mop spread", "mop spread partner"); }
    static Trigger* loose_group(PlayerbotAI* ai)
    {
        return new MopGuidTrigger(ai, "mop loose group", "mop loose partner");
    }
    static Trigger* special_spot(PlayerbotAI* ai) { return new MopSpecialSpotTrigger(ai); }
    static Trigger* tank_spot(PlayerbotAI* ai) { return new MopTankSpotTrigger(ai); }
    static Trigger* use_object(PlayerbotAI* ai) { return new MopGuidTrigger(ai, "mop use object", "mop use object"); }
    static Trigger* priority_add(PlayerbotAI* ai) { return new MopPriorityAddTrigger(ai); }
    static Trigger* tank_swap(PlayerbotAI* ai)
    {
        return new MopGuidTrigger(ai, "mop tank swap", "mop tank swap boss");
    }
    static Trigger* control_add(PlayerbotAI* ai)
    {
        return new MopGuidTrigger(ai, "mop control add", "mop control add");
    }
    static Trigger* hold_fire(PlayerbotAI* ai) { return new MopGuidTrigger(ai, "mop hold fire", "mop hold fire"); }
    static Trigger* steer(PlayerbotAI* ai) { return new MopGuidTrigger(ai, "mop steer", "mop steer"); }
};

#endif
