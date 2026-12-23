/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_CATACOMMONTRIGGERCONTEXT_H
#define PLAYERBOTS_CATACOMMONTRIGGERCONTEXT_H

#include "CataCommonTriggers.h"
#include "NamedObjectContext.h"

class CataDungeonCommonTriggerContext : public NamedObjectContext<Trigger>
{
public:
    CataDungeonCommonTriggerContext()
    {
        creators["cata hazard near"] = &CataDungeonCommonTriggerContext::hazard_near;
        creators["cata run out"] = &CataDungeonCommonTriggerContext::run_out;
        creators["cata safe zone"] = &CataDungeonCommonTriggerContext::safe_zone;
        creators["cata priority add"] = &CataDungeonCommonTriggerContext::priority_add;
        creators["cata boss drag"] = &CataDungeonCommonTriggerContext::boss_drag;
    }

private:
    static Trigger* hazard_near(PlayerbotAI* botAI) { return new CataHazardNearTrigger(botAI); }
    static Trigger* run_out(PlayerbotAI* botAI) { return new CataRunOutTrigger(botAI); }
    static Trigger* safe_zone(PlayerbotAI* botAI) { return new CataSafeZoneTrigger(botAI); }
    static Trigger* priority_add(PlayerbotAI* botAI) { return new CataPriorityAddTrigger(botAI); }
    static Trigger* boss_drag(PlayerbotAI* botAI) { return new CataBossDragTrigger(botAI); }
};

#endif
