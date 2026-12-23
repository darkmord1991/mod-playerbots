/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_CATACOMMONACTIONCONTEXT_H
#define PLAYERBOTS_CATACOMMONACTIONCONTEXT_H

#include "CataCommonActions.h"
#include "NamedObjectContext.h"

class CataDungeonCommonActionContext : public NamedObjectContext<Action>
{
public:
    CataDungeonCommonActionContext()
    {
        creators["cata avoid hazard"] = &CataDungeonCommonActionContext::avoid_hazard;
        creators["cata run out"] = &CataDungeonCommonActionContext::run_out;
        creators["cata enter safe zone"] = &CataDungeonCommonActionContext::enter_safe_zone;
        creators["cata attack priority add"] = &CataDungeonCommonActionContext::attack_priority_add;
        creators["cata drag boss"] = &CataDungeonCommonActionContext::drag_boss;
    }

private:
    static Action* avoid_hazard(PlayerbotAI* botAI) { return new CataAvoidHazardAction(botAI); }
    static Action* run_out(PlayerbotAI* botAI) { return new CataRunOutAction(botAI); }
    static Action* enter_safe_zone(PlayerbotAI* botAI) { return new CataEnterSafeZoneAction(botAI); }
    static Action* attack_priority_add(PlayerbotAI* botAI) { return new CataAttackPriorityAddAction(botAI); }
    static Action* drag_boss(PlayerbotAI* botAI) { return new CataDragBossAction(botAI); }
};

#endif
